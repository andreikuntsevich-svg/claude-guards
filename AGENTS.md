# Claude Guard

Start here. This folder contains a standalone interactive launcher for the official Claude Code CLI. Read README.md for requirements and behavior. All code, UI, documentation and messages are in English.

## If asked to install or run the launcher

1. Identify the local operating system, CPU architecture and desktop session. Locate the official Claude CLI on PATH. The archive contains only the guard. The official CLI is installed separately.
2. Select the executable in the table or build from source. SHA256SUMS covers the original source, documentation, tests, and all five binaries. Check it before rebuilding with `shasum -a 256 -c SHA256SUMS` on macOS or `sha256sum -c SHA256SUMS` on Linux. On Windows use `Get-FileHash -Algorithm SHA256` for the chosen file and compare the hash.
3. Run the chosen executable with `--check` from the local desktop. This tests the current monitor state without starting Claude. If the check fails, report the exact error and check the platform requirements in README.md.
4. For a requested installation, expose the launcher as `claude-guard` in the user's PATH. Keep the official `claude` executable and the user's settings intact. Start the guard from the intended project directory in a foreground terminal.

5. To support launching with the usual `claude` command, read the shell section
   in README.md. For an installation with this feature, check for an existing
   alias, function or marker block and avoid duplicate definitions. Use
   `shell/claude-guard.sh` on Zsh/Bash or `shell/claude-guard.ps1` on Windows
   PowerShell. Test from a fresh interactive shell. Only a bare command and
   explicit UUID resumes are guarded. Other arguments and pipelines are passed
   through to the official CLI.

| Target | Executable relative to this folder |
|---|---|
| macOS, Apple silicon | dist/macos-arm64/claude-guard |
| Windows x64 | dist/windows-x64/claude-guard.exe |
| Windows ARM64 | dist/windows-arm64/claude-guard.exe |
| Linux x64 | dist/linux-x64/claude-guard |
| Linux ARM64 | dist/linux-arm64/claude-guard |

## If asked to change or review the code

- Shared terminal output and send confirmation text live in `guard_ui.h`. Windows and Linux share the session parser in `session.h`.
- The macOS launcher is `guard.m`. Windows uses `windows.c`. Linux uses `linux.c` and `linux_power.h`.
- Preserve explicit consent after wake. A lock, sleep or lid-close event stops the managed process group or Windows job. Wake alone must never launch Claude or send a prompt. Discard input queued while locked. Resume only the saved UUID after a new confirmation. Keep normal Claude updates and background settings intact.
- Running `./build.sh` creates a local build at the root on macOS or Linux. Run it before the offline tests in README.md. For Windows use the Zig command in README.md. The optional cross-build script writes to dist.
- Test with the mock CLI before any live session. Stopping an active agent can interrupt a write. Other sessions, cloud work and independently detached processes can continue.

## Verification status

macOS passed preflight and simulated lock, sleep, lid and terminal tests. The Linux supervisor was tested with simulated logind events. The Windows and Linux binaries were cross-compiled. Native device testing is still needed on both platforms. Report actual tests separately from cross-compilation.
