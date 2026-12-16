# >>> claude-guard >>>
# Interactive Bash and Zsh only. Keep the official executable on PATH.
claude() {
    local guard_uuid='^[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}$'
    if [[ -t 0 && -t 1 && -t 2 ]]; then
        if (( $# == 0 )); then
            command claude-guard
            return $?
        fi
        if (( $# == 2 )) && [[ $1 == --resume || $1 == -r ]] && [[ $2 =~ $guard_uuid ]]; then
            command claude-guard --resume "$2"
            return $?
        fi
    fi
    command claude "$@"
}
# <<< claude-guard <<<
