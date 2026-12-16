#!/bin/sh
# Optional from a Mac or Linux host with Zig. No modifications to the host CLI.
set -eu
cd "$(dirname "$0")"
for cpu in x64 arm64; do
    case "$cpu" in
        x64) target=x86_64 ;;
        arm64) target=aarch64 ;;
    esac
    mkdir -p "dist/linux-$cpu" "dist/windows-$cpu"
    zig cc -target "$target-linux-gnu.2.28" -std=c17 -Wall -Wextra -Werror \
      -O2 -s linux.c -ldl -o "dist/linux-$cpu/claude-guard"
    zig cc -target "$target-windows-gnu" -Wall -Wextra -Werror -O2 -s -municode \
      windows.c -lwtsapi32 -luser32 -lpowrprof -lbcrypt -liphlpapi -o "dist/windows-$cpu/claude-guard.exe"
done
