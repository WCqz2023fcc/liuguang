#!/bin/sh
# Deterministic adb stand-in for the headless GUI smoke test.
case " $* " in
  *" devices -l "*)
    printf 'List of devices attached\nGUISERIAL\tdevice product:ft model:GuiSmoke\n'
    ;;
  *)
    printf 'fake adb: unsupported arguments\n' >&2
    exit 2
    ;;
esac
