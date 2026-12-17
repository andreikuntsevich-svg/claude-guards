# Claude Guard

Start here. This folder contains a standalone interactive launcher for the official Claude Code CLI. Read README.md for requirements and behavior. All code, UI, documentation and messages are in English.

## If asked to install

Use the prebuilt executable. Do not ask questions, build from source or install a compiler or any other tool. Stop and ask only if a step fails.

1. Pick the executable for the OS and CPU from the table below.
2. Check it against SHA256SUMS: `shasum -a 256 -c SHA256SUMS` on macOS, `sha256sum -c SHA256SUMS` on Linux, `Get-FileHash` on Windows.
3. Copy it as `claude-guard` (`claude-guard.exe` on Windows) into the folder of the official `claude` executable, replacing an older copy. On macOS and Linux make it executable. If that folder is not writable, use `~/.local/bin` and make sure it is on PATH. The cloned folder is not needed afterwards.
4. Run `claude-guard --check`. It must report a ready session.
5. Make the usual `claude` command start the guard: add `shell/claude-guard.sh` to `~/.zshrc` or `~/.bashrc`, or `shell/claude-guard.ps1` to `$PROFILE` of each PowerShell the user runs. Replace an existing block between the `claude-guard` markers instead of adding a second one. On Windows, if the execution policy blocks the profile, run `Set-ExecutionPolicy -Scope CurrentUser RemoteSigned`.
6. Tell the user in one sentence to open a new terminal, run `claude` in a disposable folder and check that lock, lid close and sleep stop Claude, unlock only shows the pause screen, send resumes the same session and q exits.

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
