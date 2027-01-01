#!/usr/bin/env python3
"""Deterministic mock of the Liuguang quota API for client tests.

It implements the endpoints used by the official source: device registration,
/v1/models, /api/me, GitHub Device Flow start/poll/unbind, chat completions and
a small state-control surface under /__mock for tests. Tokens are generated at
runtime; no real token or API key is stored in the tests.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import secrets
import threading
import time
from collections import defaultdict
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


RESET_AT = "2026-12-27T16:00:00.000Z"
SHARE_RESET_AT = "2026-12-30T16:00:00.000Z"
ANON_DAILY_LIMIT = 0
ACCOUNT_DAILY_LIMIT = 1000000
MAX_RECIPE_SHARE_BYTES = 262144
MAX_DIAGNOSTIC_SHARE_BYTES = 5 * 1024 * 1024
RECIPE_TOOLS = {
    "liuguang_backup",
    "liuguang_flash",
    "liuguang_erase",
    "liuguang_reboot",
}


def sse(payload: dict) -> bytes:
    return ("data: " + json.dumps(payload, ensure_ascii=False) + "\n\n").encode()


class State:
    def __init__(self, args: argparse.Namespace) -> None:
        self.lock = threading.RLock()
        self.tokens: set[str] = set()
        self.invalid_tokens: set[str] = set()
        self.models = [item.strip() for item in args.models.split(",") if item.strip()]
        self.upstream_configured = True
        self.github_configured = True
        self.models_rate_limited = False
        self.me_rate_limited = False
        self.chat_rate_limited = False
        self.registration_limited = False
        self.github_polls_to_bind = args.github_polls_to_bind
        self.github_retry_after = args.retry_after
        self.github_login = "octocat"
        self.github_bound = args.github_bound
        self.flows: dict[str, dict] = {}
        self.counts: dict[str, int] = defaultdict(int)
        self.poll_times: list[float] = []
        self.recipe_shares: dict[str, dict] = {}
        self.diagnostic_shares: dict[str, dict] = {}
        self.share_force_limit_scope = ""
        self.share_force_rate_scope = ""

    def authorize(self, header: str) -> str | None:
        if not header.startswith("Bearer "):
            return None
        token = header[len("Bearer "):].strip()
        with self.lock:
            if not token or token in self.invalid_tokens or token not in self.tokens:
                return None
        return token

    def take_token(self) -> tuple[str, str]:
        with self.lock:
            device_id = "dev_mock_" + secrets.token_hex(6)
            token = "lgd_mock_" + secrets.token_urlsafe(24)
            self.tokens.add(token)
            return device_id, token

    def account(self) -> dict:
        with self.lock:
            if self.github_bound:
                return {
                    "bound": True,
                    "provider": "github",
                    "login": self.github_login,
                    "max_devices": 3,
                }
            return {
                "bound": False,
                "provider": None,
                "login": None,
                "max_devices": 3,
            }

    def quota(self) -> dict:
        with self.lock:
            if self.github_bound:
                limit = ACCOUNT_DAILY_LIMIT
                mode = "account"
                scope = "account"
            else:
                limit = ANON_DAILY_LIMIT
                mode = "anonymous"
                scope = "device"
            used = 0
            return {
                "mode": mode,
                "primary_scope": scope,
                "day": "2026-12-27",
                "timezone": "Asia/Shanghai",
                "resets_at": RESET_AT,
                "daily_limit": limit,
                "used": used,
                "remaining": max(limit - used, 0),
                "limits": [
                    {
                        "scope": scope,
                        "limit": limit,
                        "used": used,
                        "remaining": max(limit - used, 0),
                        "unlimited": False,
                    }
                ],
            }

    def quota_error(self) -> dict:
        with self.lock:
            bound = self.github_bound
        label = "账号" if bound else "设备"
        limit = ACCOUNT_DAILY_LIMIT if bound else ANON_DAILY_LIMIT
        scope = "account" if bound else "device"
        mode = "account" if bound else "anonymous"
        message = (
            f"今日{label}额度已用完（上限 {limit} tokens），"
            f"额度将在 {RESET_AT} 重置"
        )
        return {
            "error": {
                "message": message,
                "type": "insufficient_quota",
                "code": "daily_quota_exceeded",
                "scope": scope,
                "quota": {
                    "mode": mode,
                    "primary_scope": scope,
                    "day": "2026-12-27",
                    "timezone": "Asia/Shanghai",
                    "resets_at": RESET_AT,
                    "daily_limit": limit,
                    "used": limit,
                    "remaining": 0,
                    "limits": [],
                },
            }
        }


class Handler(BaseHTTPRequestHandler):
    server_version = "LiuguangMockQuota/1.0"

    def log_message(self, format: str, *args: object) -> None:
        return

    @property
    def state(self) -> State:
        return self.server.state

    def send_json(self, payload: dict, status: int = 200,
                  headers: dict[str, str] | None = None) -> None:
        body = json.dumps(payload, ensure_ascii=False).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        for name, value in (headers or {}).items():
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)

    def send_error_json(self, status: int, code: str, message: str,
                        extra: dict | None = None,
                        headers: dict[str, str] | None = None) -> None:
        error = {
            "message": message,
            "type": "invalid_request_error" if status < 500 else "server_error",
            "code": code,
        }
        if extra:
            error.update(extra)
        self.send_json({"error": error}, status, headers)

    def read_json(self) -> dict:
        length = int(self.headers.get("content-length", "0"))
        raw = self.rfile.read(length) if length > 0 else b""
        if not raw.strip():
            return {}
        value = json.loads(raw)
        if not isinstance(value, dict):
            raise ValueError("body must be a JSON object")
        return value

    def read_body(self) -> bytes:
        length = int(self.headers.get("content-length", "0"))
        return self.rfile.read(length) if length > 0 else b""

    def send_bytes(self, body: bytes, content_type: str,
                   headers: dict[str, str] | None = None) -> None:
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        for name, value in (headers or {}).items():
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)

    def require_bound(self) -> bool:
        with self.state.lock:
            bound = self.state.github_bound
        if not bound:
            self.send_error_json(
                403,
                "login_required",
                "每日使用需先登录 GitHub，或联系作者开号",
                {"type": "authentication_error"},
            )
            return False
        return True

    def maybe_force_share_error(self, scope: str) -> bool:
        with self.state.lock:
            limit_scope = self.state.share_force_limit_scope
            rate_scope = self.state.share_force_rate_scope
        if limit_scope and limit_scope in ("any", scope):
            recipe = scope.startswith("recipe")
            active_scope = "recipe_active" if recipe else "diagnostic_active"
            limit = 100 if recipe else 20
            self.send_error_json(
                429,
                "share_limit_exceeded",
                "活跃分享数量已达上限",
                {"scope": active_scope, "limit": limit, "used": limit, "remaining": 0},
            )
            return True
        if rate_scope and rate_scope in ("any", scope):
            if scope == "recipe_upload":
                limit = 30
            elif scope == "diagnostic_upload":
                limit = 10
            elif scope == "recipe_fetch":
                limit = 300
            else:
                limit = 60
            self.send_error_json(
                429,
                "share_rate_limit_exceeded",
                "分享请求次数已达上限",
                {
                    "scope": scope,
                    "limit": limit,
                    "used": limit,
                    "resets_at": SHARE_RESET_AT,
                },
                {"Retry-After": "60"},
            )
            return True
        return False

    def authorize(self) -> str | None:
        token = self.state.authorize(self.headers.get("Authorization", ""))
        if token is None:
            self.send_error_json(401, "invalid_api_key", "Bearer token 无效或缺失")
            return None
        return token

    def count(self, path: str) -> None:
        with self.state.lock:
            self.state.counts[path] += 1

    def do_POST(self) -> None:  # noqa: N802 - http.server API
        path = self.path.split("?", 1)[0]
        if path == "/__mock/state":
            self.handle_control()
            return
        if path == "/api/device/register":
            self.handle_register()
            return
        if path == "/api/account/github/start":
            self.handle_github_start()
            return
        if path == "/api/account/github/poll":
            self.handle_github_poll()
            return
        if path == "/v1/chat/completions":
            self.handle_chat()
            return
        if path == "/api/recipes":
            self.handle_share_recipe_upload()
            return
        if path == "/api/diagnostics":
            self.handle_share_diagnostic_upload()
            return
        self.send_error_json(404, "not_found", "unknown path " + path)

    def do_GET(self) -> None:  # noqa: N802 - http.server API
        path = self.path.split("?", 1)[0]
        if path == "/__mock/stats":
            with self.state.lock:
                self.send_json({
                    "counts": dict(self.state.counts),
                    "poll_times": list(self.state.poll_times),
                    "bound": self.state.github_bound,
                    "registered_tokens": len(self.state.tokens),
                    "invalid_tokens": len(self.state.invalid_tokens),
                })
            return
        if path == "/v1/models":
            self.handle_models()
            return
        if path == "/api/me":
            self.handle_me()
            return
        if path == "/api/recipes":
            self.handle_share_recipe_list()
            return
        if path.startswith("/api/recipes/"):
            self.handle_share_recipe_fetch(path[len("/api/recipes/"):])
            return
        if path.startswith("/api/diagnostics/"):
            self.handle_share_diagnostic_fetch(path[len("/api/diagnostics/"):])
            return
        if path == "/healthz":
            self.send_json({
                "ok": True,
                "service": "liuguang-server-mock",
                "upstream_configured": self.state.upstream_configured,
                "github_configured": self.state.github_configured,
            })
            return
        self.send_error_json(404, "not_found", "unknown path " + path)

    def do_DELETE(self) -> None:  # noqa: N802 - http.server API
        path = self.path.split("?", 1)[0]
        if path == "/api/account/github":
            self.handle_github_unbind()
            return
        if path.startswith("/api/recipes/"):
            self.handle_share_recipe_delete(path[len("/api/recipes/"):])
            return
        self.send_error_json(404, "not_found", "unknown path " + path)

    def handle_control(self) -> None:
        try:
            body = self.read_json()
        except Exception as error:  # noqa: BLE001
            self.send_error_json(400, "invalid_json", str(error))
            return
        with self.state.lock:
            for key in (
                "upstream_configured",
                "github_configured",
                "models_rate_limited",
                "me_rate_limited",
                "chat_rate_limited",
                "registration_limited",
                "github_bound",
            ):
                if key in body:
                    setattr(self.state, key, bool(body[key]))
            if "github_polls_to_bind" in body:
                self.state.github_polls_to_bind = max(
                    0, int(body["github_polls_to_bind"]))
            if "github_retry_after" in body:
                self.state.github_retry_after = max(
                    0, int(body["github_retry_after"]))
            for key in ("share_force_limit_scope", "share_force_rate_scope"):
                if key in body:
                    setattr(self.state, key, str(body[key] or ""))
            if body.get("invalidate_tokens"):
                self.state.invalid_tokens.update(self.state.tokens)
            if body.get("clear_flows"):
                self.state.flows.clear()
        self.send_json({
            "ok": True,
            "upstream_configured": self.state.upstream_configured,
            "github_configured": self.state.github_configured,
            "models_rate_limited": self.state.models_rate_limited,
            "me_rate_limited": self.state.me_rate_limited,
            "chat_rate_limited": self.state.chat_rate_limited,
            "registration_limited": self.state.registration_limited,
            "github_polls_to_bind": self.state.github_polls_to_bind,
            "github_retry_after": self.state.github_retry_after,
            "share_force_limit_scope": self.state.share_force_limit_scope,
            "share_force_rate_scope": self.state.share_force_rate_scope,
        })

    def handle_register(self) -> None:
        self.count("/api/device/register")
        with self.state.lock:
            limited = self.state.registration_limited
        if limited:
            self.send_error_json(
                429,
                "registration_limit_exceeded",
                "今日设备注册次数已达上限（20 次）",
                {
                    "limit": 20,
                    "used": 20,
                    "resets_at": RESET_AT,
                },
                {"Retry-After": "60"},
            )
            return
        device_id, token = self.state.take_token()
        self.send_json({
            "device_id": device_id,
            "token": token,
            "token_type": "Bearer",
            "created_at": "2026-12-27T10:35:09.000Z",
        })

    def handle_models(self) -> None:
        self.count("/v1/models")
        if self.authorize() is None:
            return
        with self.state.lock:
            rate_limited = self.state.models_rate_limited
            models = list(self.state.models)
        if rate_limited:
            self.send_json(self.state.quota_error(), 429, {"Retry-After": "60"})
            return
        self.send_json({
            "object": "list",
            "data": [
                {"id": model, "object": "model", "created": 1798368000,
                 "owned_by": "liuguang"}
                for model in models
            ],
        })

    def handle_me(self) -> None:
        self.count("/api/me")
        if self.authorize() is None:
            return
        with self.state.lock:
            rate_limited = self.state.me_rate_limited
        if rate_limited:
            self.send_json(self.state.quota_error(), 429, {"Retry-After": "60"})
            return
        self.send_json({
            "device_id": "dev_mock_current",
            "account": self.state.account(),
            "quota": self.state.quota(),
        })

    def handle_github_start(self) -> None:
        self.count("/api/account/github/start")
        if self.authorize() is None:
            return
        with self.state.lock:
            if not self.state.github_configured:
                self.send_error_json(
                    503, "github_not_configured",
                    "服务端尚未配置 GitHub OAuth Client ID")
                return
            flow_id = "ghf_mock_" + secrets.token_hex(8)
            retry_after = self.state.github_retry_after
            self.state.flows[flow_id] = {"polls": 0}
        self.send_json({
            "status": "pending",
            "flow_id": flow_id,
            "user_code": "MOCK-1234",
            "verification_uri": "https://github.com/login/device",
            "expires_in": 900,
            "interval": retry_after,
            "retry_after": retry_after,
        })

    def handle_github_poll(self) -> None:
        self.count("/api/account/github/poll")
        with self.state.lock:
            self.state.poll_times.append(time.time())
        if self.authorize() is None:
            return
        try:
            body = self.read_json()
        except Exception as error:  # noqa: BLE001
            self.send_error_json(400, "invalid_json", str(error))
            return
        flow_id = body.get("flow_id")
        with self.state.lock:
            flow = self.state.flows.get(flow_id)
            if flow is None:
                self.send_error_json(
                    404, "github_flow_not_found", "GitHub 登录流程不存在")
                return
            flow["polls"] += 1
            polls = flow["polls"]
            if polls < self.state.github_polls_to_bind:
                retry_after = self.state.github_retry_after
                self.send_json({
                    "status": "pending",
                    "flow_id": flow_id,
                    "user_code": "MOCK-1234",
                    "verification_uri": "https://github.com/login/device",
                    "expires_in": 895,
                    "interval": retry_after,
                    "retry_after": retry_after,
                })
                return
            self.state.github_bound = True
            self.state.flows.pop(flow_id, None)
        self.send_json({"status": "bound", "account": self.state.account()})

    def handle_github_unbind(self) -> None:
        self.count("/api/account/github")
        if self.authorize() is None:
            return
        with self.state.lock:
            self.state.github_bound = False
            self.state.flows.clear()
        self.send_json({"status": "unbound", "account": self.state.account()})

    def handle_chat(self) -> None:
        self.count("/v1/chat/completions")
        if self.authorize() is None:
            return
        try:
            request = self.read_json()
        except Exception as error:  # noqa: BLE001
            self.send_error_json(400, "invalid_json", str(error))
            return
        with self.state.lock:
            upstream = self.state.upstream_configured
            rate_limited = self.state.chat_rate_limited
            bound = self.state.github_bound
        if not bound:
            self.send_error_json(
                403,
                "login_required",
                "每日使用需先登录 GitHub，或联系作者开号",
                {"type": "authentication_error"},
            )
            return
        if not upstream:
            self.send_error_json(
                503, "upstream_not_configured",
                "服务端尚未配置上游模型 API Key")
            return
        if rate_limited:
            self.send_json(self.state.quota_error(), 429, {"Retry-After": "60"})
            return
        if request.get("stream"):
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-cache")
            self.end_headers()
            base = {
                "id": "chatcmpl-mock",
                "object": "chat.completion.chunk",
                "created": int(time.time()),
                "model": request.get("model", "deepseek-flash"),
            }
            self.wfile.write(sse({
                **base,
                "choices": [{
                    "index": 0,
                    "delta": {"role": "assistant", "content": "MOCK-QUOTA-ANSWER"},
                    "finish_reason": None,
                }],
            }))
            self.wfile.write(sse({
                **base,
                "choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}],
            }))
            self.wfile.write(sse({
                **base,
                "choices": [],
                "usage": {
                    "prompt_tokens": 10,
                    "completion_tokens": 5,
                    "total_tokens": 15,
                },
            }))
            self.wfile.write(b"data: [DONE]\n\n")
            self.wfile.flush()
            return
        self.send_json({
            "id": "chatcmpl-mock",
            "object": "chat.completion",
            "created": int(time.time()),
            "model": "deepseek-flash",
            "choices": [{
                "index": 0,
                "message": {"role": "assistant", "content": "MOCK-QUOTA-ANSWER"},
                "finish_reason": "stop",
            }],
            "usage": {"prompt_tokens": 10, "completion_tokens": 5, "total_tokens": 15},
        })


    @staticmethod
    def validate_shared_recipe(document: dict) -> str | None:
        if document.get("version") != 1:
            return "version 必须是 1"
        name = document.get("name")
        if (not isinstance(name, str) or not name.strip() or len(name) > 200
                or "\n" in name or "\r" in name):
            return "name 无效"
        steps = document.get("steps")
        if not isinstance(steps, list) or not steps or len(steps) > 200:
            return "steps 数量无效"
        for step in steps:
            if not isinstance(step, dict):
                return "step 必须是对象"
            if step.get("tool") not in RECIPE_TOOLS:
                return "step tool 不在白名单中"
            if not isinstance(step.get("arguments"), dict):
                return "step arguments 必须是对象"
        files = document.get("files", [])
        if not isinstance(files, list) or len(files) > 500:
            return "files 数量无效"
        for item in files:
            if not isinstance(item, dict):
                return "file 必须是对象"
            path = item.get("path")
            sha = item.get("sha256")
            if not isinstance(path, str) or not path:
                return "file path 必须是非空字符串"
            if (not isinstance(sha, str) or len(sha) != 64
                    or any(ch not in "0123456789abcdefABCDEF" for ch in sha)):
                return "file sha256 无效"
        device = document.get("device")
        if device is not None and not isinstance(device, dict):
            return "device 必须是对象"
        return None

    def handle_share_recipe_upload(self) -> None:
        self.count("/api/recipes")
        token = self.authorize()
        if token is None:
            return
        if not self.require_bound():
            return
        if self.maybe_force_share_error("recipe_upload"):
            return
        body = self.read_body()
        if len(body) > MAX_RECIPE_SHARE_BYTES:
            self.send_error_json(413, "request_too_large", "配方超过 256 KiB",
                                 {"limit": MAX_RECIPE_SHARE_BYTES})
            return
        try:
            document = json.loads(body.decode("utf-8"))
        except Exception as error:  # noqa: BLE001
            self.send_error_json(400, "invalid_json", str(error))
            return
        if not isinstance(document, dict):
            self.send_error_json(400, "invalid_json", "body must be a JSON object")
            return
        invalid = self.validate_shared_recipe(document)
        if invalid:
            self.send_error_json(400, "invalid_recipe", invalid)
            return
        code = "rc_" + secrets.token_urlsafe(16)
        recipe_id = document.get("id") if isinstance(document.get("id"), str) else None
        entry = {
            "share_code": code,
            "name": document.get("name", ""),
            "recipe_id": recipe_id,
            "created_at": "2026-12-29T00:00:00.000Z",
            "expires_at": "2027-01-28T00:00:00.000Z",
            "size_bytes": len(body),
            "recipe": document,
            "owner": token,
            "fetch_count": 0,
            "last_fetched_at": None,
        }
        with self.state.lock:
            self.state.recipe_shares[code] = entry
        self.send_json({
            "share_code": code,
            "name": entry["name"],
            "recipe_id": recipe_id,
            "created_at": entry["created_at"],
            "expires_at": entry["expires_at"],
            "size_bytes": entry["size_bytes"],
        }, 201)

    def handle_share_recipe_list(self) -> None:
        self.count("/api/recipes")
        token = self.authorize()
        if token is None:
            return
        with self.state.lock:
            bound = self.state.github_bound
            items = []
            if bound:
                for entry in self.state.recipe_shares.values():
                    if entry["owner"] != token:
                        continue
                    items.append({
                        key: entry[key]
                        for key in ("share_code", "name", "recipe_id", "created_at",
                                    "expires_at", "size_bytes", "fetch_count",
                                    "last_fetched_at")
                    })
            items.sort(key=lambda item: item["created_at"], reverse=True)
        self.send_json({
            "items": items,
            "limit": 100,
            "max_upload_bytes": MAX_RECIPE_SHARE_BYTES,
        })

    def handle_share_recipe_fetch(self, code: str) -> None:
        self.count("/api/recipes/" + code)
        if self.maybe_force_share_error("recipe_fetch"):
            return
        with self.state.lock:
            entry = self.state.recipe_shares.get(code)
            if entry is None:
                self.send_error_json(404, "recipe_not_found", "配方分享不存在或已过期")
                return
            entry["fetch_count"] += 1
            entry["last_fetched_at"] = "2026-12-29T01:00:00.000Z"
            payload = {
                "share_code": entry["share_code"],
                "name": entry["name"],
                "recipe_id": entry["recipe_id"],
                "created_at": entry["created_at"],
                "expires_at": entry["expires_at"],
                "size_bytes": entry["size_bytes"],
                "recipe": entry["recipe"],
            }
        self.send_json(payload)

    def handle_share_recipe_delete(self, code: str) -> None:
        self.count("/api/recipes/" + code)
        token = self.authorize()
        if token is None:
            return
        if not self.require_bound():
            return
        with self.state.lock:
            entry = self.state.recipe_shares.get(code)
            if entry is None:
                self.send_error_json(404, "recipe_not_found", "配方分享不存在或已过期")
                return
            if entry["owner"] != token:
                self.send_error_json(403, "not_owner", "只能删除自己上传的配方分享")
                return
            del self.state.recipe_shares[code]
        self.send_json({
            "deleted": True,
            "share_code": code,
            "deleted_at": "2026-12-29T02:00:00.000Z",
        })

    def handle_share_diagnostic_upload(self) -> None:
        self.count("/api/diagnostics")
        token = self.authorize()
        if token is None:
            return
        if not self.require_bound():
            return
        if self.maybe_force_share_error("diagnostic_upload"):
            return
        body = self.read_body()
        if len(body) > MAX_DIAGNOSTIC_SHARE_BYTES:
            self.send_error_json(413, "request_too_large", "诊断包超过 5 MiB",
                                 {"limit": MAX_DIAGNOSTIC_SHARE_BYTES})
            return
        if not body or not body.startswith(b"PK\x03\x04"):
            self.send_error_json(400, "invalid_zip", "诊断包必须是 ZIP（PK\\x03\\x04）")
            return
        receipt = "dg_" + secrets.token_urlsafe(16)
        digest = hashlib.sha256(body).hexdigest()
        with self.state.lock:
            self.state.diagnostic_shares[receipt] = {
                "data": body,
                "sha256": digest,
                "size_bytes": len(body),
                "owner": token,
            }
        self.send_json({
            "receipt_code": receipt,
            "size_bytes": len(body),
            "sha256": digest,
            "created_at": "2026-12-29T00:00:00.000Z",
            "expires_at": "2027-01-05T00:00:00.000Z",
        }, 201)

    def handle_share_diagnostic_fetch(self, receipt: str) -> None:
        self.count("/api/diagnostics/" + receipt)
        if self.maybe_force_share_error("diagnostic_fetch"):
            return
        with self.state.lock:
            entry = self.state.diagnostic_shares.get(receipt)
        if entry is None:
            self.send_error_json(404, "diagnostic_not_found", "诊断包不存在或已过期")
            return
        self.send_bytes(entry["data"], "application/zip", {
            "Content-Disposition":
                f'attachment; filename="liuguang-diagnostics-{receipt}.zip"',
            "Cache-Control": "no-store",
        })


class Server(ThreadingHTTPServer):
    def __init__(self, address: tuple[str, int], args: argparse.Namespace) -> None:
        super().__init__(address, Handler)
        self.state = State(args)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=18081)
    parser.add_argument("--models", default="deepseek-flash,deepseek-v4-pro")
    parser.add_argument("--github-polls-to-bind", type=int, default=2)
    parser.add_argument("--retry-after", type=int, default=1,
                        help="seconds returned in GitHub retry_after")
    parser.add_argument("--github-bound", action="store_true",
                        help="start with the account already bound")
    args = parser.parse_args()
    server = Server((args.host, args.port), args)
    print(f"mock Liuguang quota server listening on http://{args.host}:{args.port}",
          flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
