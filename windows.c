#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef UNICODE
#define UNICODE
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <wtsapi32.h>
#include <powrprof.h>
#include <bcrypt.h>
#include <wchar.h>
#include "guard_ui.h"
#include "session.h"
#include "network.h"

static const GUID lidGuid = {0xba3e0f4d,0xb817,0x4094,{0xa2,0xd1,0xd5,0x63,0x79,0xe6,0xa0,0xf3}};
static const GUID displayGuid = {0x2b84c20e,0xad23,0x4ddf,{0x93,0xdb,0x05,0xff,0xbd,0x7e,0xfc,0xa5}};
static HANDLE input, output, errorHandle, job, process;
static DWORD inMode, outMode, errMode;
static UINT inCP, outCP;
static bool asleep, lidUnknown, closed, screenOff, locked, stopped;
static volatile LONG running, quitting;
static unsigned long generation;
static char id[37], token[37];
static wchar_t folder[1024], settings[1100], record[1100];

static bool newId(char out[37]) {
    BYTE bytes[16];
    if (BCryptGenRandom(NULL, bytes, 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return false;
    bytes[6] = (bytes[6] & 15) | 64;
    bytes[8] = (bytes[8] & 63) | 128;
    int pos = 0;
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out[pos++] = '-';
        snprintf(out + pos, 3, "%02x", bytes[i]);
        pos += 2;
    }
    return true;
}

static bool paths(void) {
    wchar_t temp[900], key[37];
    DWORD n = GetTempPathW(900, temp);
    if (!n || n >= 900 || !MultiByteToWideChar(CP_UTF8, 0, token, -1, key, 37)) return false;
    swprintf(folder, 1024, L"%lsclaude-guard.%ls", temp, key);
    swprintf(settings, 1100, L"%ls\\hook.json", folder);
    swprintf(record, 1100, L"%ls\\session", folder);
    return true;
}

static int remember(const wchar_t *arg) {
    if (!WideCharToMultiByte(CP_UTF8, 0, arg, -1, token, 37, NULL, NULL) ||
        !cg_uuid(token) || !paths() || !cg_hook_id(stdin, id)) return 1;
    DWORD attributes = GetFileAttributesW(folder);
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return 1;
    wchar_t tmp[1100];
    swprintf(tmp, 1100, L"%ls\\session-%lu", folder, GetCurrentProcessId());
    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 1;
    DWORD bytes = 0;
    BOOL ok = WriteFile(h, id, 36, &bytes, NULL);
    CloseHandle(h);
    if (ok && bytes == 36 && MoveFileExW(tmp, record, MOVEFILE_REPLACE_EXISTING)) return 0;
    DeleteFileW(tmp);
    return 1;
}

static void restoreConsole(void) {
    SetConsoleMode(input, inMode);
    SetConsoleMode(output, outMode);
    SetConsoleMode(errorHandle, errMode);
    SetConsoleCP(inCP);
    SetConsoleOutputCP(outCP);
}
static bool guardConsole(void) {
    return SetConsoleMode(errorHandle, errMode | ENABLE_PROCESSED_OUTPUT |
                           ENABLE_VIRTUAL_TERMINAL_PROCESSING) && SetConsoleOutputCP(CP_UTF8);
}

static void stopAgent(void) {
    ++generation;
    if (job && !stopped) {
        stopped = true;
        if (!TerminateJobObject(job, 130)) {
            // Kill-on-close still applies if TerminateJobObject fails.
            CloseHandle(job);
            job = NULL;
            InterlockedExchange(&quitting, 1);
        }
    }
}

static BOOL WINAPI control(DWORD code) {
    if (code != CTRL_C_EVENT && code != CTRL_BREAK_EVENT) return FALSE;
    if (!InterlockedCompareExchange(&running, 0, 0)) InterlockedExchange(&quitting, 1);
    return TRUE; // Interactive Claude receives its own console control event.
}

static LRESULT CALLBACK powerWindow(HWND window, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_WTSSESSION_CHANGE) {
        if (w == WTS_SESSION_LOCK || w == WTS_CONSOLE_DISCONNECT || w == WTS_REMOTE_DISCONNECT) {
            locked = true;
            stopAgent();
        } else if (w == WTS_SESSION_UNLOCK || w == WTS_CONSOLE_CONNECT || w == WTS_REMOTE_CONNECT) {
            locked = false;
            stopAgent();
        }
        return 0;
    }
    if (msg == WM_POWERBROADCAST) {
        if (w == PBT_APMSUSPEND) { asleep = true; stopAgent(); }
        if (w == PBT_APMRESUMEAUTOMATIC || w == PBT_APMRESUMESUSPEND) {
            asleep = false;
            stopAgent();
        }
        if (w == PBT_POWERSETTINGCHANGE && l) {
            POWERBROADCAST_SETTING *event = (POWERBROADCAST_SETTING *)l;
            if (event->DataLength == sizeof(DWORD)) {
                DWORD value;
                memcpy(&value, event->Data, sizeof value);
                if (IsEqualGUID(&event->PowerSetting, &lidGuid)) {
                    lidUnknown = false;
                    closed = value != 1;
                    if (closed) stopAgent();
                } else if (IsEqualGUID(&event->PowerSetting, &displayGuid)) {
                    screenOff = value == 0;
                    if (screenOff) stopAgent();
                }
            }
        }
        return TRUE;
    }
    if (msg == WM_ENDSESSION && w) { stopAgent(); InterlockedExchange(&quitting, 1); }
    return DefWindowProcW(window, msg, w, l);
}

static void pump(DWORD delay) {
    MsgWaitForMultipleObjectsEx(0, NULL, delay, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

static bool observe(void) {
    WNDCLASSW cls = {0};
    cls.hInstance = GetModuleHandleW(NULL);
    cls.lpfnWndProc = powerWindow;
    cls.lpszClassName = L"ClaudeGuardPowerEvents";
    if (!RegisterClassW(&cls)) return false;
    // A hidden top-level window receives power broadcasts. HWND_MESSAGE does not.
    HWND win = CreateWindowExW(0, cls.lpszClassName, L"", 0, 0, 0, 0, 0, NULL, NULL, cls.hInstance, NULL);
    SYSTEM_POWER_CAPABILITIES caps = {0};
    if (!win || !GetPwrCapabilities(&caps)) return false;
    lidUnknown = caps.LidPresent != 0;
    if (!WTSRegisterSessionNotification(win, NOTIFY_FOR_THIS_SESSION) ||
        !RegisterPowerSettingNotification(win, &lidGuid, DEVICE_NOTIFY_WINDOW_HANDLE) ||
        !RegisterPowerSettingNotification(win, &displayGuid, DEVICE_NOTIFY_WINDOW_HANDLE)) return false;
    for (int n = 0; n < 30 && lidUnknown; ++n) pump(100);
    pump(0);
    return !lidUnknown;
}

static bool active(void) {
    if (quitting || locked || asleep || closed || screenOff || lidUnknown) return false;
    LPWSTR buffer = NULL;
    DWORD size = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                     WTSSessionInfoEx, &buffer, &size)) return false;
    WTSINFOEXW *info = (WTSINFOEXW *)buffer;
    bool ok = size >= sizeof(*info) && info->Level == 1 &&
              info->Data.WTSInfoExLevel1.SessionState == WTSActive &&
              info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_UNLOCK;
    WTSFreeMemory(buffer);
    return ok;
}

// The session is allowed and, with a router list, every link leads to a listed router.
static const char *netWait;
static bool allowed(bool fresh) {
    netWait = NULL;
    if (!active()) return false;
    if (!cg_network(fresh)) return true;
    netWait = CG_WAIT_NETWORK;
    return false;
}

static bool spawnClaude(bool resume, bool send) {
    wchar_t exe[4096], cmd[4096], key[37];
    // Resolve the installed launcher again on every start, including after updates.
    const wchar_t *path = _wgetenv(L"PATH");
    DWORD len = path && *path ? SearchPathW(path, L"claude.exe", NULL, 4096, exe, NULL) : 0;
    if (!len || len >= 4096) { fputs("Native claude.exe not found on PATH.\n", stderr); return false; }
    if (!MultiByteToWideChar(CP_UTF8, 0, id, -1, key, 37)) return false;
    int n = swprintf(cmd, 4096, L"claude.exe %ls %ls --settings \"%ls\"%ls",
                     resume ? L"--resume" : L"--session-id", key, settings,
                     send ? L" \"" CG_PROMPT L"\"" : L"");
    if (n <= 0 || n >= 4096 || !allowed(true)) return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {0};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    job = CreateJobObjectW(NULL, NULL);
    if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof limit))
        return false;
    stopped = false;
    STARTUPINFOW start = {0};
    start.cb = sizeof start;
    PROCESS_INFORMATION pi = {0};
    restoreConsole();
    FlushConsoleInputBuffer(input);
    InterlockedExchange(&running, 1);
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &start, &pi)) {
        fprintf(stderr, "Cannot start claude.exe (%lu).\n", GetLastError());
        return false;
    }
    process = pi.hProcess;
    if (!AssignProcessToJobObject(job, process)) {
        TerminateProcess(process, 1);
        CloseHandle(pi.hThread);
        fputs("Cannot isolate Claude in a job. Launch cancelled.\n", stderr);
        return false;
    }
    pump(0);
    if (!allowed(false) || stopped || ResumeThread(pi.hThread) == (DWORD)-1) stopAgent();
    CloseHandle(pi.hThread);
    return true;
}

static int supervise(bool resume) {
    if (!spawnClaude(resume, false)) return 1;
    bool ready = false;
    char line[16];
    size_t count = 0;
    bool invalid = false;
    const char *hint = NULL, *shown = NULL;
    for (;;) {
        pump(process ? 140 : 45);
        bool unlocked = allowed(false);
        if (process) {
            if (!unlocked) stopAgent();
            DWORD state = WaitForSingleObject(process, 0);
            if (state == WAIT_TIMEOUT) continue;
            if (state != WAIT_OBJECT_0) return 1;
            DWORD code = 1;
            GetExitCodeProcess(process, &code);
            InterlockedExchange(&running, 0);
            CloseHandle(process);
            process = NULL;
            restoreConsole();
            if (!stopped) {
                // A normal exit must not terminate intentional background work or an updater.
                JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {0};
                SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof limit);
                return (int)code;
            }
            if (job) CloseHandle(job);
            job = NULL;
            if (!guardConsole()) return 1;
            fputs(CG_RESET, stderr);
            cg_load(_wfopen(record, L"rb"), id);
            cg_pause(id, false, (shown = netWait));
            ready = false;
            hint = NULL;
        }
        if (quitting) return 130;
        if (!unlocked) {
            if (ready || shown != netWait) cg_pause(id, false, netWait);
            shown = netWait;
            ready = false;
            continue;
        }
        if (!ready) {
            FlushConsoleInputBuffer(input);
            count = 0;
            invalid = false;
            cg_pause(id, true, hint);
            ready = true;
            hint = NULL;
        }
        DWORD available;
        if (!GetNumberOfConsoleInputEvents(input, &available)) return 1;
        while (available-- && ready) {
            INPUT_RECORD ev;
            DWORD got;
            if (!ReadConsoleInputW(input, &ev, 1, &got) || !got) return 1;
            if (ev.EventType != KEY_EVENT || !ev.Event.KeyEvent.bKeyDown) continue;
            WCHAR ch = ev.Event.KeyEvent.uChar.UnicodeChar;
            if (!ch) continue;
            if (ch == L'\b') {
                if (count) { --count; fputs("\b \b", stderr); }
                continue;
            }
            if (ch != L'\r') {
                if (ch >= 32 && ch <= 126 && count < sizeof line) {
                    line[count++] = (char)ch;
                    fputc((int)ch, stderr);
                } else invalid = true;
                continue;
            }
            unsigned long before = generation;
            CGAction action = invalid ? CG_RETRY : cg_action(line, count);
            if (action == CG_QUIT) { cg_exit_screen(id); return 0; }
            bool send = action == CG_SEND;
            if (action == CG_CONFIRM)
                send = MessageBoxExW(NULL, L"" CG_QUESTION, L"Claude Code paused",
                         MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION,
                         MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US)) == IDYES;
            if (action == CG_RETRY) hint = CG_RETRY_HINT;
            pump(0);
            ready = false;
            if (send && before == generation && allowed(true)) {
                cg_clear();
                if (!spawnClaude(true, true)) return 1;
            }
        }
    }
}

int wmain(int argc, wchar_t **argv) {
    if (argc == 3 && !wcscmp(argv[1], L"--record")) return remember(argv[2]);
    bool help = argc == 2 && !wcscmp(argv[1], L"--help");
    bool check = argc == 2 && !wcscmp(argv[1], L"--check");
    if (argc == 2 && !wcscmp(argv[1], L"--network")) return cg_network_report();
    bool resume = argc == 3 && !wcscmp(argv[1], L"--resume") &&
        WideCharToMultiByte(CP_UTF8, 0, argv[2], -1, id, 37, NULL, NULL) && cg_uuid(id);
    if (help || (argc != 1 && !check && !resume)) {
        fputs("Usage: claude-guard [--resume UUID | --check | --network | --help]\n", stderr);
        return help ? 0 : 2;
    }
    if (!observe() || !active()) {
        fputs("Cannot confirm an unlocked Windows session and power monitor. Claude not started.\n", stderr);
        return 1;
    }
    if (check) {
        puts("Windows session and power monitor ready. No Claude started.");
        return cg_network_line();
    }
    const char *network = cg_network(true);
    if (network) {
        fprintf(stderr, "Claude not started: %s. See claude-guard --network.\n", network);
        return 1;
    }
    input = GetStdHandle(STD_INPUT_HANDLE);
    output = GetStdHandle(STD_OUTPUT_HANDLE);
    errorHandle = GetStdHandle(STD_ERROR_HANDLE);
    inCP = GetConsoleCP();
    outCP = GetConsoleOutputCP();
    if (!GetConsoleMode(input, &inMode) || !GetConsoleMode(output, &outMode) ||
        !GetConsoleMode(errorHandle, &errMode) || !SetConsoleCtrlHandler(control, TRUE)) {
        fputs("Use a local Windows Terminal console.\n", stderr);
        return 2;
    }
    if ((!resume && !newId(id)) || !newId(token) || !paths()) return 1;
    wchar_t exe[4096];
    char path[16384];
    DWORD n = GetModuleFileNameW(NULL, exe, 4096);
    if (!n || n >= 4096 || !WideCharToMultiByte(CP_UTF8, 0, exe, -1, path, sizeof path, NULL, NULL)
        || !CreateDirectoryW(folder, NULL)) return 1;
    int result = 1;
    setvbuf(stderr, NULL, _IONBF, 0);
    if (cg_settings(_wfopen(settings, L"wb"), path, token) && guardConsole()) {
        fprintf(stderr, "Claude Guard  ·  %s\n", id);
        result = supervise(resume);
    }
    if (job) CloseHandle(job);
    if (process) CloseHandle(process);
    restoreConsole();
    DeleteFileW(record);
    DeleteFileW(settings);
    RemoveDirectoryW(folder);
    return result;
}
