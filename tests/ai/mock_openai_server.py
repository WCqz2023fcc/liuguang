#!/usr/bin/env python3
"""Deterministic OpenAI-compatible mock for Liuguang AI integration tests.

No real model is called. The first request asks the model to call the
configured tool; once a tool message is present the mock returns a text answer
that includes the tool result. The optional /tool endpoint can stand in for
Liuguang's own local tool bridge when testing the DSH profile without the GUI.
"""

from __future__ import annotations

import argparse
import json
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def sse(payload: dict) -> bytes:
    return ("data: " + json.dumps(payload, ensure_ascii=False) + "\n\n").encode()


class Handler(BaseHTTPRequestHandler):
    server_version = "LiuguangMock/1.0"

    def log_message(self, format: str, *args: object) -> None:
        return

    def send_json(self, payload: dict, status: int = 200) -> None:
        body = json.dumps(payload, ensure_ascii=False).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self) -> None:  # noqa: N802 - http.server API
        length = int(self.headers.get("content-length", "0"))
        raw = self.rfile.read(length)
        if self.path.endswith("/chat/completions"):
            request = json.loads(raw)
            self.server.record(request)
            self.answer_chat(request)
            return
        if self.path == "/tool":
            token = self.headers.get("x-liuguang-token", "")
            expected = self.server.bridge_token
            if expected and token != expected:
                self.send_json({"ok": False, "error": "bad bridge token"}, 401)
                return
            request = json.loads(raw)
            if request.get("tool") != self.server.tool:
                self.send_json({"ok": False, "error": "tool is not allowed"}, 400)
                return
            self.send_json({
                "ok": True,
                "result": {
                    "connected": True,
                    "serial": "MOCK-SERIAL",
                    "model": "Mock Phone",
                    "codename": "mock",
                    "android": "14",
                    "build": "MOCK.1",
                    "ab_slot": "a",
                    "unlocked": "unlocked",
                    "mode": "adb",
                    "state": "ADB 设备",
                },
            })
            return
        self.send_json({"error": "unknown path " + self.path}, 404)

    def answer_chat(self, request: dict) -> None:
        messages = request.get("messages", [])
        tool_result = None
        for message in reversed(messages):
            # Only a tool result produced after the newest user message answers
            # this turn. Earlier tool results belong to previous turns.
            if message.get("role") == "user":
                break
            if message.get("role") == "tool":
                tool_result = message.get("content", "")
                if isinstance(tool_result, list):
                    tool_result = " ".join(
                        str(block.get("text", ""))
                        for block in tool_result
                        if isinstance(block, dict)
                    )
                break

        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        base = {
            "id": "chatcmpl-mock",
            "object": "chat.completion.chunk",
            "created": int(time.time()),
            "model": self.server.model,
        }
        if self.server.no_tool:
            text = "MOCK-ANSWER\n已收到请求，未调用工具。"
            self.wfile.write(sse({
                **base,
                "choices": [{
                    "index": 0,
                    "delta": {"role": "assistant", "content": text},
                    "finish_reason": None,
                }],
            }))
            self.wfile.write(sse({
                **base,
                "choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}],
            }))
        elif tool_result is None:
            tool_name = self.server.tool
            tool_arguments = self.server.tool_arguments
            turn_index = 0
            if self.server.tool_sequence:
                turn_index = sum(
                    1 for message in messages if message.get("role") == "tool"
                )
                turn = self.server.tool_sequence[
                    min(turn_index, len(self.server.tool_sequence) - 1)
                ]
                tool_name = turn.get("tool", tool_name)
                tool_arguments = json.dumps(
                    turn.get("arguments", {}), ensure_ascii=False
                )
            self.wfile.write(sse({
                **base,
                "choices": [{
                    "index": 0,
                    "delta": {
                        "role": "assistant",
                        "tool_calls": [{
                            "index": 0,
                            "id": f"call_mock_{turn_index + 1}",
                            "type": "function",
                            "function": {"name": tool_name, "arguments": ""},
                        }],
                    },
                    "finish_reason": None,
                }],
            }))
            self.wfile.write(sse({
                **base,
                "choices": [{
                    "index": 0,
                    "delta": {"tool_calls": [{"index": 0, "function": {
                        "arguments": tool_arguments,
                    }}]},
                    "finish_reason": None,
                }],
            }))
            self.wfile.write(sse({
                **base,
                "choices": [{"index": 0, "delta": {}, "finish_reason": "tool_calls"}],
            }))
        else:
            text = "MOCK-ANSWER\n" + str(tool_result)
            self.wfile.write(sse({
                **base,
                "choices": [{
                    "index": 0,
                    "delta": {"role": "assistant", "content": text},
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
            "usage": {"prompt_tokens": 10, "completion_tokens": 5, "total_tokens": 15},
        }))
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

    def do_GET(self) -> None:  # noqa: N802 - http.server API
        if self.path.split("?", 1)[0].endswith("/models"):
            self.send_json({
                "object": "list",
                "data": [
                    {"id": model, "object": "model"}
                    for model in self.server.models
                ],
            })
            return
        self.send_json({"error": "not found"}, 404)


class Server(ThreadingHTTPServer):
    def __init__(self, address: tuple[str, int], args: argparse.Namespace):
        super().__init__(address, Handler)
        self.model = args.model
        self.tool = args.tool
        self.tool_arguments = args.tool_arguments
        self.tool_sequence = json.loads(args.tool_sequence) if args.tool_sequence else []
        self.no_tool = args.no_tool
        self.models = [item.strip() for item in args.models.split(",") if item.strip()]
        self.bridge_token = args.bridge_token
        self.log_path = args.log
        self._lock = threading.Lock()

    def record(self, request: dict) -> None:
        if not self.log_path:
            return
        with self._lock:
            with open(self.log_path, "a", encoding="utf-8") as stream:
                stream.write(json.dumps(request, ensure_ascii=False) + "\n")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=18080)
    parser.add_argument("--model", default="mock-model")
    parser.add_argument("--models", default="mock-model",
                        help="comma-separated model ids returned by GET /models")
    parser.add_argument("--tool", default="liuguang_device_state")
    parser.add_argument("--tool-arguments", default="{}",
                        help="JSON arguments used by the mock tool call")
    parser.add_argument("--tool-sequence", default="",
                        help="JSON list of {tool, arguments} chosen per user turn "
                             "(overrides --tool/--tool-arguments)")
    parser.add_argument("--no-tool", action="store_true",
                        help="always answer with plain text and never call a tool")
    parser.add_argument("--bridge-token", default="",
                        help="require this x-liuguang-token on the optional /tool endpoint")
    parser.add_argument("--log", default="", help="write received chat request JSONL here")
    args = parser.parse_args()
    server = Server((args.host, args.port), args)
    print(f"mock OpenAI server listening on http://{args.host}:{args.port}/v1", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
