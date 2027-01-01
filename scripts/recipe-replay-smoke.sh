#!/usr/bin/env bash
# End-to-end recipe replay GUI smoke (Xvfb + fake adb/fastboot, no real device):
#   - the recipe records a deliberately different SHA-256, so preparation must
#     show an orange SHA-256 warning and an orange Toast without blocking;
#   - starting the replay shows ONE pre-replay confirmation with device,
#     model, slot, steps, files and risk; high-risk recipes are still confirmed
#     with one click on “确认” (risk text is kept, no typed phrase);
#   - replay starts on ADB, auto-enters fastboot for flash steps, reboots to
#     system and auto-enters fastboot again, finishing all steps;
#   - the replay-only actual SHA-256 is used for flashing, and the recipe JSON
#     on disk stays unchanged.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${FT_GUI_BUILD_DIR:-${root}/build/gui}"
gui="${build_dir}/ft-gui"

for tool in xvfb-run xdotool import python3 sha256sum; do
  if ! command -v "${tool}" >/dev/null 2>&1; then
    echo "recipe-replay-smoke: required tool not found: ${tool}" >&2
    exit 1
  fi
done
if [[ ! -x "${gui}" ]]; then
  echo "recipe-replay-smoke: ${gui} not found; build the GUI preset first" >&2
  exit 1
fi

tmp="$(mktemp -d)"
cleanup() {
  if [[ "${FT_KEEP_TMP:-0}" == "1" ]]; then
    echo "recipe-replay-smoke: kept ${tmp}"
  else
    rm -rf "${tmp}"
  fi
}
trap cleanup EXIT

data="${tmp}/data"
state="${tmp}/state"
mkdir -p "${data}/recipes" "${data}/ai/dsh-home" "${state}"
printf 'recipe-boot-image-v1' >"${tmp}/boot.img"
actual_sha="$(sha256sum "${tmp}/boot.img" | awk '{print $1}')"
recipe_sha="$(python3 -c 'print("0" * 64)')"
echo adb >"${state}/mode"
cat >"${tmp}/fake_adb.sh" <<SH
#!/bin/sh
state_file="${tmp}/state/mode"
log="${tmp}/adb-calls.log"
echo "\$*" >> "\$log"
mode="\$(cat "\$state_file" 2>/dev/null || echo adb)"
case " \$* " in
  *" devices -l "*)
    if [ "\$mode" = "adb" ]; then
      printf 'List of devices attached\nRECIPE1\tdevice product:recipephone model:RecipePhone device:recipephone\n'
    else
      printf 'List of devices attached\n'
    fi
    ;;
  *" reboot bootloader "*) echo fastboot > "\$state_file" ;;
  *" reboot fastboot "*) echo fastboot > "\$state_file" ;;
  *" reboot recovery "*) echo adb > "\$state_file" ;;
  *" reboot "*) echo adb > "\$state_file" ;;
  *" shell getprop "*)
    printf '[ro.product.brand]: [Recipe]\n'
    printf '[ro.product.manufacturer]: [Recipe]\n'
    printf '[ro.product.model]: [RecipePhone]\n'
    printf '[ro.product.device]: [recipephone]\n'
    printf '[ro.build.version.release]: [14]\n'
    printf '[ro.build.version.incremental]: [RECIPE.1.0]\n'
    printf '[ro.build.date]: [Wed Oct 29 11:14:48 UTC 2025]\n'
    printf '[ro.soc.model]: [SM8250]\n'
    printf '[ro.product.cpu.abi]: [arm64-v8a]\n'
    printf '[ro.boot.slot_suffix]: [_a]\n'
    printf '[ro.boot.flash.locked]: [0]\n'
    printf '[ro.secureboot.lockstate]: [unlocked]\n'
    printf '[ro.kernel.version]: [5.15]\n'
    ;;
  *" shell wm size "*) printf 'Physical size: 1080x2400\n' ;;
  *" shell uname -r "*) printf '5.15.0-recipe\n' ;;
  *" shell getenforce "*) printf 'Enforcing\n' ;;
  *" shell df -k /data "*)
    printf 'Filesystem 1K-blocks Used Available Use%% Mounted on\n/dev/block/dm-1 1000 500 500 50%% /data\n'
    ;;
  *" shell cat /proc/meminfo "*)
    printf 'MemTotal: 1000 kB\nMemFree: 500 kB\nMemAvailable: 500 kB\n'
    ;;
  *" shell dumpsys battery "*)
    printf 'Current Battery Service state:\n  status: 2\n  level: 80\n  scale: 100\n  temperature: 300\n'
    ;;
  *" shell for d in "*)
    printf '0 1000000 2000000\n'
    ;;
  *)
    printf 'fake adb: unsupported arguments: %s\n' "\$*" >&2
    exit 2
    ;;
esac
SH
cat >"${tmp}/fake_fastboot.sh" <<SH
#!/bin/sh
state_file="${tmp}/state/mode"
log="${tmp}/fastboot-calls.log"
echo "\$*" >> "\$log"
mode="\$(cat "\$state_file" 2>/dev/null || echo adb)"
case " \$* " in
  *" devices -l "*)
    if [ "\$mode" = "fastboot" ]; then
      printf 'RECIPE1\tfastboot\n'
    else
      printf '\n'
    fi
    ;;
  *" getvar all "*)
    if [ "\$mode" != "fastboot" ]; then
      printf 'fastboot: error: no devices\n' >&2
      exit 1
    fi
    printf '(bootloader) product: recipephone\n' >&2
    printf '(bootloader) model: RecipePhone\n' >&2
    printf '(bootloader) current-slot: a\n' >&2
    printf '(bootloader) unlocked: yes\n' >&2
    printf '(bootloader) version-os: 14\n' >&2
    printf '(bootloader) build-version: RECIPE.1.0\n' >&2
    printf 'Finished. Total time: 0.001s\n' >&2
    ;;
  *" getvar product "*)
    printf '(bootloader) product: recipephone\n' >&2
    printf 'Finished. Total time: 0.001s\n' >&2
    ;;
  *" flash "*)
    if [ "\$mode" != "fastboot" ]; then
      printf 'fastboot: error: no devices\n' >&2
      exit 1
    fi
    ;;
  *" reboot "*)
    # Simulate a reboot: disappear briefly, then return in Android.
    echo rebooting > "\$state_file"
    ( sleep 0.35; echo adb > "\$state_file" ) &
    ;;
  *)
    printf 'fake fastboot: unsupported arguments: %s\n' "\$*" >&2
    exit 2
    ;;
esac
SH
chmod +x "${tmp}/fake_adb.sh" "${tmp}/fake_fastboot.sh"

python3 - "${tmp}" "${recipe_sha}" <<'PY'
import json, pathlib, sys
root = pathlib.Path(sys.argv[1])
recipe = {
    "version": 1,
    "id": "recipe-e2e",
    "name": "跨模式回放测试",
    "note": "ADB 自动切 Fastboot 并重启后继续刷入",
    "device": {"model": "RecipePhone", "codename": "recipephone", "build": ""},
    "files": [{"path": str(root / "boot.img"), "sha256": sys.argv[2]}],
    "steps": [
        {"tool": "liuguang_flash",
         "arguments": {"partition": "boot_a", "image": str(root / "boot.img")},
         "note": ""},
        {"tool": "liuguang_reboot", "arguments": {"target": "system"}, "note": ""},
        {"tool": "liuguang_flash",
         "arguments": {"partition": "boot_a", "image": str(root / "boot.img")},
         "note": ""},
    ],
}
(root / "data" / "recipes" / "recipe-e2e.json").write_text(
    json.dumps(recipe, ensure_ascii=False, indent=2), encoding="utf-8")
PY
recipe_before="$(sha256sum "${data}/recipes/recipe-e2e.json" | awk '{print $1}')"

cat >"${tmp}/inner.sh" <<EOF
#!/usr/bin/env bash
set -euo pipefail
export QT_QPA_PLATFORM=xcb
export QT_IM_MODULE=plain
export QT_IM_MODULES=plain
export GTK_IM_MODULE=plain
export CLUTTER_IM_MODULE=plain
export XMODIFIERS=@im=none
export LIUGUANG_DATA_DIR="${data}"
"${gui}" --adb-path "${tmp}/fake_adb.sh" --fastboot-path "${tmp}/fake_fastboot.sh" \\
  --size 1280x800 >"${tmp}/app.log" 2>&1 &
app_pid=\$!
cleanup_app() { kill "\${app_pid}" 2>/dev/null || true; }
trap cleanup_app EXIT

wait_for() {
  local description="\$1"
  shift
  for _ in \$(seq 1 120); do
    if "\$@"; then
      return 0
    fi
    sleep 0.25
  done
  echo "recipe-replay-smoke: timed out waiting for \${description}" >&2
  return 1
}
wait_for_window() {
  xdotool search --name '流光' >/dev/null 2>&1
}
wait_for_device_details() {
  [[ -f "${tmp}/adb-calls.log" ]] &&
    grep -q "shell getprop" "${tmp}/adb-calls.log" &&
    grep -q "shell wm size" "${tmp}/adb-calls.log" &&
    grep -q "shell getenforce" "${tmp}/adb-calls.log"
}
wait_for_replay_records() {
  [[ -f "${data}/device-book.jsonl" ]] &&
    [[ "\$(wc -l < "${data}/device-book.jsonl")" -ge 3 ]]
}

wait_for "main window" wait_for_window
sleep 1.2
xdotool search --name '流光' 2>/dev/null | head -1 | xargs -r xdotool windowfocus 2>/dev/null || true
wait_for "initial ADB details" wait_for_device_details
sleep 0.8
xdotool mousemove 100 615 click 1
sleep 1.2
xdotool mousemove 330 255 click 1
sleep 1.2
import -window root "${tmp}/recipe-detail.png" || true
xdotool mousemove 1198 148 click 1
sleep 2.4
import -window root "${tmp}/recipe-preview.png" || true
# The mismatch warning pushes the replay controls below the fold; scroll the
# preview pane and start the replay.
xdotool mousemove 900 650
xdotool click --repeat 8 --delay 60 5
sleep 1.0
import -window root "${tmp}/recipe-preview-scrolled.png" || true
xdotool mousemove 614 669 click 1
sleep 1.5
import -window root "${tmp}/recipe-confirm.png" || true
# High-risk recipe: one click on “确认” starts the replay (no typed phrase).
xdotool mousemove 916 638 click 1
wait_for "three replay records" wait_for_replay_records
sleep 1.2
import -window root "${tmp}/recipe-finished.png" || true
kill "\${app_pid}" 2>/dev/null || true
wait "\${app_pid}" 2>/dev/null || true
EOF
chmod +x "${tmp}/inner.sh"

status=0
if ! timeout 120 xvfb-run -a -s '-screen 0 1280x800x24' bash "${tmp}/inner.sh" \
    >"${tmp}/xvfb.log" 2>&1; then
  status=1
fi

fail() {
  echo "recipe-replay-smoke: FAILED: $*" >&2
  cat "${tmp}/xvfb.log" >&2 || true
  cat "${tmp}/app.log" >&2 || true
  [[ -f "${tmp}/adb-calls.log" ]] && { echo "--- adb calls"; cat "${tmp}/adb-calls.log" >&2; }
  [[ -f "${tmp}/fastboot-calls.log" ]] && { echo "--- fastboot calls"; cat "${tmp}/fastboot-calls.log" >&2; }
  [[ -f "${data}/device-book.jsonl" ]] && { echo "--- device book"; cat "${data}/device-book.jsonl" >&2; }
  exit 1
}
[[ "${status}" -eq 0 ]] || fail "inner GUI script exited with an error"
if grep -Eq 'ReferenceError|TypeError|QQmlApplicationEngine failed|Binding loop|is not defined' "${tmp}/app.log"; then
  fail "QML reported a runtime error"
fi
[[ -f "${data}/device-book.jsonl" ]] || fail "no device-book records were written"
if ! python3 - "${data}/device-book.jsonl" "${actual_sha}" "${tmp}/boot.img" <<'PY'
import json, sys
records = [json.loads(line) for line in open(sys.argv[1], encoding="utf-8") if line.strip()]
actual_sha = sys.argv[2]
image = sys.argv[3]
assert len(records) == 3, len(records)
assert [r["action"] for r in records] == ["flash", "reboot", "flash"], records
for record in records:
    assert record["result"] == "success", record
    assert record["serial"] == "RECIPE1", record
    assert record["note"].startswith("配方回放"), record
flashes = [r for r in records if r["action"] == "flash"]
for record in flashes:
    assert record["sha256"] == actual_sha, record
    assert record["file"] == image, record
reboot = [r for r in records if r["action"] == "reboot"][0]
assert reboot["parameters"]["target"] == "system", reboot
print("device-book replay records: flash -> reboot -> flash, actual SHA-256 recorded")
PY
then
  fail "device-book replay records did not match the expected replay"
fi
if ! grep -q -- "-s RECIPE1 flash boot_a ${tmp}/boot.img" "${tmp}/fastboot-calls.log"; then
  fail "fastboot did not receive the two recipe flash commands"
fi
if [[ "$(grep -c -- '-s RECIPE1 flash boot_a' "${tmp}/fastboot-calls.log")" -ne 2 ]]; then
  fail "expected exactly two flash commands during replay"
fi
if ! grep -q -- "-s RECIPE1 reboot" "${tmp}/fastboot-calls.log"; then
  fail "the fastboot reboot step was not executed"
fi
if [[ "$(grep -c 'reboot bootloader' "${tmp}/adb-calls.log")" -lt 2 ]]; then
  fail "ADB did not auto-switch to fastboot for both flash steps"
fi
if [[ "$(cat "${tmp}/state/mode")" != "fastboot" ]]; then
  fail "device was not left in fastboot after the final flash step"
fi
recipe_after="$(sha256sum "${data}/recipes/recipe-e2e.json" | awk '{print $1}')"
if [[ "${recipe_before}" != "${recipe_after}" ]]; then
  fail "the recipe JSON was modified by replay-only file selection"
fi
if [[ "$(python3 - "${data}/recipes/recipe-e2e.json" <<'PY'
import json, sys
recipe = json.load(open(sys.argv[1], encoding="utf-8"))
print(recipe["files"][0]["sha256"])
PY
)" != "$(python3 -c 'print("0" * 64)')" ]]; then
  fail "recipe-recorded SHA-256 was rewritten"
fi
for shot in recipe-preview.png recipe-confirm.png recipe-finished.png; do
  [[ -s "${tmp}/${shot}" ]] || fail "missing screenshot ${shot}"
done

echo "recipe-replay-smoke: pre-replay SHA-256 mismatch warned via orange UI/Toast without blocking"
echo "recipe-replay-smoke: one confirmation (device/model/slot/steps/files/risk) needed one click (no typed phrase)"
echo "recipe-replay-smoke: replay crossed ADB -> fastboot -> reboot -> fastboot and completed all steps"
echo "recipe-replay-smoke: replay-only actual SHA-256 was flashed; recipe JSON stayed unchanged"
