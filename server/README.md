# 流光限额 API（liuguang-server）

流光客户端 AI 设置中“流光限额 API（官方）”来源的配套服务端。它提供一个 OpenAI 兼容代理：把请求转发到上游模型，按设备、IP、GitHub 账号和全局做每日 token 额度，并支持 GitHub Device Flow 登录绑定。部署可通过 `QUOTA_ANON_DEVICE_DAILY_TOKENS=0` 关闭匿名使用，此时所有每日聊天请求都必须先登录 GitHub（未绑定设备返回 403 `login_required`）。

0.2.0 新增 3+4+5 云端分享：刷机配方可上传、列出、按分享码读取、删除；失败现场诊断包（ZIP）可上传并按回执码读取。上传与删除要求设备已绑定 GitHub，按码读取不需要鉴权（分享码/回执码本身就是凭据）。客户端接入代码在主仓库的 `src/ai/ai_official.*` 与 `src/gui/ai_official_client.*`，本目录只包含服务端。

- 运行时：Node.js **22.5+**（只使用内置模块，包括 `node:sqlite`，**无 npm 依赖**）
- 持久化：SQLite，单进程使用
- 监听：默认 `127.0.0.1:8800`
- 测试：`node:test` + mock 上游 + mock GitHub，**不调用真实 API**，时间可注入

## 目录

```text
src/
  index.js       启动入口
  app.js         路由、鉴权、请求日志、设备注册、/api/me、/v1/models
  chat.js        /v1/chat/completions 转发、SSE、usage 解析与计费
  quota.js       每日额度与重置时间
  github.js      GitHub Device Flow 与设备绑定
  shares.js      3+4+5 云端分享：配方分享与诊断包回执
  store.js       SQLite 表结构与访问
  config.js      环境变量解析与校验
  http-utils.js  JSON 响应与请求体读取
  util.js        token 哈希、IP HMAC、用量估算、脱敏
  ip-key.js      IP HMAC 密钥文件
scripts/admin.js 管理 CLI
deploy/          systemd unit、Caddy/nginx 示例
test/            自动化测试
```

## 快速开始

```bash
cd server
cp .env.example .env
# 编辑 .env：至少设置 UPSTREAM_BASE_URL、UPSTREAM_API_KEY、UPSTREAM_MODELS；
# 需要 GitHub 登录时再设置 GITHUB_CLIENT_ID。
npm test
node --disable-warning=ExperimentalWarning --env-file=.env src/index.js
```

检查：

```bash
curl -sS http://127.0.0.1:8800/healthz
```

`upstream_configured` 为 `false` 时，`/v1/chat/completions` 会返回 `503 upstream_not_configured`；未设置 `GITHUB_CLIENT_ID` 时，GitHub 绑定接口返回 `503 github_not_configured`。其余接口仍可工作，方便先部署、后补密钥。

本地没有 `.env` 时也可以直接 `npm start`，但需要自行通过环境变量注入配置。**不要把 `.env`、API Key、设备 token 或服务器密码提交到仓库。**

## 工作方式

```text
流光客户端 ──Bearer 设备 token──> liuguang-server ──Bearer 上游 Key──> 上游模型
      │                               │
      └── 注册 / 查询额度 / GitHub 登录 ┘──> SQLite（只保存计数、哈希和设备/账号绑定）
```

1. 客户端匿名注册设备，拿到 `device_id` 和只返回一次的 `token`。服务端只保存 token 的 SHA-256 值。
2. 客户端把 token 当作 OpenAI API Key 使用，Base URL 指向本服务的 `/v1`。
3. 每个 `/v1/chat/completions` 请求先检查额度，再以服务端环境变量中的上游 Key 转发。不使用客户端的 Bearer 调上游。
4. 上游返回后按 `usage` 增加当天计数。超过任一日额度时返回 429 和明确错误体，不再请求上游。
5. 可选的 GitHub Device Flow 会把设备绑定到 GitHub 账号；账号额度为该账号下所有已绑定设备共享。
6. 未绑定设备在 `QUOTA_ANON_DEVICE_DAILY_TOKENS=0` 时不能调用 `/v1/chat/completions`，会收到 403 `login_required`；此时 `/api/device/register`、`/api/me`、`/v1/models` 仍然可用，绑定 GitHub 后即可正常聊天。

## API

除 `/healthz`、`/api/device/register` 和按分享码/回执码读取的公开接口
（`GET /api/recipes/{share_code}`、`GET /api/diagnostics/{receipt_code}`）外，全部接口需要：

```http
Authorization: Bearer <device token>
```

分享相关接口中，上传和删除还要求该设备已绑定 GitHub；未绑定返回 403 `login_required`。

错误统一为：

```json
{
  "error": {
    "message": "人类可读的说明",
    "type": "invalid_request_error",
    "code": "machine_readable_code"
  }
}
```

部分错误会带额外字段（例如 429 的 `scope` 与 `quota`，模型不存在的 `available_models`）。不会在错误消息、日志或响应中回显 Bearer token 或上游 Key。

### POST /api/device/register

匿名创建设备，不需要请求体（可选传 `{}`）。

```bash
curl -sS -X POST http://127.0.0.1:8800/api/device/register
```

```json
{
  "device_id": "dev_xxxxxxxxxxxxxxxx",
  "token": "lgd_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx",
  "token_type": "Bearer",
  "created_at": "2026-12-27T10:35:09.000Z"
}
```

每 IP 每日可注册次数由 `QUOTA_REGISTER_IP_DAILY` 限制（默认 20，`0` 为不限制）。超限返回 429 `registration_limit_exceeded`，错误体中包含 `limit`、`used`、`resets_at`。

### GET /api/me

```bash
curl -sS http://127.0.0.1:8800/api/me \
  -H "Authorization: Bearer $TOKEN"
```

```json
{
  "device_id": "dev_xxxxxxxxxxxxxxxx",
  "account": {
    "bound": false,
    "provider": null,
    "login": null,
    "max_devices": 3
  },
  "quota": {
    "mode": "anonymous",
    "primary_scope": "device",
    "day": "2026-12-27",
    "timezone": "Asia/Shanghai",
    "resets_at": "2026-12-27T16:00:00.000Z",
    "daily_limit": 30000,
    "used": 0,
    "remaining": 30000,
    "limits": [
      { "scope": "device", "limit": 30000, "used": 0, "remaining": 30000, "unlimited": false },
      { "scope": "ip", "limit": 500000, "used": 0, "remaining": 500000, "unlimited": false },
      { "scope": "global", "limit": 5000000, "used": 0, "remaining": 5000000, "unlimited": false }
    ]
  }
}
```

字段含义：

- `account`：GitHub 绑定状态；`max_devices` 来自 `ACCOUNT_MAX_DEVICES`。
- `quota.primary_scope` / `daily_limit` / `used`：主额度。未绑定设备的主额度是匿名设备额度；已绑定设备的主额度是账号额度，此时 `used` 也是账号的已用值。
- `quota.remaining`：**所有适用额度里最小的剩余值**，即现在实际还能使用的最多 token 数。例如账号还剩 290000，但单设备额度只剩 1000，则这里是 1000。
- `quota.limits`：每个适用额度的明细。已绑定设备的 `limits` 依次包含 `account`、`device`、`ip`、`global`。
- `limit: 0` 表示该额度不限制，`remaining` 为 `null`。
- 每日额度按 `QUOTA_TIMEZONE`（默认 `Asia/Shanghai`）的自然日计算，`resets_at` 为下一次重置时间（UTC ISO 时间）。

### GET /v1/models

返回固定模型清单，模型名来自 `UPSTREAM_MODELS`。

```bash
curl -sS http://127.0.0.1:8800/v1/models \
  -H "Authorization: Bearer $TOKEN"
```

```json
{
  "object": "list",
  "data": [
    {
      "id": "deepseek-flash",
      "object": "model",
      "created": 1798368000,
      "owned_by": "liuguang"
    }
  ]
}
```

模型清单之外的 `model` 在 `/v1/chat/completions` 中会返回 404 `model_not_found`，不会转发到上游。

### POST /v1/chat/completions

```bash
curl -sS http://127.0.0.1:8800/v1/chat/completions \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  -d '{
    "model": "deepseek-flash",
    "messages": [{"role": "user", "content": "你好"}]
  }'
```

转发规则：

- 校验 `model` 在 `UPSTREAM_MODELS` 中，并检查额度。
- 请求体字段原样保留，只在 `stream: true` 时可能写入 `stream_options.include_usage = true`（默认开启），用于获取最终 usage。非流式请求按原始字节转发。
- 转发时使用新的 `Authorization: Bearer <UPSTREAM_API_KEY>`，不携带客户端的任何请求头，也不把设备身份或 IP 发给上游。
- 上游 2xx 的普通 JSON 响应原样转发；SSE 的每个字节块原样转发，同时旁路解析 usage。
- 客户端在响应头发出前断开时，中止上游请求。响应发出后不追加、不重写内容（流中途上游失败时可能追加一条脱敏 SSE error 事件）。

#### 每日使用需登录（403 `login_required`）

当 `QUOTA_ANON_DEVICE_DAILY_TOKENS=0` 时，未绑定 GitHub 的设备调用本接口会直接返回：

```json
{
  "error": {
    "message": "每日使用需先登录 GitHub，或联系作者开号",
    "type": "authentication_error",
    "code": "login_required"
  }
}
```

请求不会转发到上游，也不会计费。完成 GitHub Device Flow 绑定后，该设备按账号、设备、IP、全局额度正常使用。匿名额度大于 0 时仍按原行为允许匿名使用并在耗尽后返回 429 `daily_quota_exceeded`。

#### usage 计费

优先使用上游的 `usage.total_tokens`；若没有 `total_tokens`，用 `prompt_tokens + completion_tokens`。每次请求都把同一个计费值同时加到适用的设备、账号、IP、全局桶。

上游没有返回 usage 时（例如 `UPSTREAM_FORCE_STREAM_USAGE=false` 的流式响应，或极少数不回 usage 的兼容服务），使用保守的字符估算作为回退，并在日志里记录 `metering: "estimated"`。**这只是估算，不是精确 tokenizer**；正常上游都会返回精确 usage。

流式请求会设置 `stream_options.include_usage: true`。极少数不支持此字段的上游可在 `.env` 设置：

```dotenv
UPSTREAM_FORCE_STREAM_USAGE=false
```

#### 额度耗尽（429）

```json
{
  "error": {
    "message": "今日设备额度已用完（上限 30000 tokens），额度将在 2026-12-27T16:00:00.000Z 重置",
    "type": "insufficient_quota",
    "code": "daily_quota_exceeded",
    "scope": "device",
    "quota": {
      "mode": "anonymous",
      "primary_scope": "device",
      "day": "2026-12-27",
      "timezone": "Asia/Shanghai",
      "resets_at": "2026-12-27T16:00:00.000Z",
      "daily_limit": 30000,
      "used": 30000,
      "remaining": 0,
      "limits": []
    }
  }
}
```

示例中 `limits` 省略；真实响应会包含完整明细。响应同时带 `Retry-After`（距离下一次重置的秒数）。额度在请求开始时检查并把用量记到请求开始当天，因此重置后可以继续使用新一天额度。

其他主要错误码：

| HTTP | code | 含义 |
| --- | --- | --- |
| 400 | `invalid_json` / `invalid_model` / `invalid_stream` / `invalid_stream_options` | 请求体不合法 |
| 401 | `invalid_api_key` | Bearer 缺失或无效 |
| 403 | `login_required` / `github_access_denied` | 匿名额度为 0 时未登录 GitHub / 用户在 GitHub 取消了授权 |
| 404 | `model_not_found` / `github_flow_not_found` | 模型不在清单 / 登录流程不存在 |
| 409 | `account_device_limit` / `device_already_bound` | 账号绑定设备数达到上限 / 设备已绑定其他账号 |
| 410 | `github_flow_expired` | GitHub 授权流程过期或设备码失效 |
| 413 | `request_too_large` | 请求体超过 `REQUEST_MAX_BYTES` |
| 429 | `daily_quota_exceeded` / `registration_limit_exceeded` / `upstream_rate_limited` | 本站额度、注册次数或上游限流 |
| 502 | `upstream_*` / `github_*` | 上游或 GitHub 不可用、拒绝、鉴权失败 |
| 503 | `upstream_not_configured` / `github_not_configured` | 尚未配置对应密钥 |
| 504 | `upstream_timeout` | 上游在超时时间内未响应 |

### GitHub OAuth（Device Flow）

需要先在 GitHub 创建 OAuth App 并启用 Device Flow（见下文“GitHub OAuth 与开户”）。无需也不需要保存 client secret。

#### POST /api/account/github/start

```bash
curl -sS -X POST http://127.0.0.1:8800/api/account/github/start \
  -H "Authorization: Bearer $TOKEN"
```

```json
{
  "status": "pending",
  "flow_id": "ghf_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx",
  "user_code": "ABCD-1234",
  "verification_uri": "https://github.com/login/device",
  "expires_in": 900,
  "interval": 5,
  "retry_after": 5
}
```

客户端把 `user_code` 和 `verification_uri` 显示给用户。`flow_id` 属于当前设备，不能跨设备使用；同一设备再次调用 start 会替换旧流程。

#### POST /api/account/github/poll

```bash
curl -sS -X POST http://127.0.0.1:8800/api/account/github/poll \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"flow_id":"ghf_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"}'
```

等待中（200）：

```json
{
  "status": "pending",
  "flow_id": "ghf_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx",
  "user_code": "ABCD-1234",
  "verification_uri": "https://github.com/login/device",
  "expires_in": 895,
  "interval": 5,
  "retry_after": 5
}
```

客户端应按 `retry_after` 秒数轮询。服务端在间隔内不会再次请求 GitHub，直接返回 pending。GitHub 返回 `slow_down` 时，服务端把间隔加 5 秒并在响应里返回新的 `interval` / `retry_after`。

绑定成功（200）：

```json
{
  "status": "bound",
  "account": {
    "bound": true,
    "provider": "github",
    "login": "octocat",
    "max_devices": 3
  }
}
```

其他终态：403 `github_access_denied`、409 `account_device_limit`、409 `device_already_bound`、410 `github_flow_expired`。绑定成功后该设备立即切换到账号额度；账号额度跨该账号下所有绑定设备共享。

#### DELETE /api/account/github

设备自助解除绑定：

```bash
curl -sS -X DELETE http://127.0.0.1:8800/api/account/github \
  -H "Authorization: Bearer $TOKEN"
```

返回 `{"status":"unbound","account":{"bound":false,...}}`。解除后设备恢复未绑定状态，并释放该账号的一个设备名额；如果 `QUOTA_ANON_DEVICE_DAILY_TOKENS=0`，聊天接口会立即重新返回 403 `login_required`。若需要换绑另一个 GitHub 账号，先解除再重新 start/poll。

### 3+4+5 云端分享

接口一览：

| 方法 | 路径 | 鉴权 | 说明 |
| --- | --- | --- | --- |
| `POST` | `/api/recipes` | Bearer + 已绑定 GitHub | 上传配方 JSON |
| `GET` | `/api/recipes` | Bearer（未绑定返回空列表） | 列出自己账号上传的配方 |
| `GET` | `/api/recipes/{share_code}` | 无（分享码即凭据） | 按分享码读取配方 |
| `DELETE` | `/api/recipes/{share_code}` | Bearer + 已绑定 GitHub | 删除自己账号的配方 |
| `POST` | `/api/diagnostics` | Bearer + 已绑定 GitHub | 上传诊断包 ZIP 原始字节 |
| `GET` | `/api/diagnostics/{receipt_code}` | 无（回执码即凭据） | 按回执码下载诊断包 ZIP |

分享码格式为 `rc_` + 22 位 base64url；诊断包回执码格式为 `dg_` + 22 位 base64url，均由 `crypto.randomBytes(16)` 生成（128 位熵）。上传/删除在未绑定 GitHub 时返回与聊天接口相同的 403 `login_required`（`type: "authentication_error"`，message 为“每日使用需先登录 GitHub，或联系作者开号”）。

#### POST /api/recipes

请求体就是客户端导出的配方 JSON 原件（与 `<data>/recipes/<id>.json` 相同），最大 256 KiB：

```bash
curl -sS -X POST http://127.0.0.1:8800/api/recipes \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/json" \
  --data-binary @recipe.json
```

```json
{
  "share_code": "rc_xxxxxxxxxxxxxxxxxxxxxx",
  "name": "K40 boot 替换",
  "recipe_id": "recipe-20261227-000000-123",
  "created_at": "2026-12-29T10:00:00.000Z",
  "expires_at": "2027-01-28T10:00:00.000Z",
  "size_bytes": 912
}
```

服务端基础校验（失败返回 400 `invalid_recipe`；JSON 解析失败返回 400 `invalid_json`）：

- `version` 必须为 `1`；
- `name` 非空、不含 CR/LF、不超过 200 个字符；
- `id` 若存在只能是 `[A-Za-z0-9._-]{1,128}`（不能是 `.`/`..`）；
- `device` 若存在必须是对象，`model`/`codename`/`build` 若存在必须是字符串；
- `files` 若存在是数组（最多 500 项），每项含非空 `path` 与 64 位十六进制 `sha256`；
- `steps` 必须是非空数组（最多 200 项），每项 `tool` 只能是 `liuguang_backup`、`liuguang_flash`、`liuguang_erase`、`liuguang_reboot`，`arguments` 若存在必须是对象；参数级白名单与镜像路径校验仍由客户端导入/回放时完成。

**`files[].path` 的分享语义**：服务端把上传的配方文档**原样保存**，不会改写、截断、脱敏或替换 `files[].path`，也不会检查该路径是否为绝对路径或文件是否存在；只校验它是非空字符串且 `sha256` 是 64 位十六进制。上传原样导出文档是默认约定。若客户端出于隐私考虑在上传前处理路径（例如只保留文件名），必须自行保证导入端能重新绑定本地文件并通过客户端自己的 `validate_recipe`；否则导入后无法回放。建议客户端导入时按 `files[].sha256` 绑定用户本机文件并改写为本地路径后再保存/回放。

#### GET /api/recipes

```bash
curl -sS http://127.0.0.1:8800/api/recipes \
  -H "Authorization: Bearer $TOKEN"
```

```json
{
  "items": [
    {
      "share_code": "rc_xxxxxxxxxxxxxxxxxxxxxx",
      "name": "K40 boot 替换",
      "recipe_id": "recipe-20261227-000000-123",
      "created_at": "2026-12-29T10:00:00.000Z",
      "expires_at": "2027-01-28T10:00:00.000Z",
      "size_bytes": 912,
      "fetch_count": 3,
      "last_fetched_at": "2026-12-29T10:05:00.000Z"
    }
  ],
  "limit": 100,
  "max_upload_bytes": 262144
}
```

按创建时间倒序；分享属于 GitHub 账号而非单台设备，同一账号下任一台已绑定设备上传的配方都会出现在列表里。未绑定设备调用返回 200 和空 `items`。

#### GET /api/recipes/{share_code}

无需鉴权：

```bash
curl -sS http://127.0.0.1:8800/api/recipes/rc_xxxxxxxxxxxxxxxxxxxxxx
```

```json
{
  "share_code": "rc_xxxxxxxxxxxxxxxxxxxxxx",
  "name": "K40 boot 替换",
  "recipe_id": "recipe-20261227-000000-123",
  "created_at": "2026-12-29T10:00:00.000Z",
  "expires_at": "2027-01-28T10:00:00.000Z",
  "size_bytes": 912,
  "recipe": {
    "version": 1,
    "name": "K40 boot 替换",
    "steps": [{ "tool": "liuguang_reboot", "arguments": { "target": "system" }, "note": "" }]
  }
}
```

不存在、已过期或格式不合法一律返回 404 `recipe_not_found`（不区分删除与过期）。每次成功读取会增加 `fetch_count` 并更新 `last_fetched_at`。

#### DELETE /api/recipes/{share_code}

```bash
curl -sS -X DELETE http://127.0.0.1:8800/api/recipes/rc_xxxxxxxxxxxxxxxxxxxxxx \
  -H "Authorization: Bearer $TOKEN"
```

```json
{ "deleted": true, "share_code": "rc_xxxxxxxxxxxxxxxxxxxxxx", "deleted_at": "2026-12-29T10:10:00.000Z" }
```

不存在或已过期返回 404 `recipe_not_found`；属于其他账号返回 403 `not_owner`（`type: "permission_error"`）。删除成功后该分享码立即失效，并释放该账号的一个活跃配方名额。

#### POST /api/diagnostics

请求体是诊断包 ZIP 的原始字节（不是 JSON、不是 multipart），最大 5 MiB，必须以 `PK\x03\x04` 开头（空体或非 ZIP 返回 400 `invalid_zip`）：

```bash
curl -sS -X POST http://127.0.0.1:8800/api/diagnostics \
  -H "Authorization: Bearer $TOKEN" \
  -H "Content-Type: application/zip" \
  --data-binary @liuguang-diagnostics-20261229T100000Z.zip
```

```json
{
  "receipt_code": "dg_xxxxxxxxxxxxxxxxxxxxxx",
  "size_bytes": 18432,
  "sha256": "64 位十六进制 SHA-256",
  "created_at": "2026-12-29T10:00:00.000Z",
  "expires_at": "2027-01-05T10:00:00.000Z"
}
```

服务端不解析、不解压、不二次脱敏 ZIP；客户端上传前必须已经完成本地脱敏。**回执码只在这次响应中返回**，服务端只保存它的 SHA-256，之后无法从服务器找回，请客户端自行保存。

#### GET /api/diagnostics/{receipt_code}

无需鉴权。成功时直接返回 ZIP 字节：

```bash
curl -sS -o diagnostics.zip \
  http://127.0.0.1:8800/api/diagnostics/dg_xxxxxxxxxxxxxxxxxxxxxx
```

响应头：`Content-Type: application/zip`、`Content-Disposition: attachment; filename="liuguang-diagnostics-<receipt_code>.zip"`、`Content-Length`、`Cache-Control: no-store`。不存在或已过期返回 JSON 404 `diagnostic_not_found`。每次成功下载会增加服务端内部的读取计数。

#### 分享错误码与限制

| HTTP | code | 含义 |
| --- | --- | --- |
| 400 | `invalid_json` / `invalid_recipe` / `invalid_zip` | 请求体不是合法 JSON / 配方校验失败 / 诊断包不是 ZIP |
| 401 | `invalid_api_key` | Bearer 缺失或无效 |
| 403 | `login_required` / `not_owner` | 未绑定 GitHub / 删除其他账号的配方 |
| 404 | `recipe_not_found` / `diagnostic_not_found` | 分享码或回执码不存在、已过期（含格式不合法） |
| 405 | `method_not_allowed` | 方法不允许，响应带 `Allow` |
| 413 | `request_too_large` | 超过对应上传体上限 |
| 429 | `share_rate_limit_exceeded` | 当日上传/读取次数超限，带 `Retry-After`、`scope`、`limit`、`used`、`remaining`、`resets_at` |
| 429 | `share_limit_exceeded` | 账号活跃分享数达到上限，带 `scope`、`limit`、`used`、`remaining` |

`share_rate_limit_exceeded` 的 `scope` 取值：`recipe_upload`、`diagnostic_upload`、`recipe_fetch`、`diagnostic_fetch`；`share_limit_exceeded` 的 `scope` 取值：`recipe_active`、`diagnostic_active`。所有每日次数按 `QUOTA_TIMEZONE` 自然日重置，与 token 额度相互独立，只共用 `daily_usage` 计数表。

保留期从上传时间起算（默认配方 30 天、诊断包 7 天）；读取到过期记录返回 404，过期行会在此后任一分享请求开始时顺带删除（没有独立清理定时器，因此过期数据可能短暂留在库中但已不可访问）。

### GET /healthz

无需鉴权：

```json
{
  "ok": true,
  "service": "liuguang-server",
  "version": "0.2.0",
  "time": "2026-12-27T10:35:09.000Z",
  "upstream_configured": true,
  "github_configured": true
}
```

只暴露整合是否已配置，不返回任何密钥或限额细节。

## 配额

所有额度都以 **token** 计，每日按 `QUOTA_TIMEZONE` 重置。每个适用额度独立累计；任一额度已用满即返回 429。

| 环境变量 | 默认 | 适用对象 | 说明 |
| --- | ---: | --- | --- |
| `QUOTA_ANON_DEVICE_DAILY_TOKENS` | 30000 | 未绑定设备 | 匿名设备每日上限；`0` 表示禁止匿名聊天（必须登录 GitHub），不是不限 |
| `QUOTA_DEVICE_DAILY_TOKENS` | 150000 | 已绑定设备 | 绑定账号后的单设备每日上限 |
| `QUOTA_ACCOUNT_DAILY_TOKENS` | 300000 | GitHub 账号 | 同一账号所有绑定设备共享 |
| `QUOTA_IP_DAILY_TOKENS` | 500000 | 客户端 IP | 同一 IP 下所有匿名/绑定设备合计 |
| `QUOTA_GLOBAL_DAILY_TOKENS` | 5000000 | 全体 | 全局每日上限，达到后所有新请求 429 |
| `QUOTA_REGISTER_IP_DAILY` | 20 | 客户端 IP | 每 IP 每日可注册的设备数（单位是“次”，不是 token） |

规则：

- 除 `QUOTA_ANON_DEVICE_DAILY_TOKENS` 外，`0` 表示对应额度不设上限（不推荐关闭全局上限）。`QUOTA_ANON_DEVICE_DAILY_TOKENS=0` 是特殊语义：关闭匿名聊天，未绑定设备调用 `/v1/chat/completions` 返回 403 `login_required`。`QUOTA_REGISTER_IP_DAILY=0` 表示不限注册次数。
- 额度检查在**请求开始前**完成，只判断是否还有余额；token 在**上游返回后**按 usage 结算，不按请求大小预扣。因此单个大请求或多个并发在途请求都可能让当日最终用量超过上限（一次请求的 usage 会全额计入），达到上限后所有后续新请求立刻 429。若需要严格不超卖，需要在此基础上增加按最大输出预占（reservation）或串行化机制，本版未实现。
- 429 针对具体耗尽项返回 `error.scope`。账号额度耗尽返回 `scope: "account"`，单设备上限返回 `"device"`，IP 返回 `"ip"`，全局返回 `"global"`。
- 绑定账号后设备会成为 `device + account + ip + global` 的交集，`/api/me` 的 `remaining` 是交集后的实际剩余值。
- 注册设备也受每 IP 配额保护；该限制按 IP 运行当日计数，不保存原始 IP。
- 如果部署在本机反向代理之后，`X-Forwarded-For` 取最右一项（由可信代理追加的地址）作为客户端 IP；客户端自己伪造的前缀不会被采用。只有在 `TRUST_PROXY=true` 时才读取该头。

## GitHub OAuth 与开户

本服务没有用户名/密码账户，也没有“后台手工建号”接口。**账号就是 GitHub 账号**：设备完成 GitHub Device Flow 后自动绑定 / 创建账号记录并进入账号额度。设备数上限用于防止一个账号被无限分享。

### 首次启用步骤

1. 登录 GitHub，打开 **Settings → Developer settings → OAuth Apps → New OAuth App**。
2. 填写名称、主页 URL；Authorization callback URL 可填任意合法 URL（Device Flow 不使用回调）。
3. 在 OAuth App 设置中勾选 **Enable Device Flow**。
4. 复制 **Client ID**（不是会泄露的 client secret），写入服务端 `.env`：

   ```dotenv
   GITHUB_CLIENT_ID=Iv1xxxxxxxxxxxxxxxx
   GITHUB_SCOPE=read:user
   ```

5. `systemctl restart liuguang-server`，确认 `/healthz` 的 `github_configured` 为 `true`。

Device Flow 不需要 client secret，服务端也**不会保存 GitHub access_token**：拿到用户 access_token 后只调用一次 `GET /user` 取 `id` 与 `login`，随后立即丢弃，不落库、不写日志。数据库里只保留账号的 GitHub 数字 id、login 和设备绑定关系；OAuth 登录流程临时保存尚未完成的 `device_code`，在成功/过期/失败后删除。

### 用户侧流程（客户端接入时）

1. `POST /api/device/register` 获取 token。
2. `POST /api/account/github/start`，展示 `user_code` 与 `verification_uri`。
3. 用户打开 GitHub 输入 code 并授权。
4. 客户端按 `retry_after` 秒轮询 `POST /api/account/github/poll`，直到 `status: "bound"`。
5. 调 `GET /api/me` 刷新额度与绑定状态（此后 `account.bound=true`，`quota.mode="account"`）。
6. 变更账号额度只需修改 `.env` 中的 `QUOTA_*` 并重启服务，无需数据库迁移。

一个设备同时只能绑定一个 GitHub 账号；一个 GitHub 账号最多绑定 `ACCOUNT_MAX_DEVICES` 台设备。达到上限时用户需先在旧设备调用 `DELETE /api/account/github` 释放名额。v1 没有邀请码、白名单或按账号单独配额；如需限制特定人群，请在网络层处理，或调低全局/账号额度。

### 管理 CLI

管理操作通过本机 CLI 完成，不暴露 HTTP 管理接口。用服务用户运行，避免以 root 创建 SQLite 文件：

```bash
cd /home/liuguang/liuguang-server
NODE=/home/liuguang/liuguang-server/runtime/node/bin/node
sudo -u liuguang "$NODE" --disable-warning=ExperimentalWarning --env-file=.env \
  scripts/admin.js list

sudo -u liuguang "$NODE" --disable-warning=ExperimentalWarning --env-file=.env \
  scripts/admin.js unbind dev_xxxxxxxxxxxxxxxx

sudo -u liuguang "$NODE" --disable-warning=ExperimentalWarning --env-file=.env \
  scripts/admin.js revoke dev_xxxxxxxxxxxxxxxx
```

- `list`：列出账号、设备、当天用量计数器；加 `--json` 输出机器可读 JSON。
- `unbind <device_id>`：解除该设备的 GitHub 绑定，设备 token 保留，释放账号设备名额。
- `revoke <device_id>`：删除设备；该设备的 token 立刻失效，相关 OAuth 流程与用量记录不再归属该设备。
- 管理输出不包含 Bearer token（服务端从未保存明文 token）和任何上游/GitHub 密钥。

“开户”即完成上面的 GitHub OAuth 配置后，让用户在客户端完成 Device Flow；无需管理员逐人开通。若需要停用某人，可 `revoke` 其设备（客户端需要重新注册），或暂时调低限额 / 临时关闭上游 Key。当前版本不支持管理员手工创建 GitHub 账号、邀请码或按账号单独设额度。

## 环境变量

完整模板见 [`.env.example`](.env.example)。未知键会被忽略；布尔值接受 `true/false/1/0/yes/no/on/off`；数值必须是非负整数。

| 变量 | 默认值 | 说明 |
| --- | --- | --- |
| `HOST` | `127.0.0.1` | 监听地址。无域名临时模式才改为 `0.0.0.0` |
| `PORT` | `8800` | 监听端口 |
| `DB_PATH` | `./data/liuguang.sqlite3` | SQLite 文件路径；相对路径按启动工作目录解析 |
| `TRUST_PROXY` | `false` | 是否信任 `X-Forwarded-For`；仅本机反向代理后设为 `true` |
| `QUOTA_TIMEZONE` | `Asia/Shanghai` | 每日额度重置时区（IANA 名称） |
| `QUOTA_ANON_DEVICE_DAILY_TOKENS` | `30000` | 未绑定设备的每日 token 额度；`0` 表示禁止匿名聊天（需登录 GitHub） |
| `QUOTA_DEVICE_DAILY_TOKENS` | `150000` | 已绑定设备的每日 token 额度，`0` 不限 |
| `QUOTA_ACCOUNT_DAILY_TOKENS` | `300000` | GitHub 账号的每日 token 额度，`0` 不限 |
| `QUOTA_IP_DAILY_TOKENS` | `500000` | 客户端 IP 的每日 token 额度，`0` 不限 |
| `QUOTA_GLOBAL_DAILY_TOKENS` | `5000000` | 全局每日 token 上限，`0` 不限 |
| `QUOTA_REGISTER_IP_DAILY` | `20` | 每 IP 每日最多注册设备数，`0` 不限 |
| `ACCOUNT_MAX_DEVICES` | `3` | 每个 GitHub 账号最多绑定的设备数，最小 1 |
| `REQUEST_MAX_BYTES` | `1048576` | 单个请求体最大字节数 |
| `SHARE_RECIPE_MAX_BYTES` | `262144` | 配方分享上传体上限（256 KiB） |
| `SHARE_DIAGNOSTICS_MAX_BYTES` | `5242880` | 诊断包上传体上限（5 MiB） |
| `SHARE_RECIPE_TTL_DAYS` | `30` | 配方分享保留天数（最小 1） |
| `SHARE_DIAGNOSTIC_TTL_DAYS` | `7` | 诊断包保留天数（最小 1） |
| `SHARE_RECIPES_PER_ACCOUNT` | `100` | 每个 GitHub 账号最多保留的活跃配方分享数，最小 1 |
| `SHARE_DIAGNOSTICS_PER_ACCOUNT` | `20` | 每个 GitHub 账号最多保留的活跃诊断包数，最小 1 |
| `SHARE_RECIPE_UPLOADS_PER_DEVICE_DAILY` | `30` | 每台设备每日配方上传次数，`0` 不限 |
| `SHARE_DIAGNOSTIC_UPLOADS_PER_DEVICE_DAILY` | `10` | 每台设备每日诊断包上传次数，`0` 不限 |
| `SHARE_RECIPE_FETCHES_PER_IP_DAILY` | `300` | 每 IP 每日按分享码读取配方次数，`0` 不限 |
| `SHARE_DIAGNOSTIC_FETCHES_PER_IP_DAILY` | `60` | 每 IP 每日按回执码下载诊断包次数，`0` 不限 |
| `UPSTREAM_BASE_URL` | 空 | 上游 OpenAI 兼容 API 根地址，例如 `https://api.deepseek.com/v1` |
| `UPSTREAM_API_KEY` | 空 | 上游 API Key，**只放在环境变量/`.env`** |
| `UPSTREAM_MODELS` | `deepseek-flash,deepseek-v4-pro` | 逗号分隔的公开模型清单；调用不在清单中的模型会被拒绝 |
| `UPSTREAM_FORCE_STREAM_USAGE` | `true` | 流式请求是否自动加 `stream_options.include_usage=true` |
| `UPSTREAM_HEADERS_TIMEOUT_MS` | `60000` | 等待上游响应头的超时 |
| `UPSTREAM_IDLE_TIMEOUT_MS` | `120000` | 上游响应体/SSE 两个数据块之间的空闲超时 |
| `UPSTREAM_MAX_RESPONSE_BYTES` | `8388608` | 非流式上游响应体上限 |
| `GITHUB_CLIENT_ID` | 空 | GitHub OAuth App Client ID；空表示未启用 GitHub 绑定 |
| `GITHUB_SCOPE` | `read:user` | Device Flow 请求的 scope；可留空 |
| `GITHUB_OAUTH_BASE` | `https://github.com` | GitHub OAuth 基地址（测试/GitHub Enterprise 时可改） |
| `GITHUB_API_BASE` | `https://api.github.com` | GitHub API 基地址 |
| `GITHUB_TIMEOUT_MS` | `15000` | GitHub 请求超时 |
| `LOG_LEVEL` | `info` | `debug` / `info` / `warn` / `error` |

注意：

- `UPSTREAM_BASE_URL` 应填写上游需要的根路径。服务端会在其后拼接 `/chat/completions`。如果上游要求 `/v1` 前缀（DeepSeek 兼容地址为 `https://api.deepseek.com/v1`），必须包含在 `UPSTREAM_BASE_URL` 中。
- `UPSTREAM_MODELS` 的默认值按当前 DeepSeek 官方模型名给出（`deepseek-flash`、`deepseek-v4-pro`）；改用其他上游时请按实际上游模型名修改。
- `UPSTREAM_API_KEY` 只来自环境，不写入 SQLite、日志或响应。
- 如果只设置 Key 而 `UPSTREAM_BASE_URL` 为空，或反过来，服务仍能启动，但聊天接口返回 503，并打印配置警告。

## 部署

### 目录、用户与权限（推荐）

```text
/home/liuguang/                       系统用户 liuguang 的家目录
/home/liuguang/liuguang-server/       程序（root 所有，服务用户只读）
  runtime/node/                       Node.js 22 便携运行时
  src/ scripts/ deploy/ test/         代码与测试
  .env                                root:liuguang 0640，含密钥
  data/                               liuguang:liuguang 0700（SQLite、WAL、ip-hmac.key）
```

```bash
sudo useradd --system --create-home --home-dir /home/liuguang \
  --shell /usr/sbin/nologin liuguang
sudo install -d -o root -g root -m 0755 /home/liuguang/liuguang-server

# 将 server/ 下文件放到 /home/liuguang/liuguang-server/（root 所有）
sudo install -d -o liuguang -g liuguang -m 0700 /home/liuguang/liuguang-server/data
sudo install -g liuguang -m 0640 .env.example /home/liuguang/liuguang-server/.env
sudo -e /home/liuguang/liuguang-server/.env
```

Node.js 22 运行时可以系统安装后把 unit 的 `ExecStart` 改为 `/usr/bin/node`，也可以像本仓库的 unit 那样使用便携运行时：

```bash
NODE_VERSION=v22.22.1
cd /tmp
curl -fsSLO "https://nodejs.org/dist/${NODE_VERSION}/node-${NODE_VERSION}-linux-x64.tar.xz"
curl -fsSLO "https://nodejs.org/dist/${NODE_VERSION}/SHASUMS256.txt"
grep "node-${NODE_VERSION}-linux-x64.tar.xz" SHASUMS256.txt | sha256sum -c -
sudo install -d -o root -g root -m 0755 /home/liuguang/liuguang-server/runtime
sudo tar -xJf "node-${NODE_VERSION}-linux-x64.tar.xz" -C /home/liuguang/liuguang-server/runtime
sudo mv "/home/liuguang/liuguang-server/runtime/node-${NODE_VERSION}-linux-x64" \
        /home/liuguang/liuguang-server/runtime/node
```

安装 systemd 服务：

```bash
sudo install -m 0644 deploy/liuguang-server.service /etc/systemd/system/liuguang-server.service
sudo systemctl daemon-reload
sudo systemctl enable --now liuguang-server
sudo systemctl status liuguang-server --no-pager
sudo journalctl -u liuguang-server -n 80 --no-pager
```

如程序目录、Node 路径或数据目录与 unit 中不同，请同步修改 unit 里的 `WorkingDirectory`、`EnvironmentFile`、`ExecStart` 和 `ReadWritePaths`。

### 有域名：HTTPS 反向代理（推荐）

1. 把域名 A/AAAA 解析到服务器。
2. `.env` 设置：
   ```dotenv
   HOST=127.0.0.1
   TRUST_PROXY=true
   ```
3. 按 [Caddyfile 示例](deploy/Caddyfile.example) 或 [nginx 示例](deploy/nginx.conf.example) 配置 HTTPS 并重启反代；同时用防火墙阻止公网直接访问 8800。
4. 确认 `https://api.example.com/healthz` 可访问。

分享接口的诊断包默认最大 5 MiB，反向代理的请求体上限必须大于该值（示例 nginx 的 `client_max_body_size` 与 Caddy 的 `request_body max_size` 均为 8m/8MB）；否则 5 MiB 以内的诊断包会先被反代以 413 拒绝。修改反代配置后记得 `nginx -t && systemctl reload nginx`（或重载 Caddy）。

不要给反代开启记录 `Authorization` 的选项（Caddy 的 `log_credentials`、nginx 自定义 `$http_authorization` 日志字段等）。示例配置均使用默认的脱敏/不记录 Authorization 行为。

如果 443 已被同一台机器上的其他站点占用，不要停掉现有 Web 服务器：为本站新增独立站点/vhost，再把请求反代到 `127.0.0.1:8800`，保持其他站点配置不变。当前官方部署即采用同机 nginx 独立 vhost；证书通过 Let's Encrypt TLS-ALPN-01 签发，由每日检查的 systemd timer 自动续期（仅在证书临近到期时短暂让出 443）。对外 Base URL 为：

```text
https://8.133.162.243.sslip.io/v1
```

### 没有域名时（仅临时）

```dotenv
HOST=0.0.0.0
PORT=8800
TRUST_PROXY=false
```

在云安全组/防火墙放行 8800 后，客户端直接访问 `http://<服务器 IP>:8800`。

> **⚠️ 明文风险**：这种模式下设备注册、Bearer token、`/api/me`、对话请求/响应、SSE 内容以及 GitHub 登录码都会以明文 HTTP 经过公网。任何能监听链路的人都可以读取或篡改它们（Bearer token 被截获后可直接消耗额度；对话内容也会暴露）。它只适合临时联调或受控内网，**不要长期对公网开放**。请尽快配置域名和 HTTPS 反代，把 `HOST` 改回 `127.0.0.1` 并用防火墙关闭 8800 的直接公网访问。

### 运维

- 日志：`journalctl -u liuguang-server -f`。日志为 JSON 行，只包含请求 ID、方法、路径、状态码、耗时、设备 ID、上游状态、用量等；不包含请求体、响应体、Authorization、上游 Key 或 GitHub access_token。
- 备份：停服务后复制 `data/liuguang.sqlite3`（以及同目录下存在时的 `-wal`/`-shm` 和 `ip-hmac.key`）；或使用 SQLite 在线备份工具。`ip-hmac.key` 丢失只会使 IP 计数桶重新开始，不影响设备 token 与账号绑定。
- 升级：替换程序文件 → `sudo systemctl restart liuguang-server` → 查看 `/healthz` 与 journal。SQLite 文件会保持在 `data/`。
- 安全更新：升级依赖前先跑 `npm test`。本服务 runtime 没有第三方 npm 包，攻击面主要来自 Node 本身、GitHub 与上游响应。

## 测试

```bash
npm test
```

测试使用 `node:test`，不安装任何依赖：

- 使用本机 mock 上游测量非流式/SSE 转发、原始请求体是否被改写、usage 计费、无 usage 回退估算、429 体、各种非法输入；
- 验证 `QUOTA_ANON_DEVICE_DAILY_TOKENS=0` 时匿名设备聊天返回 403 `login_required` 且不请求上游，绑定 GitHub 后恢复聊天，解绑后重新要求登录；匿名额度大于 0 时仍按原 429 额度错误处理；
- 注入虚拟时钟验证跨日重置、GitHub 流程过期、轮询间隔；
- mock GitHub Device Flow 验证绑定、设备数上限、账号共享额度、解绑、access_token 不落库不落日志；
- 验证 Bearer token、上游 Key、对话正文不出现于日志与 SQLite，文件权限为 0600/0700；
- 分享接口的 mock 测试（`test/share.test.js`）覆盖未绑定 403 `login_required`、公开按码读取、配方上传/列表/读取/删除与跨账号 `not_owner`、配方基础校验与 413、诊断包 ZIP 原样往返与非法上传、每日上传/读取限流与跨日重置、账号活跃上限与删除释放名额、过期 404 与清理、分享码/回执码和内容不写日志、诊断包回执码不以明文入库，以及 `/healthz` 版本号；
- `test/helpers.js` 中的 `localOnlyFetch` 会拒绝任何非本机 HTTP 地址，保证测试不调用真实 API。

## 数据与隐私

SQLite 中的表：

| 表 | 内容 |
| --- | --- |
| `devices` | 设备 ID、token 的 SHA-256、创建时间、绑定的账号内部 ID |
| `accounts` | GitHub provider、GitHub 数字 id、login、创建/更新时间 |
| `oauth_flows` | 进行中的 GitHub Device Flow：flow id 的哈希、设备、GitHub device_code、user_code、地址、过期/轮询时间；成功/过期/失败后删除 |
| `daily_usage` | 按天、作用域（device/account/ip/global/register_ip）、主体的 token 或注册次数计数 |
| `shared_recipes` | 配方分享：分享码（明文，列表需要）、所属账号/设备、名称、配方 ID、原始配方 JSON、大小、创建/过期时间、读取次数与最近读取时间 |
| `shared_diagnostics` | 诊断包分享：回执码的 SHA-256、所属账号/设备、ZIP 字节、大小、ZIP 的 SHA-256、创建/过期时间、读取次数与最近读取时间 |

隐私设计：

- 不保存对话正文、system prompt、工具调用内容、上游响应内容；只保留 token 统计和临时 SSE 字符计数。
- 不保存明文设备 token；只保存 SHA-256，客户端拿到的 token 只在注册响应里出现一次。
- 不保存原始 IP；IP 只以 `HMAC-SHA256(ip-hmac.key, IP)` 作为日计数键。`ip-hmac.key` 位于 `data/`，首次启动生成，权限 0600。
- 不保存上游 API Key 到数据库；它只来自环境变量。
- 不保存 GitHub access_token；只临时使用一次去获取用户 id/login。
- 日志不记录请求/响应体、请求头或 URL 查询串；设备 ID 可出现在日志里，但它不是 token。OAuth 的 flow_id、device_code 不写日志。
- 分享请求的应用日志（journal）把 `/api/recipes/<code>`、`/api/diagnostics/<code>` 记录为 `/api/recipes/:code`、`/api/diagnostics/:code`，不写分享码/回执码；配方内容和诊断包内容也不写日志。示例 nginx 配置通过 `map` + `log_format` 对反向代理访问日志做同样的掩码（官方部署已启用）；Caddy 默认访问日志会记录 URI，使用分享功能时应过滤 `request>uri` 或关闭访问日志。`daily_usage` 中按 IP 的读取计数键继续使用 `HMAC-SHA256(ip-hmac.key, IP)`，不保存原始 IP。
- 配方内容与诊断包 ZIP 是为分享功能有意保存的数据，保存在 `data/liuguang.sqlite3` 中；服务端依赖数据目录 0700 / 数据库 0600 的文件权限和接口鉴权保护它们。诊断包回执码只保存 SHA-256；配方分享码需在列表中再次显示，故以明文保存。
- 目前 `daily_usage` 不做自动清理；它只包含计数与伪匿名键，不含对话内容。长期运行时可定期备份/清理旧日期行或重建数据库（重建会丢失设备 token 与绑定，请谨慎）。

## 限制与后续

- 3+4+5 分享接口已实现；当前限制：诊断包没有列表和删除接口，只能等待过期；过期分享在后续分享请求时惰性清理，没有独立定时器；服务端不解压也不二次脱敏诊断包，脱敏由客户端在上传前完成；按码读取不要求登录，任何拿到分享码/回执码的人都能读取，码等同凭据；没有生成二维码或公开分享页面。
- 客户端官方来源已接入（默认来源、设备 token 持久化、模型/额度、GitHub 登录/解绑）；客户端与服务端的自动化测试均使用 mock，不调用真实上游或真实 GitHub。
- 单进程 + SQLite 部署；不支持多实例共享状态/水平扩展。
- 额度检查为“请求前检查、完成后结算”，并发在途请求可能略超当日上限（见“配额”）。
- 账号是 GitHub 身份；没有邀请码、白名单、按账号手工配额。
- 设备 token 不过期，也没有用户侧轮换；管理 CLI 的 `revoke` 可使其失效。
- 上游流式响应必须明确带 `Content-Type: text/event-stream`；其他 2xx 按 JSON 处理。
- 无 usage 时的回退计费是近似估算，不适用于以图片/大附件为主且上游不返回 usage 的场景。
- 未实现 refresh token、GitHub OAuth 回调式 Web 登录或邮件通知。
- 没有域名时的明文模式只应临时使用。

## 与客户端“官方来源”的对应

客户端接入时可按 OpenAI 兼容客户端配置：

```text
Base URL:  https://8.133.162.243.sslip.io/v1
API Key:   设备注册返回的 token
Model:     /v1/models 返回的 id（默认 deepseek-flash / deepseek-v4-pro）
```

客户端需要：

1. 首次使用调用 `/api/device/register` 并安全保存 token；
2. 用 `GET /api/me` 判断 `account.bound`：未绑定且官方服务关闭匿名使用时，禁止发送并提示先登录 GitHub；
3. 需要 GitHub 登录时调用 start/poll，显示 code 和 `verification_uri`；
4. 遇 429 时读取错误体的 `message`、`scope`、`Retry-After`，不要盲目重试；遇 401 时重新注册设备；遇 403 `login_required` 时引导登录 GitHub；
5. 不要把 token 写入 AI 可见日志或插件环境变量之外的持久化明文。

客户端（主仓库）已完成官方来源接入并设为默认：首次使用时注册设备，token 保存在本机 AI 数据目录的 `ai/device-token`（POSIX 0600），模型和额度来自本服务，GitHub Device Flow 绑定/解绑已接通；未绑定账号时禁止发送并提示登录，绑定后自动解除禁用并显示账号额度和剩余量。429 显示服务端原因且不自动重试，401 可重新注册设备，403 `login_required` 引导登录 GitHub。客户端设置页与失败处理的完整说明见主仓库 `docs/ai-assistant.md`。
