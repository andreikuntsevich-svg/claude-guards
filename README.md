# Claude Guard

If you are an agent, follow the instructions in AGENTS.md.

Launch a local, interactive Claude Code session. Closing the laptop lid, locking
the session or suspending the machine stops Claude. Unlocking alone never sends
a continuation. The launcher waits for a new action in the terminal.

**Save your work first.** The guard terminates its foreground process group
(on Windows, its Job Object). It can interrupt commands, edits and writes.
Check the working tree after an interruption. Only history already saved by
Claude can be recovered.

## Start

Use the binary for your OS and CPU. Run it from a normal interactive terminal
in your project directory. Keep the official Claude Code installed and on PATH.

| Platform | Requirements | Preflight | Start |
|---|---|---|---|
| macOS | MacBook, macOS 14+, logged-in desktop | `./claude-guard --check` | `./claude-guard` |
| Windows | Windows 10/11, Windows Terminal, native `claude.exe` | `.\claude-guard.exe --check` | `.\claude-guard.exe` |
| Linux | Local desktop with systemd-logind, libsystemd.so.0, glibc 2.28+ | `./claude-guard --check` | `./claude-guard` |

The dist folder includes macOS ARM64 and both x64 and ARM64 builds for Windows and Linux. Select the matching
one and use the full path if the launcher is outside the working directory.
On Linux, use `chmod +x ./claude-guard` if extraction removed execute permissions.
The binaries are locally built and unsigned. Use your organization's normal
software review process.

`--check` registers the OS monitor and checks the current state without starting
Claude. It cannot verify future events or the behavior of your desktop locker.
An unavailable required monitor blocks launch. CLI flags are limited to
`--check`, `--network`, `--help` and `--resume UUID`.

## Use the usual claude command

Once both executables are on PATH, you can install the optional shell function.
Check first for an existing alias or function named `claude`. Keep the actual Claude
executable and the guard under separate names.

| Shell | Copy this block once | Destination |
|---|---|---|
| Zsh | `shell/claude-guard.sh` | `~/.zshrc` or the active ZDOTDIR profile |
| Bash | `shell/claude-guard.sh` | `~/.bashrc` loaded by the interactive shell |
| PowerShell on Windows | `shell/claude-guard.ps1` | PowerShell profile at `$PROFILE` |

Open a new terminal tab. To undo, remove only the block between the two
`claude-guard` marker comments, including the markers, and start a fresh shell.

- An interactive `claude` launches Claude Guard. The forms `claude --resume UUID`
  and `claude -r UUID` also use the guard when the identifier is a full UUID.
- Other arguments, including `--continue`, named resumes, prompts supplied as
  arguments, `--version`, `update` and `-p`, go directly to the official CLI
  without guard protection. Redirected streams and pipelines also use the CLI.
- The function applies to the shell that loaded it. Direct executable launches
  by other applications are unchanged.
- Run `./tests/shell.sh` in a terminal to verify Zsh and Bash routing using stubs.
  The Windows PowerShell snippet has not been tested on a Windows machine.

## At the pause screen

| Action | Result |
|---|---|
| **Enter** | Open a confirmation dialog on macOS and Windows. On Linux, show a terminal confirmation and type `send` to confirm. |
| **send** then **Enter** | Send **Continue where you left off.** to the saved session. |
| **q** then **Enter** | Exit without sending. The terminal prints the full command for reopening that session later. |

The guard resets terminal drawing modes after a forced stop and clears the
visible screen before returning to Claude. It does not erase scrollback.
The pause screen shows the first eight characters of the session identifier.
Starting `claude-guard --resume UUID` explicitly reopens a saved conversation
without adding the guard's continuation prompt. No guard starts at boot.

## Corporate network only (optional)

A router list adds one more stop: Claude runs only while every Wi-Fi or
Ethernet-type link of the computer leads to a listed router. Without the list,
any network is allowed.

| OS | Router list |
|---|---|
| macOS, Linux | `~/.config/claude-guard/networks` |
| Windows | `%APPDATA%\claude-guard\networks` |

One router hardware (MAC) address per line, then an optional note. `#` starts a
comment. Save the file as ASCII or UTF-8.

```
# Office, 3rd floor
02:00:5e:00:00:01  Office Wi-Fi
```

- On the corporate network, run `claude-guard --network`. It prints the list
  path and every link with its router. Add the addresses marked `not listed`,
  then run `claude-guard --check`. It must report `Network: corporate.` Repeat
  on other floors or offices that use another router.
- Leaving the network for another Wi-Fi, a phone hotspot, USB tethering or no
  network stops Claude like a lock. The pause screen waits for a listed router,
  then for a manual send.
- An invalid or empty list, or a router whose address cannot be read, blocks
  Claude. Delete the file to turn the rule off.
- The router's hardware address needs no location permission, unlike the
  Wi-Fi name, and a VPN running over the corporate Wi-Fi does not change it.
  Only IPv4 routers count. Tunnels and virtual adapters are skipped.
- The guard reads the routing table and the ARP cache (macOS sysctl, Linux
  /proc, Windows IP Helper) about once a second. When the router's address is
  not cached, it sends one empty UDP datagram to the router.
- This prevents accidents. It is not access control: anyone can edit the list
  or start the official CLI directly. A strict rule belongs in the corporate
  network or proxy.

## Updates and background tasks

- Use the command again for the next new session to pick up a new guard build.
  A running guard keeps the version that started it.
- The guard leaves Claude Code's auto-update, telemetry, cron, agent view and
  background settings untouched. It inherits the user's and organization's
  environment. It resolves the installed Claude command again at each launch.
  It never replaces the Claude executable, edits the user's settings, or pins
  Claude to a version.
- Only a temporary SessionStart hook tracks the current UUID when switching
  sessions. The hook uses the direct executable form supported by current
  Claude Code. The guard keeps a UUID and temporary hook settings in a private
  working directory and cleans up on normal exit. It stores no prompts or
  transcripts. If managed settings prevent hooks, quit before switching
  conversations and explicitly reopen the intended UUID.
- This is a per-terminal launcher. Other terminals, IDEs, Desktop, cloud tasks,
  detached supervisors, remote jobs and external services can keep running.
  In particular, work moved into a separate background service may survive a
  lock. Requests already accepted by a server cannot be recalled. No firewall,
  Wi-Fi policy or network proxy is configured; the optional router list only
  stops this launcher.

## Platform details

- **macOS** uses IOKit and NSWorkspace for sleep, wake and display state.
  Lock notifications and the lid property depend on macOS implementation
  details. The lid is polled about every 150 ms while scheduled.
- **Windows** uses WTS session changes, a hidden power notification window,
  lid and display notifications and a Job Object. The launcher starts the child
  suspended, assigns it to the job and then hands it the console. If Windows
  reports a lid but never supplies its state, preflight fails. A conventional
  Windows console is required. WSL and npm-only .cmd shims are outside scope.
- **Linux** uses login1 session Active and LockedHint, the Lock signal,
  LidClosed and a sleep delay inhibitor. The local desktop must report locking
  to logind and the firmware must report the lid. Display blanking alone is
  not a lock event on Linux. SSH, containers and desktops without compatible
  logind support are outside scope. Losing the required bus stops the session.
- Notification delivery is subject to OS scheduling. Hardware or an OS policy
  that hides events can prevent detection. No zero-packet guarantee is made.

## Source build and validation

On macOS with Apple command line tools or Linux with a C compiler, run
`./build.sh` and `./claude-guard --check`. The output is local to this folder.
To use the command in other directories, link it into an existing directory on
PATH with `ln -s "$PWD/claude-guard" "$HOME/.local/bin/claude-guard"`. Keep
the source directory in place. To uninstall, remove only the link and this
standalone directory.

For Windows with Zig, run the following command from the source directory.

```powershell
zig cc -Wall -Wextra -O2 -s -municode windows.c -lwtsapi32 -luser32 -lpowrprof -lbcrypt -liphlpapi -o claude-guard.exe
```

On a Mac or Linux host with Zig, `./cross-build.sh` builds both target
architectures for Windows and Linux. The builds here used Zig 0.15.2.

On macOS or Linux, the following offline tests use a fake CLI and localhost.
They exercise session tracking, input flushing, restoration of the terminal,
environment inheritance, monitor failure, socket closure and the router list
with simulated network changes. The simulated
Linux tests exercise the POSIX supervisor without connecting to logind.

```sh
uv run --offline --no-project --python 3.12 python tests/check.py
```

On a Mac with tmux, `./tests/screen.sh` verifies that the old frame and the
pause prompt disappear at the right transitions in a private terminal.

**Validation status.** The Mac build passed preflight, simulated-event
tests and a terminal redraw test. Its router check read the real routing table
(Wi-Fi under a VPN) and refused a launch with a foreign router list. The Windows and Linux binaries were
cross-compiled on macOS. Their native OS integrations, the router check included, still need device tests.
Before deployment, use a disposable conversation to verify lock/unlock,
lid close/open with and without a dock, sleep/wake, cancellation, manual
continuation and ordinary exit. Check the resumed conversation ID.
