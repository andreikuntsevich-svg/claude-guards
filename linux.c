#define _GNU_SOURCE
#include "guard_ui.h"
#include "session.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

static char token[37], id[37], folder[96], record[112], settings[112];
static pid_t child;
static bool stopping;
static unsigned long generation;
static struct termios original;
static volatile sig_atomic_t interruptSignal, manualStop;

static void stopAgent(void) {
    ++generation;
    if (child > 0 && !stopping) {
        stopping = true;
        kill(-child, SIGKILL);
        kill(child, SIGKILL);
    }
}

#ifdef CG_SIMULATE
#define CG_FAKE_UPLINKS
#endif
#include "network.h"
#ifdef CG_SIMULATE
#include "tests/simulate_linux.h"
#else
#include "linux_power.h"
#endif

// The session is allowed and, with a router list, every link leads to a listed router.
static const char *netWait;
static bool allowed(int timeout, bool fresh) {
    netWait = NULL;
    if (!powerPoll(timeout)) return false;
    if (!cg_network(fresh)) return true;
    netWait = CG_WAIT_NETWORK;
    stopAgent();
    return false;
}

static void signalHandler(int sig) {
    if (sig == SIGUSR1) manualStop = 1;
    else interruptSignal = sig;
}

static bool newId(char out[37]) {
    unsigned char bytes[16];
    FILE *rng = fopen("/dev/urandom", "rb");
    if (!rng) return false;
    bool ok = fread(bytes, 1, sizeof bytes, rng) == sizeof bytes;
    fclose(rng);
    if (!ok) return false;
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

static void paths(const char *key) {
    snprintf(folder, sizeof folder, "/tmp/claude-guard.%s", key);
    snprintf(record, sizeof record, "%s/session", folder);
    snprintf(settings, sizeof settings, "%s/hook.json", folder);
}

static int remember(const char *key) {
    if (!cg_uuid(key)) return 2;
    paths(key);
    struct stat s;
    if (lstat(folder, &s) || !S_ISDIR(s.st_mode) || s.st_uid != geteuid() ||
        (s.st_mode & 077) || !cg_hook_id(stdin, id)) return 1;
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s/id.XXXXXX", folder);
    int fd = mkstemp(tmp);
    if (fd < 0) return 1;
    bool ok = write(fd, id, 36) == 36;
    if (close(fd) || !ok || rename(tmp, record)) { unlink(tmp); return 1; }
    return 0;
}

static void cleanup(void) {
    unlink(record);
    unlink(settings);
    rmdir(folder);
}

static bool spawnClaude(bool resume, bool send) {
    if (!allowed(0, true) || interruptSignal || manualStop) return false;
    const char *args[] = { "claude", resume ? "--resume" : "--session-id",
                           id, "--settings", settings, send ? CG_PROMPT : NULL, NULL };
    pid_t parent = getpid();
    pid_t pid = fork();
    if (pid < 0) return false;
    if (!pid) {
        if (setpgid(0, 0) < 0) _exit(125);
#ifdef __linux__
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) < 0) _exit(125);
#endif
        if (getppid() != parent) _exit(125);
        for (int sig = 1; sig < NSIG; ++sig)
            if (sig != SIGSTOP && sig != SIGKILL) signal(sig, SIG_DFL);
        raise(SIGSTOP);
        execvp(args[0], (char *const *)args);
        perror("claude");
        _exit(127);
    }
    int status;
    pid_t result;
    do { result = waitpid(pid, &status, WUNTRACED); } while (result < 0 && errno == EINTR);
    if (result != pid || !WIFSTOPPED(status)) return false;
    child = pid;
    stopping = false;
    if (tcsetpgrp(STDIN_FILENO, pid) < 0 || !allowed(0, false) || stopping ||
        interruptSignal || manualStop || kill(pid, SIGCONT)) stopAgent();
    return true;
}

static int run(bool resume) {
    if (!spawnClaude(resume, false)) return 1;
    bool ready = false, confirming = false;
    const char *hint = NULL, *shown = NULL;
    for (;;) {
        bool active = allowed(175, false);
        if (manualStop) { manualStop = 0; stopAgent(); }
        if (interruptSignal || unavailable) stopAgent();
        if (child) {
            int status;
            pid_t result = waitpid(child, &status, WNOHANG | WUNTRACED);
            if (!result || (result < 0 && errno == EINTR)) continue;
            if (result > 0 && WIFSTOPPED(status)) { stopAgent(); continue; }
            child = 0;
            if (tcsetpgrp(0, getpgrp()) || tcsetattr(0, TCSAFLUSH, &original)) return 1;
            if (stopping || result < 0 || WIFSIGNALED(status)) fputs(CG_RESET CG_CLEAR, stderr);
            if (result < 0) return 1;
            if (!stopping) return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
            cg_load(fopen(record, "rb"), id);
            cg_pause(id, false, (shown = netWait));
            ready = confirming = false;
            hint = NULL;
        }
        if (interruptSignal) return 128 + interruptSignal;
        if (unavailable) { fputs("Lost the logind monitor. Stopped.\n", stderr); return 1; }
        if (!active) {
            if (ready || shown != netWait) cg_pause(id, false, netWait);
            shown = netWait;
            ready = confirming = false;
            hint = NULL;
            continue;
        }
        if (!ready) {
            if (tcflush(0, TCIFLUSH) < 0) return 1;
            cg_pause(id, true, hint);
            ready = true;
            hint = NULL;
        }
        struct pollfd input = { .fd = 0, .events = POLLIN };
        if (poll(&input, 1, 0) <= 0) continue;
        if (input.revents & (POLLERR | POLLHUP | POLLNVAL)) return 1;
        if (!(input.revents & POLLIN)) continue;
        char line[128];
        ssize_t n = read(0, line, sizeof line);
        if (n <= 0) return 0;
        CGAction choice = line[n-1] == '\n' ? cg_action(line, (size_t)n-1) : CG_RETRY;
        if (choice == CG_QUIT) { cg_exit_screen(id); return 0; }
        if (choice == CG_CONFIRM) {
            confirming = !confirming;
            hint = confirming ? "Type send to confirm or press Enter to cancel." : NULL;
        }
        if (choice == CG_RETRY) hint = CG_RETRY_HINT;
        if (choice == CG_SEND) {
            unsigned long before = generation;
            if (allowed(0, true) && before == generation && !interruptSignal) {
                tcflush(STDIN_FILENO, TCIFLUSH);
                cg_clear();
                if (!spawnClaude(true, true)) return 1;
            }
        }
        ready = false;
    }
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--record")) return remember(argv[2]);
    bool check = argc == 2 && !strcmp(argv[1], "--check");
    bool help = argc == 2 && !strcmp(argv[1], "--help");
    if (argc == 2 && !strcmp(argv[1], "--network")) return cg_network_report();
    bool resume = argc == 3 && !strcmp(argv[1], "--resume") && cg_uuid(argv[2]);
    if (help || (argc != 1 && !check && !resume)) {
        fputs("Usage: claude-guard [--resume UUID | --check | --network | --help]\n", stderr);
        return help ? 0 : 2;
    }
    if (!check && (!isatty(0) || !isatty(1) || !isatty(2) || tcgetpgrp(0) != getpgrp() ||
        tcgetattr(0, &original) || !(original.c_lflag & ICANON))) {
        fputs("Use a local interactive terminal.\n", stderr);
        return 2;
    }
    if (!setupPower() || !powerPoll(0)) {
        fputs("Cannot verify an unlocked local logind session, lid and sleep monitor. Claude not started.\n", stderr);
        return 1;
    }
    if (check) {
        puts("logind session active, lid open, sleep monitor ready. No Claude started.");
        return cg_network_line();
    }
    const char *network = cg_network(true);
    if (network) {
        fprintf(stderr, "Claude not started: %s. See claude-guard --network.\n", network);
        return 1;
    }
    if (!newId(token) || !newId(id)) return 1;
    if (resume) memcpy(id, argv[2], 37);
    paths(token);
    if (mkdir(folder, 0700)) return 1;
    atexit(cleanup);
    char path[PATH_MAX];
#ifdef __linux__
    if (!realpath("/proc/self/exe", path)) return 1;
#else
    if (!realpath(argv[0], path)) return 1;
#endif
    if (!cg_settings(fopen(settings, "wx"), path, token)) return 1;
    signal(SIGTTOU, SIG_IGN); signal(SIGTSTP, SIG_IGN); signal(SIGCHLD, SIG_DFL);
    signal(SIGINT, signalHandler); signal(SIGTERM, signalHandler);
    signal(SIGHUP, signalHandler); signal(SIGQUIT, signalHandler); signal(SIGUSR1, signalHandler);
    fprintf(stderr, "Claude Guard  ·  %s\n", id);
    return run(resume);
}
