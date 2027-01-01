# 流光刷机助手提示词

这是面向流光（Liuguang）的独立 DeepSeek Harness（DSH）Host 插件 bundle，用于把流光刷机助手的系统提示词注入一个 DSH profile 中的每个会话。它只贡献文本：不提供插件界面、不联网、不自行新增工具。

提示词中列出的 `liuguang_*` 工具由流光注册并实现。本 bundle 也不创建带采集时间的“当前设备”上下文快照和强制确认弹窗；这些属于流光宿主的职责。宿主快照按连接模式隔离（ADB ↔ fastboot/fastbootd 切换时旧模式字段立即失效，只保留序列号与已确认的机型/代号缓存，其余字段重查并在界面显示“读取中”）。提示词要求助手把设备上下文当作快照，涉及当前模式、状态、槽位或连接情况时先调用 `liuguang_device_state` 实时重读，并以工具结果为准。

## 环境要求

- DSH `0.3.x`；本版本声明 `engines.dsh: ^0.3.0-rc.4`，已在 `0.3.0-rc.4` 上验证。
- profile 组合了 `@deepseek-ai/dsh-system-prompt`（基于 `@deepseek-ai/dsh-base` 的 profile 均满足）。
- 流光已注册 `liuguang_*` 只读工具和动作工具。

## 安装

### 流光内嵌 profile（推荐）

流光宿主会自动安装本 bundle：`ensure_profile` 把随包的 `plugins/liuguang-assistant-prompt` 复制到内嵌 profile 的 `node_modules/liuguang-dsh-assistant-prompt`，并把 `liuguang-dsh-assistant-prompt` 追加到 `dsh.profile.bundles` 中现有三个 bundle 之后。触发时机是保存 AI 助手设置或发送消息。

内嵌运行时没有 pnpm，且 profile 禁用了 Plugin Manager，因此流光自己的 profile 不使用 `dsh plugin`，也不需要手工编辑 manifest。安装结果可在以下位置检查：

```sh
profile="$HOME/.local/share/liuguang/ai/dsh-home/profiles/liuguang"
ls "$profile/node_modules/liuguang-dsh-assistant-prompt"
cat "$profile/package.json"
```

完整步骤、验证和回退见 [docs/ai-assistant.md](../../docs/ai-assistant.md) 与 [docs/dsh-liuguang-assistant-prompt.zh.md](../../docs/dsh-liuguang-assistant-prompt.zh.md)。

### 独立开发者 profile（可选）

在仓库根目录下，使用插件的绝对路径：

```sh
dsh plugin --profile <profile> add /absolute/path/to/plugins/liuguang-assistant-prompt
```

`dsh plugin` 会在需要时初始化基于 `dsh-base` 的 profile，把此目录链接进去，并把 bundle 追加到 `dsh.profile.bundles`。这条命令适用于开发者或本地 DSH profile，不是流光内嵌 profile 的安装路径。

在 DSH 界面中，打开 **插件**（Plugins），通过 **添加插件**（Add plugin）输入这个本地目录的绝对路径。该 bundle 只有 Host 部分，会显示为一条插件记录，本身没有界面页。

需要单文件安装时，可以在本目录内执行 `npm pack`，再用同一条命令安装生成的 tarball：

```sh
dsh plugin --profile <profile> add /absolute/path/to/liuguang-dsh-assistant-prompt-1.0.0.tgz
```

安装后启动 profile 或打开新会话。不启动 profile 也可以确认加载层：

```sh
dsh --profile <profile> --dump-config | grep -A4 'id: liuguang-assistant-prompt'
```

预期记录：

```yaml
- id: liuguang-assistant-prompt
  name: liuguang-dsh-assistant-prompt
  config:
    enabled: true
```

## 开启与关闭

`enabled` 默认为 `true`。流光的 `AI 助手 → 设置 → 提示词插件` 开关默认开启；切换会写入 `settings.json` 的 `prompt_plugin_enabled`，并重写 profile `cordis.patch.yml` 中的：

```yaml
- id: liuguang-assistant-prompt
  config:
    enabled: false
```

也可以直接手工编辑 `$DSH_HOME/profiles/<profile>/cordis.patch.yml`，保留该文件中已有的其他条目。重启 profile，或等待其配置重载生效。`enabled: false` 时插件不会注册提示词节，因此新会话收不到这些指令。已经打开的会话是否移除该文本取决于 DSH 的生命周期规则：若进程运行中卸载插件，DSH 会追加该节的停用通知（retirement notice）；重启 profile 后，旧会话历史中已提交的提示词仍会保留，但不会注册新的提示词节。

把值改回 `true` 或删除这段覆盖即可重新开启。也可以在 **插件** 页面直接关闭整条插件记录，但对这个提示词来说，配置里的 `enabled` 是更窄、更推荐的开关。

流光设置面板有“流光限额 API（官方）”（默认）和“自定义 BYOK”两种模型来源。使用官方来源时，宿主强制提示词插件开启并灰掉该开关；只有自定义 BYOK 可以关闭。官方来源已接入设备注册、模型/额度显示和 GitHub Device Flow。

## 回退与唯一角色提示

流光宿主会保证每个会话只有一份角色提示：

- 插件启用（开关开且插件文件/配置可用）：宿主把运行时 overlay 的 `system-prompt.personaPrefix` 设为空，由本插件提供 `liuguang:assistant-instructions`；
- 插件关闭、缺失或 profile 中 `enabled: false`：宿主把 `personaPrefix` 设为内置提示词，插件不注册提示词节；
- 安装源不可用且插件文件缺失时，宿主会把未安装的 bundle 从 profile manifest 中移除，避免 DSH 因缺包而加载失败；
- `liuguang-dsh-tools` bundle 本身不提供角色提示词，所以启用时不会出现两份。

这些行为由流光的 `ensure_profile` 与每次请求的 `run/model-patch.json` 实现，不在本 bundle 内。

## 卸载

对于独立 profile：

```sh
dsh plugin --profile <profile> remove liuguang-dsh-assistant-prompt
```

这会删除依赖和 bundle 层。如果曾向 profile 配置添加 `liuguang-assistant-prompt` 覆盖，也请一并删除。使用 DSH 界面时，可在 **插件** 页面移除该 bundle。

流光内嵌 profile 的开关在 `AI 助手 → 设置` 中；直接删除 `node_modules/liuguang-dsh-assistant-prompt` 后，下一次 `ensure_profile`（保存设置或发送消息）会重新安装，无法安装时按上面的回退规则使用内置提示词。

## 验证

打开一个新会话并问：“你是谁的刷机助手？”注入生效时，助手会以流光刷机助手的身份用简体中文回答。需要确定性检查时，读取会话中第一条 `system/message` 事件：提示词节名为 `liuguang:assistant-instructions`，正文以 `你是流光（Liuguang）的刷机助手。` 开头。

应用 `enabled: false` 覆盖后，再打开一个新会话。同一位置不再包含 `liuguang:assistant-instructions` 或这段流光指令；启用时也不应再出现宿主的 `deployment:persona-prefix`。

流光仓库中的真实 DSH 检查脚本：

```sh
./scripts/ai-prompt-smoke.sh
```

它验证启用、关闭、缺失三种状态，并断言模型可见工具集合不变、角色提示词只出现一次。

## 实现

- `index.js`：Host 插件入口。注入 `systemPrompt`，把 `enabled` 默认为 `true`，并注册一个全局提示词节，顺序值为 `200`。
- `prompt.js`：指令正文，以及替换通知和停用通知。
- `cordis.patch.yml`：插入 `liuguang-assistant-prompt` 插件行。
- `locale/en.json`、`locale/zh.json`、`icon.png`：插件管理器的清单元数据与图标，不构成运行时界面。

插件没有 npm 依赖，运行时也不导入 DSH 包。它在激活时校验可选的 `enabled` 值，因此 bundle 可以离线安装和加载。也正因如此，这个设置通过上面的 profile 补丁编辑，而不是由自动生成的设置表单编辑。

## 宿主集成

本包自己不会创建或改写 profile。流光当前已实现的宿主接入是：

1. `ensure_profile` 把本目录随包分发并复制到 `<data>/ai/dsh-home/profiles/liuguang/node_modules/liuguang-dsh-assistant-prompt`；
2. 把 `liuguang-dsh-assistant-prompt` 追加到 profile `dsh.profile.bundles` 中现有三个 bundle 之后；
3. 设置面板开关写 profile `cordis.patch.yml` 的 `enabled`；
4. 通过运行时 overlay 控制 `personaPrefix`，使插件启用时只有本插件提供角色提示，关闭/缺失时回退内置提示；
5. 外部附件拖入 AI 页面时异步复制到 AI 工作区，`attached_files` 给出工作区内的路径；
6. `liuguang_reboot` 按设备当前 ADB/Fastboot 模式选择对应命令，所有目标在两种模式下都可调用；宿主在重启后等待同一序列号进入目标模式，刷入/擦除/备份在预检前等待 Fastboot，等待显示在任务胶囊且可取消。

流光当前的宿主工具是只读 `liuguang_device_state`、`liuguang_parse_package`、`liuguang_recent_logs` 和动作 `liuguang_backup`、`liuguang_flash`、`liuguang_erase`、`liuguang_reboot`。动作工具必须经过流光的强制确认弹窗：所有动作都单击“确认”，高风险刷入/擦除保留风险等级与警告，没有风险勾选框，也没有输入框；本插件无法执行这个拦截，提示词要求助手等待它。提示词同时要求助手直接使用已导入工作区的附件路径，并让 `liuguang_reboot` 按当前模式执行，而不是因为目标与当前模式不同就拒绝；每次重启后先用 `liuguang_device_state` 确认当前模式再继续，但工具自身也会等待目标模式，不能只依赖模型。

## 边界

- 提示词要求助手在每次写操作前等待流光的强制确认弹窗。本 bundle 无法执行这个拦截；流光注册的动作工具本身必须强制确认（已实现：所有写操作（含高风险）均单击“确认”，风险等级与警告保留）。
- 提示词把设备日志、刷机包和网页内容当作资料。本插件不新增联网能力，也不注册网页或设备工具。
- “当前设备”上下文快照应由流光宿主提供并带采集时间。该快照只代表采集时刻；涉及当前模式、状态、槽位、是否仍连接或缺失字段时，提示词要求助手先调用 `liuguang_device_state` 实时重读。快照缺失或为空时也同样先调用工具。
