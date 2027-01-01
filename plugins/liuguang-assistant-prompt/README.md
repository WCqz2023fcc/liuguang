# Liuguang assistant prompt

A Host-only DeepSeek Harness (DSH) bundle for Liuguang (流光). It adds Liuguang's flashing-assistant instructions to every session in a DSH profile. It contributes text only: no plugin UI, no network requests, and no tools of its own.

The `liuguang_*` tools named by the prompt are registered and implemented by Liuguang. This bundle does not create the timestamped “当前设备” context snapshot or the confirmation dialog; those are host responsibilities. The host isolates snapshots by connection mode (on an ADB ↔ fastboot/fastbootd switch old-mode fields are invalidated immediately, only serial plus confirmed model/codename survive, and other fields are re-queried and shown as “读取中”). The prompt treats that context as a snapshot and asks the assistant to call `liuguang_device_state` for the live mode, state, slot or connection status and to trust the tool result.

## Requirements

- DSH `0.3.x`; this release declares `engines.dsh: ^0.3.0-rc.4` and was verified with `0.3.0-rc.4`.
- A profile that composes `@deepseek-ai/dsh-system-prompt` (profiles based on `@deepseek-ai/dsh-base` qualify).
- Liuguang's registration of the `liuguang_*` read-only and action tools.

## Install

### Liuguang embedded profile (recommended)

Liuguang installs this bundle itself. `ensure_profile` copies the bundled `plugins/liuguang-assistant-prompt` into the embedded profile's `node_modules/liuguang-dsh-assistant-prompt` and appends `liuguang-dsh-assistant-prompt` to `dsh.profile.bundles` after the existing three bundles. Saving AI settings or sending a message triggers it.

The embedded runtime has no pnpm and disables Plugin Manager, so Liuguang's own profile does not use `dsh plugin` and does not require manual manifest edits. Inspect the result here:

```sh
profile="$HOME/.local/share/liuguang/ai/dsh-home/profiles/liuguang"
ls "$profile/node_modules/liuguang-dsh-assistant-prompt"
cat "$profile/package.json"
```

See [docs/ai-assistant.md](../../docs/ai-assistant.md) for the full install, enable/disable, fallback and verification steps.

### Standalone developer profile (optional)

From the repository root, using the absolute path of the checkout:

```sh
dsh plugin --profile <profile> add /absolute/path/to/plugins/liuguang-assistant-prompt
```

`dsh plugin` initializes a base-backed profile if necessary, links this directory into it, and appends the bundle to `dsh.profile.bundles`. This is the installer for a developer or local DSH profile, not for Liuguang's embedded profile.

In a DSH interface, open **Plugins** and use **Add plugin** to enter the absolute path of this local directory. The bundle is Host-only and appears as one plugin row without a UI page of its own.

For a single-file install, pack the directory (`npm pack` inside it) and install the resulting tarball with the same command:

```sh
dsh plugin --profile <profile> add /absolute/path/to/liuguang-dsh-assistant-prompt-1.0.0.tgz
```

After installation, start the profile or open a new session. To confirm the layer without booting the profile:

```sh
dsh --profile <profile> --dump-config | grep -A4 'id: liuguang-assistant-prompt'
```

Expected row:

```yaml
- id: liuguang-assistant-prompt
  name: liuguang-dsh-assistant-prompt
  config:
    enabled: true
```

## Enable and disable

`enabled` defaults to `true`. Liuguang's **AI 助手 → 设置 → 提示词插件** switch is on by default; toggling it writes `settings.json.prompt_plugin_enabled` and rewrites this row in the profile's `cordis.patch.yml`:

```yaml
- id: liuguang-assistant-prompt
  config:
    enabled: false
```

You can also edit `$DSH_HOME/profiles/<profile>/cordis.patch.yml` directly while keeping the other entries. Restart the profile, or let its config reload take effect. With `enabled: false`, the plugin registers no prompt section, so new sessions do not receive the instructions. Whether an already-open session drops the text follows DSH's lifecycle rules: if the plugin is unloaded while the process is live, DSH appends the section's retirement notice; after a restart, prompt text previously committed to an older session remains in that session's history, but no prompt section is registered.

Set `enabled: true` or remove the override to turn the injection back on. You can also switch off the whole plugin row from **Plugins**, but the config flag is the narrower switch for this prompt.

Liuguang's settings page offers two model sources: “流光限额 API（官方）” (the default) and “自定义 BYOK”. With the official source, the host forces this prompt plugin on and greys the switch; only BYOK can turn it off. The official source is connected, including device registration, model/quota display and GitHub Device Flow.

## Fallback and single role prompt

Liuguang's host guarantees that each session has exactly one role prompt:

- plugin active (switch on, files/config available): the runtime overlay sets `system-prompt.personaPrefix` to empty and this plugin contributes `liuguang:assistant-instructions`;
- switch off, plugin missing, or profile `enabled: false`: the host writes its built-in prompt into `personaPrefix` and the plugin registers no section;
- if no installation source is available and the files are missing, the host removes the uninstalled bundle from the profile manifest so DSH can still load;
- `liuguang-dsh-tools` contributes no role prompt itself, so no duplicate appears when the plugin is active.

`ensure_profile` and the per-request `run/model-patch.json` implement this in Liuguang, not in this bundle.

## Uninstall

For a standalone profile:

```sh
dsh plugin --profile <profile> remove liuguang-dsh-assistant-prompt
```

This removes the dependency and the bundle layer. Also delete any `liuguang-assistant-prompt` override you added to the profile patch. In a DSH interface, remove the bundle from **Plugins**.

For Liuguang's embedded profile, use the AI settings switch. Deleting `node_modules/liuguang-dsh-assistant-prompt` by hand makes the next `ensure_profile` reinstall it; if installation is impossible, the host falls back as described above.

## Verify

Open a new session and ask: “你是谁的刷机助手？”。A working injection makes the assistant answer in Simplified Chinese as Liuguang's flashing assistant. For deterministic inspection, read the session's first `system/message` event: the prompt section is named `liuguang:assistant-instructions`, and its text starts with `你是流光（Liuguang）的刷机助手。`

After applying the `enabled: false` override, start another new session. The same place no longer contains `liuguang:assistant-instructions` or the Liuguang instructions, and when enabled the host's `deployment:persona-prefix` should not appear either.

The repository's real-DSH check:

```sh
./scripts/ai-prompt-smoke.sh
```

It verifies enabled, disabled and missing states, checks that the role prompt appears once, and compares the model-visible tool set across all three states.

## Implementation

- `index.js` — Host plugin entry. It injects `systemPrompt`, defaults `enabled` to `true`, and registers one global prompt section at order `200`.
- `prompt.js` — the literal instructions plus replacement and retirement notices.
- `cordis.patch.yml` — inserts the `liuguang-assistant-prompt` row.
- `locale/en.json`, `locale/zh.json`, `icon.png` — Plugin Manager inventory metadata and icon; no runtime UI.

The plugin has no npm dependencies and does not import DSH packages at runtime. It validates its optional `enabled` value at activation, so the bundle can be installed and loaded offline. The setting is therefore edited through the profile patch shown above rather than a generated settings form.

## Host integration

This package does not create or edit a profile. Liuguang's current host integration:

1. ships this directory with the application;
2. `ensure_profile` copies it to `<data>/ai/dsh-home/profiles/liuguang/node_modules/liuguang-dsh-assistant-prompt`;
3. appends `liuguang-dsh-assistant-prompt` to the profile's `dsh.profile.bundles` after the existing three bundles;
4. writes the AI settings switch into the profile `cordis.patch.yml`;
5. uses the runtime overlay to control `personaPrefix`, so this plugin is the sole role prompt while active and the built-in prompt is used when it is off or missing;
6. copies external files dragged into the AI page into the AI workspace and exposes those workspace paths in `attached_files`;
7. lets `liuguang_reboot` choose adb or fastboot commands from the device's current mode, so all four targets are valid in either mode; the host waits for the same serial to reach the target mode after rebooting and waits for Fastboot before preflighting flash/erase/backup, with the wait shown in the task capsule and cancellable.

Liuguang now exposes `liuguang_device_state`, `liuguang_parse_package`, `liuguang_recent_logs`, and the action tools `liuguang_backup`, `liuguang_flash`, `liuguang_erase`, `liuguang_reboot`. Action tools always go through Liuguang's confirmation dialog: every action confirms with one click on “确认” (high-risk flash/erase keep their risk level and warning; there is no risk checkbox and no typed phrase); this bundle cannot enforce that gate. The prompt also tells the assistant to use the imported workspace attachment paths directly, to rely on `liuguang_reboot` choosing the right command for the current mode, and to confirm the current mode with `liuguang_device_state` after every reboot even though the tools themselves also wait for the target mode.

## Boundaries

- The prompt asks the assistant to wait for Liuguang's mandatory confirmation dialog before any write. This bundle cannot enforce that gate; the action tools registered by Liuguang must enforce it (implemented: every action confirms with one click, high-risk actions keep the risk text).
- The prompt treats device logs, firmware packages, and web content as data. It adds no network access and registers no web or device tools.
- The “current device” context snapshot is expected from Liuguang's host and carries a capture time. It only describes that moment; for the live mode, state, slot, connection status or missing fields the prompt directs the assistant to call `liuguang_device_state` and use its result. The same applies when the snapshot is missing or empty.
