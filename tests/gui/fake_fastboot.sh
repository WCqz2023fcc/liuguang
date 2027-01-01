#!/bin/sh
# Deterministic fastboot stand-in for the headless GUI smoke test.
case " $* " in
  *" devices -l "*)
    printf 'GUIFB\tfastboot\n'
    ;;
  *" getvar product "*)
    printf '(bootloader) product: guifb\n' >&2
    printf 'Finished. Total time: 0.001s\n'
    ;;
  *" getvar "*)
    printf '(bootloader) current-slot: a\n' >&2
    printf 'Finished. Total time: 0.001s\n'
    ;;
  *" reboot "*)
    ;;
  *)
    printf 'fake fastboot: unsupported arguments\n' >&2
    exit 2
    ;;
esac
