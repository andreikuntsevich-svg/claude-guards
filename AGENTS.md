# Claude Guard

Start here. This folder contains a standalone interactive launcher for the official Claude Code CLI. Read README.md for requirements and behavior. All code, UI, documentation and messages are in English.

## If asked to install or run the launcher

First ask the user which variant to install. Use the AskUserQuestion tool; without it, ask in chat and wait for the answer.

- **Lock only**: Claude stops on lock, sleep or lid close.
- **Lock and corporate network**: Claude also stops when the computer leaves the corporate network (README.md, "Corporate network only").

Then install it without changing Claude's own settings. Report each step as PASS, FAIL or SKIPPED with the command and its key output.

1. Find the OS, CPU and matching executable in the table below. The official CLI is installed separately. On Windows skip step 4.
2. Check the files with `shasum -a 256 -c SHA256SUMS` (Linux: `sha256sum`, Windows: `Get-FileHash`).
3. Run `--check` on the chosen executable; on macOS and Linux build it first with `./build.sh`.
4. Run `uv run --offline --no-project --python 3.12 python tests/check.py` and, on macOS with tmux, `./tests/screen.sh`.
5. Expose it as `claude-guard` on PATH and keep this folder in place. If the user wants the usual `claude` command, add the shell block once (README.md, "Use the usual claude command"), then ask the user to run `./tests/shell.sh` in a terminal and paste the output.
6. Corporate network variant: with the user on the corporate network, run `claude-guard --network`, write every `not listed` router address with the network name as a note into the list file it prints, and run `claude-guard --check` until it reports `Network: corporate.` Lock only variant: the list file must not exist.
7. Tell the user to run `claude` in a disposable folder and check that lock, lid close and sleep stop Claude, unlock only shows the pause screen, send resumes the same session ID and q exits; for the corporate variant also switch to a phone hotspot and back.
8. End with a table of results, separating what ran here from what was only cross-compiled.

| Target | Executable relative to this folder |
|---|---|
| macOS, Apple silicon | dist/macos-arm64/claude-guard |
| Windows x64 | dist/windows-x64/claude-guard.exe |
| Windows ARM64 | dist/windows-arm64/claude-guard.exe |
| Linux x64 | dist/linux-x64/claude-guard |
| Linux ARM64 | dist/linux-arm64/claude-guard |

## If asked to change or review the code

- Shared terminal output and send confirmation text live in `guard_ui.h`. Windows and Linux share the session parser in `session.h`. The optional router list and the per-OS link reader live in `network.h`.
- The macOS launcher is `guard.m`. Windows uses `windows.c`. Linux uses `linux.c` and `linux_power.h`.
- Preserve explicit consent after wake. A lock, sleep, lid-close or network-leave event stops the managed process group or Windows job. Wake, unlock or a return to the corporate network must never launch Claude or send a prompt. Discard input queued while stopped. Resume only the saved UUID after a new confirmation. Keep normal Claude updates and background settings intact.
- Running `./build.sh` creates a local build at the root on macOS or Linux. Run it before the offline tests in README.md. For Windows use the Zig command in README.md. The optional cross-build script writes to dist.
- Test with the mock CLI before any live session. Stopping an active agent can interrupt a write. Other sessions, cloud work and independently detached processes can continue.

## Verification status

macOS passed preflight and simulated lock, sleep, lid, network and terminal tests; its router check also ran against the real routing table. The Linux supervisor was tested with simulated logind events and network changes. The Windows and Linux binaries were cross-compiled. Native device testing is still needed on both platforms. Report actual tests separately from cross-compilation.
