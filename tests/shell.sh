#!/bin/sh
# Use a private mock PATH. No Claude processes or network access.
set -eu
cd "$(dirname "$0")/.."
test -t 0 && test -t 1 && test -t 2 || { echo "Run the routing test in a terminal." >&2; exit 1; }
work=$(mktemp -d)
finish() {
    for name in claude claude-guard output expected; do
        if test -f "$work/$name"; then unlink "$work/$name"; fi
    done
    rmdir "$work"
}
trap finish EXIT
for binary in claude claude-guard; do
    cat > "$work/$binary" <<'STUB'
#!/bin/sh
{
    printf '%s' "${0##*/}"
    for arg in "$@"; do printf ' <%s>' "$arg"; done
    printf '\n'
} >> "$TRACE"
if [ "${1-}" = '--error' ]; then exit 19; fi
STUB
    chmod +x "$work/$binary"
done
cat > "$work/expected" <<'EXPECTED'
claude-guard
claude-guard <--resume> <01234567-89ab-cdef-0123-456789abcdef>
claude-guard <--resume> <01234567-89ab-cdef-0123-456789abcdef>
claude <--version>
claude <update>
claude <--resume> <by name>
claude <-p> <a b> <*>
claude <--error>
claude
EXPECTED
for shell in /bin/bash /bin/zsh; do
    if ! test -x "$shell"; then continue; fi
    : > "$work/output"
    "$shell" -fc '
        source ./shell/claude-guard.sh
        export PATH="$1" TRACE="$1/output"
        claude
        claude --resume 01234567-89ab-cdef-0123-456789abcdef
        claude -r 01234567-89ab-cdef-0123-456789abcdef
        claude --version
        claude update
        claude --resume "by name"
        claude -p "a b" "*"
        claude --error
        test "$?" -eq 19 || exit 1
        printf x | claude
    ' guard-test "$work"
    diff -u "$work/expected" "$work/output"
    echo "OK $shell routing, argument preservation and exit status"
done
