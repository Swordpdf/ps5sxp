#!/usr/bin/env bash
# Fails when a payload's start-up code doesn't know firmware 14.42 (0x14420000): tools/check_firmware.sh <payload.elf>
LC_ALL=C grep -qaP '\x00\x00\x42\x14' "$1" || { echo "[firmware] $1 would exit at once on 14.42: build it with the SDK from tools/make_sdk.sh" >&2; exit 1; }
