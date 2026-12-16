#!/bin/sh
set -eu
cd "$(dirname "$0")"
umask 077
out=$(mktemp ./guard-build.XXXXXXXX)
trap 'rm -f "$out"' EXIT
case "$(uname -s)" in
  Darwin)
    /usr/bin/clang -fobjc-arc -Wall -Wextra -Werror -O2 -mmacosx-version-min=14.0 \
      -framework AppKit -framework IOKit -framework CoreGraphics guard.m -o "$out"
    ;;
  Linux)
    cc -std=c17 -Wall -Wextra -Werror -O2 linux.c -ldl -o "$out"
    ;;
  *)
    echo 'For Windows, see the build command in README.md.' >&2
    exit 1
    ;;
esac
chmod 700 "$out"
mv -f "$out" ./claude-guard
