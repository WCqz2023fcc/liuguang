#!/bin/sh
# Deterministic adb stand-in for the headless GUI smoke test.
case " $* " in
  *" devices -l "*)
    printf 'List of devices attached\n'
    if [ -n "${FT_FAKE_ADB_STATE_DIR:-}" ]; then
      now="$(date +%s%N)"
      wake_at="$(cat "${FT_FAKE_ADB_STATE_DIR}/reboot_until" 2>/dev/null || printf '0')"
      if [ "${now}" -ge "${wake_at}" ] 2>/dev/null; then
        printf 'GUISERIAL\tdevice product:ft model:GuiSmoke device:guismoke\n'
      fi
    else
      printf 'GUISERIAL\tdevice product:ft model:GuiSmoke device:guismoke\n'
    fi
    ;;
  *" shell df -k /data "*)
    printf 'Filesystem       1K-blocks      Used Available Use%% Mounted on\n'
    printf '/dev/block/dm-9   131072000  65536000  65536000  50%% /data\n'
    ;;
  *" shell cat /proc/meminfo "*)
    printf 'MemTotal:       11965432 kB\n'
    printf 'MemFree:          345678 kB\n'
    printf 'MemAvailable:    7654321 kB\n'
    printf 'Buffers:           12345 kB\n'
    printf 'Cached:          2345678 kB\n'
    ;;
  *" shell dumpsys battery "*)
    printf 'Current Battery Service state:\n'
    printf '  status: 2\n'
    printf '  level: 76\n'
    printf '  scale: 100\n'
    printf '  temperature: 339\n'
    ;;
  *" shell for d in "*)
    printf '0 595000 2016000\n'
    printf '1 2016000 2016000\n'
    printf '2 2016000 2016000\n'
    printf '3 2011000 2016000\n'
    printf '4 633000 2016000\n'
    printf '5 633000 2016000\n'
    printf '6 633000 2016000\n'
    printf '7 633000 2016000\n'
    ;;
  *" shell getprop "*)
    printf '[ro.product.brand]: [Redmi]\n'
    printf '[ro.product.manufacturer]: [Xiaomi]\n'
    printf '[ro.product.model]: [GuiSmoke]\n'
    printf '[ro.product.device]: [guismoke]\n'
    printf '[ro.build.version.release]: [13]\n'
    printf '[ro.build.version.incremental]: [OS1.0.10.0.TKHCNXM]\n'
    printf '[ro.build.date]: [Wed Oct 29 11:14:48 UTC 2025]\n'
    printf '[ro.soc.model]: [SM8250]\n'
    printf '[ro.product.cpu.abi]: [arm64-v8a]\n'
    printf '[ro.boot.slot_suffix]: [_b]\n'
    printf '[ro.boot.flash.locked]: [0]\n'
    printf '[ro.secureboot.lockstate]: [unlocked]\n'
    printf '[ro.kernel.version]: [4.19]\n'
    ;;
  *" shell wm size "*)
    printf 'Physical size: 1080x2400\n'
    ;;
  *" shell uname -r "*)
    printf '4.19.157-perf-g92c089fc2d37\n'
    ;;
  *" shell getenforce "*)
    printf 'Enforcing\n'
    ;;
  *" reboot "*)
    if [ -n "${FT_FAKE_ADB_STATE_DIR:-}" ]; then
      delay_ms="${FT_FAKE_ADB_REBOOT_MS:-600}"
      at=$(( $(date +%s%N) + delay_ms * 1000000 ))
      printf '%s' "${at}" > "${FT_FAKE_ADB_STATE_DIR}/reboot_until"
    fi
    ;;
  *)
    printf 'fake adb: unsupported arguments\n' >&2
    exit 2
    ;;
esac
