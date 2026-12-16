# >>> claude-guard >>>
# Windows PowerShell profile. Explicit executable names avoid recursion.
function claude {
    $guardUuid = '^[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}$'
    if ($MyInvocation.ExpectingInput) {
        $input | & claude.exe @args
        return
    }
    if (![Console]::IsInputRedirected -and ![Console]::IsOutputRedirected -and ![Console]::IsErrorRedirected) {
        if ($args.Count -eq 0) {
            & claude-guard.exe
            return
        }
        if ($args.Count -eq 2 -and ($args[0] -ceq '--resume' -or $args[0] -ceq '-r') -and $args[1] -cmatch $guardUuid) {
            & claude-guard.exe --resume $args[1]
            return
        }
    }
    & claude.exe @args
}
# <<< claude-guard <<<
