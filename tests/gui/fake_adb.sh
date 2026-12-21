#!/bin/sh
# Deterministic adb stand-in for the headless GUI smoke test.
case " $* " in
  *" devices -l "*)
    printf 'List of devices attached\nGUISERIAL\tdevice product:ft model:GuiSmoke\n'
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
  *)
    printf 'fake adb: unsupported arguments\n' >&2
    exit 2
    ;;
esac
