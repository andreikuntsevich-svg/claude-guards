// macOS foreground launcher. The guard itself never connects to a server. With a
// router list it reads the routing table and may send one UDP datagram to a router.
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <IOKit/IOMessage.h>
#import <IOKit/pwr_mgt/IOPMLib.h>
#include <errno.h>
#include <mach-o/dyld.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#include "guard_ui.h"
#include "network.h"

extern char **environ;
static io_connect_t powerPort;
static io_service_t powerRoot;
static pid_t child;
static struct termios originalTTY;
static volatile sig_atomic_t interruptSignal, manualStop;
static bool locked, away, sleeping, displayOff;
static NSString *pauseReason;
static unsigned long generation;
static NSString *sessionID;
static NSString *recordPath;

static void signalHandler(int sig) {
    if (sig == SIGUSR1) manualStop = 1;
    else interruptSignal = sig;
}

// Read the physical lid separately: an external display can keep a closed Mac awake.
static NSNumber *lidClosed(void) {
    if (!powerRoot) return nil;
    return CFBridgingRelease(IORegistryEntryCreateCFProperty(
        powerRoot, CFSTR("AppleClamshellState"), kCFAllocatorDefault, 0));
}

static NSString *powerBlockedBy(void) {
    if (sleeping) return @"sleep";
    if (displayOff) return @"screen asleep";
    if (away) return @"inactive user";
    if (locked) return @"screen locked";
    NSNumber *lid = lidClosed();
    if (!lid) return @"lid state unavailable";
    if (lid.boolValue) return @"lid closed";
    NSDictionary *s = CFBridgingRelease(CGSessionCopyCurrentDictionary());
    if (!s || ![s[(__bridge NSString *)kCGSessionOnConsoleKey] boolValue])
        return @"inactive console";
    if ([s[@"CGSSessionScreenIsLocked"] boolValue]) return @"screen locked";
    return nil;
}

static NSString *blockedBy(void) {
    NSString *power = powerBlockedBy();
    if (power) return power;
    const char *network = cg_network(false);
    return network ? @(network) : nil;
}

static const char *waiting(void) {
    return !powerBlockedBy() && cg_network(false) ? CG_WAIT_NETWORK : NULL;
}

// Never SIGCONT an interrupted agent: queued requests and timers would resume too.
// child is the leader of a private process group and cannot be reused until reaped.
static void stopAgent(NSString *reason) {
    ++generation;
    if (!child || pauseReason) return;
    pauseReason = reason;
    if (kill(-child, SIGKILL) < 0 && errno != ESRCH) perror("killpg");
    // Also cover a group leader that has changed its own process group.
    (void)kill(child, SIGKILL);
}

static void powerChanged(void *unused, io_service_t service, natural_t msg, void *arg) {
    (void)unused; (void)service;
    if (msg == kIOMessageSystemWillSleep || msg == kIOMessageCanSystemSleep) {
        if (msg == kIOMessageSystemWillSleep) {
            sleeping = true;
            stopAgent(@"system sleep");
        }
        IOAllowPowerChange(powerPort, (long)arg);
    } else if (msg == kIOMessageSystemHasPoweredOn) {
        sleeping = false;
        stopAgent(@"system wake");
    }
}

static void screenEvent(bool isLocked) {
    locked = isLocked;
    stopAgent(isLocked ? @"screen locked" : @"screen unlocked");
}

static bool observePower(void) {
    IONotificationPortRef notifications = NULL;
    io_object_t notifier = 0;
    powerPort = IORegisterForSystemPower(NULL, &notifications, powerChanged, &notifier);
    if (!powerPort || !notifications) return false;
    CFRunLoopAddSource(CFRunLoopGetMain(), IONotificationPortGetRunLoopSource(notifications),
                       kCFRunLoopCommonModes);
    NSNotificationCenter *workspace = NSWorkspace.sharedWorkspace.notificationCenter;
    void (^observe)(NSNotificationName, bool *, bool) =
    ^(NSNotificationName name, bool *flag, bool value) {
        [workspace addObserverForName:name object:nil queue:NSOperationQueue.mainQueue
                          usingBlock:^(NSNotification *event) {
            *flag = value;
            stopAgent(event.name);
        }];
    };
    observe(NSWorkspaceWillSleepNotification, &sleeping, true);
    observe(NSWorkspaceDidWakeNotification, &sleeping, false);
    observe(NSWorkspaceScreensDidSleepNotification, &displayOff, true);
    observe(NSWorkspaceScreensDidWakeNotification, &displayOff, false);
    observe(NSWorkspaceSessionDidResignActiveNotification, &away, true);
    observe(NSWorkspaceSessionDidBecomeActiveNotification, &away, false);

    NSDistributedNotificationCenter *center = NSDistributedNotificationCenter.defaultCenter;
    for (NSString *name in @[@"com.apple.screenIsLocked", @"com.apple.screenIsUnlocked"]) {
        [center addObserverForName:name object:nil queue:NSOperationQueue.mainQueue
                        usingBlock:^(NSNotification *event) {
            screenEvent([event.name isEqualToString:@"com.apple.screenIsLocked"]);
        }];
    }
    return true;
}

static NSString *uuid(NSString *s) {
    if (![s isKindOfClass:NSString.class]) return nil;
    return [[[NSUUID alloc] initWithUUIDString:s] UUIDString].lowercaseString;
}

// SessionStart also runs on /clear and /resume. Only the UUID is saved in our
// per-launch private directory. No transcript or prompt is copied.
static int rememberSession(const char *file) {
    @autoreleasepool {
        NSString *path = @(file);
        if (![path.lastPathComponent isEqual:@"session"] ||
            ![path.stringByDeletingLastPathComponent.lastPathComponent hasPrefix:@"claude-guard."] ||
            ![path.stringByDeletingLastPathComponent.stringByDeletingLastPathComponent isEqual:@"/tmp"])
            return 2;
        NSData *data = NSFileHandle.fileHandleWithStandardInput.readDataToEndOfFile;
        id json = [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL];
        if (![json isKindOfClass:NSDictionary.class]) return 1;
        NSString *identifier = uuid(json[@"session_id"]);
        if (!identifier) return 1;
        return [identifier writeToFile:@(file) atomically:YES encoding:NSUTF8StringEncoding
                                 error:NULL] ? 0 : 1;
    }
}

static NSString *sessionHook(void) {
    char binary[PATH_MAX], path[PATH_MAX];
    uint32_t size = sizeof binary;
    if (_NSGetExecutablePath(binary, &size) || !realpath(binary, path)) return nil;
    NSString *executable = [NSString stringWithUTF8String:path];
    if (!executable) return nil;
    NSDictionary *handler = @{@"type":@"command", @"command":executable,
                              @"args":@[@"--record", recordPath]};
    NSDictionary *settings = @{@"hooks":@{@"SessionStart":@[@{@"hooks":@[handler]}]}};
    NSData *encoded = [NSJSONSerialization dataWithJSONObject:settings options:0 error:NULL];
    return [[NSString alloc] initWithData:encoded encoding:NSUTF8StringEncoding];
}

static bool startAgent(bool resume, bool send) {
    cg_network(true);
    NSString *blocked = blockedBy();
    if (blocked || interruptSignal || manualStop) {
        fprintf(stderr, "Guard: launch blocked (%s).\n", (blocked ? blocked : @"interrupted").UTF8String);
        return false;
    }
    NSString *settings = sessionHook();
    if (!settings) return false;
    const char *args[] = {
        "claude", resume ? "--resume" : "--session-id", sessionID.UTF8String,
        "--settings", settings.UTF8String, send ? CG_PROMPT : NULL, NULL
    };
    posix_spawnattr_t attr;
    sigset_t defaults, mask;
    sigemptyset(&defaults);
    for (int sig = 1; sig < NSIG; ++sig)
        if (sig != SIGKILL && sig != SIGSTOP) sigaddset(&defaults, sig);
    sigemptyset(&mask);
    int err = posix_spawnattr_init(&attr);
    if (err) { errno = err; perror("spawn attributes"); return false; }
    short flags = POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_START_SUSPENDED |
                  POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK;
    pid_t pid = 0;
    if (!(err = posix_spawnattr_setflags(&attr, flags)) &&
        !(err = posix_spawnattr_setpgroup(&attr, 0)) &&
        !(err = posix_spawnattr_setsigdefault(&attr, &defaults)) &&
        !(err = posix_spawnattr_setsigmask(&attr, &mask)))
        err = posix_spawnp(&pid, "claude", NULL, &attr, (char *const *)args, environ);
    posix_spawnattr_destroy(&attr);
    if (err) { errno = err; perror("start claude"); return false; }
    child = pid;
    pauseReason = nil;
    // Hand the real terminal to the new child before it can read or send anything.
    if (tcsetpgrp(STDIN_FILENO, pid) != 0 || blockedBy() || interruptSignal || manualStop ||
        kill(pid, SIGCONT) != 0) stopAgent(@"launch interrupted");
    return true;
}

static void reclaimTTY(bool resetScreen) {
    if (tcsetpgrp(STDIN_FILENO, getpgrp()) == 0) {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &originalTTY);
        if (resetScreen) {
            fputs(CG_RESET, stderr);
            cg_clear();
        }
    }
}

static bool confirmSend(void) {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    NSAlert *alert = [[NSAlert alloc] init];
    alert.messageText = @"Claude Code paused";
    alert.informativeText = [NSString stringWithFormat:
        @"%s\n\n%@\n%@", CG_QUESTION,
        NSFileManager.defaultManager.currentDirectoryPath, sessionID];
    [alert addButtonWithTitle:@"Send"].keyEquivalent = @"";
    [alert addButtonWithTitle:@"Cancel"].keyEquivalent = @"\r";
    [NSApp activate];
    return [alert runModal] == NSAlertFirstButtonReturn;
}

static void pollEvents(void) {
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.15, false);
    if (manualStop) { manualStop = 0; stopAgent(@"manual pause"); }
    if (interruptSignal) stopAgent(@"terminal closed");
    if (child && !pauseReason) {
        NSString *reason = blockedBy();
        if (reason) stopAgent(reason);
    }
}

static int supervise(bool resume) {
    if (!startAgent(resume, false)) return 1;
    unsigned long ready = 0;
    const char *hint = NULL, *shown = NULL;
    for (;;) @autoreleasepool {
        pollEvents();
        if (child) {
            int status;
            pid_t result = waitpid(child, &status, WNOHANG | WUNTRACED);
            if (result > 0 && WIFSTOPPED(status)) {
                stopAgent(@"terminal suspend");
                continue;
            }
            if (result == 0 || (result < 0 && errno == EINTR)) continue;
            child = 0;
            reclaimTTY(pauseReason != nil || result < 0 || WIFSIGNALED(status));
            if (result < 0) { perror("waitpid"); return 1; }
            if (!pauseReason)
                return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
            NSString *saved = [NSString stringWithContentsOfFile:recordPath
                                           encoding:NSUTF8StringEncoding error:NULL];
            NSString *latest = uuid(saved);
            if (latest) sessionID = latest;
            cg_pause(sessionID.UTF8String, false, (shown = waiting()));
            hint = NULL;
            ready = 0;
        }
        if (interruptSignal) return 128 + interruptSignal;
        if (blockedBy()) {
            const char *text = waiting();
            if (ready || text != shown) cg_pause(sessionID.UTF8String, false, text);
            shown = text;
            ready = 0;
            hint = NULL;
            continue;
        }
        if (ready != generation) {
            if (tcflush(STDIN_FILENO, TCIFLUSH) < 0) return 1;
            ready = generation;
            cg_pause(sessionID.UTF8String, true, hint);
            hint = NULL;
        }
        struct pollfd input = { .fd = STDIN_FILENO, .events = POLLIN };
        int n = poll(&input, 1, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 || (input.revents & (POLLERR | POLLHUP | POLLNVAL))) return 1;
        if (!(input.revents & POLLIN)) continue;
        char line[128];
        ssize_t size = read(STDIN_FILENO, line, sizeof line);
        if (size <= 0) return 0;
        CGAction choice = line[size-1] == '\n' ? cg_action(line, (size_t)size-1) : CG_RETRY;
        if (choice == CG_QUIT) { cg_exit_screen(sessionID.UTF8String); return 0; }
        if (choice == CG_RETRY) hint = CG_RETRY_HINT;
        bool send = choice == CG_SEND || (choice == CG_CONFIRM && confirmSend());
        // Drain notifications that arrived during the dialog before accepting consent.
        pollEvents();
        if (send && !interruptSignal && ready == generation && !blockedBy()) {
            tcflush(STDIN_FILENO, TCIFLUSH);
            cg_clear();
            if (!startAgent(true, true)) return 1;
        }
        ready = 0;
    }
}

static void usage(void) {
    fputs("Usage: claude-guard [--resume UUID | --check | --network | --help]\n"
          "Runs an interactive local Claude Code session. Sleep, lid close or lock\n"
          "kills its foreground group immediately. In-progress edits may be partial.\n"
          "At the paused prompt use Enter for a Send dialog, send to send directly,\n"
          "or q to quit. Resume uses Claude's saved history. No cloud/IDE coverage.\n"
          "--network shows the routers of the current links and the optional router list.\n", stderr);
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc == 3 && !strcmp(argv[1], "--record")) return rememberSession(argv[2]);
        bool check = argc == 2 && !strcmp(argv[1], "--check");
        bool resume = argc == 3 && !strcmp(argv[1], "--resume");
        if (argc == 2 && !strcmp(argv[1], "--help")) { usage(); return 0; }
        if (argc == 2 && !strcmp(argv[1], "--network")) return cg_network_report();
        if (resume) sessionID = uuid(@(argv[2]));
        else sessionID = NSUUID.UUID.UUIDString.lowercaseString;
        if (!sessionID || (!resume && !check && argc != 1)) { usage(); return 2; }
        powerRoot = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOPMrootDomain"));
        if (!observePower()) { fputs("Cannot register sleep notifications.\n", stderr); return 1; }
        if (check) {
            NSString *reason = powerBlockedBy();
            printf("Power observer registered. Lid: %s. Session: %s. No Claude started.\n",
                   !lidClosed() ? "unknown" : lidClosed().boolValue ? "closed" : "open",
                   (reason ? reason : @"ready").UTF8String);
            return cg_network_line() || reason ? 1 : 0;
        }
        if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO) ||
            tcgetpgrp(STDIN_FILENO) != getpgrp() || tcgetattr(STDIN_FILENO, &originalTTY) ||
            !(originalTTY.c_lflag & ICANON)) {
            fputs("Run claude-guard in a foreground interactive terminal.\n", stderr);
            return 2;
        }
        signal(SIGTTOU, SIG_IGN);
        signal(SIGTSTP, SIG_IGN);
        signal(SIGCHLD, SIG_DFL);
        for (NSNumber *number in @[@(SIGUSR1), @(SIGTERM), @(SIGHUP), @(SIGQUIT), @(SIGINT)])
            signal(number.intValue, signalHandler);
        char tmp[] = "/tmp/claude-guard.XXXXXXXX";
        if (!mkdtemp(tmp)) { perror("mkdtemp"); return 1; }
        recordPath = [@(tmp) stringByAppendingPathComponent:@"session"];
        fprintf(stderr, "Claude Guard  ·  %s\n", sessionID.UTF8String);
        int status = supervise(resume);
        unlink(recordPath.fileSystemRepresentation);
        rmdir(tmp);
        return status;
    }
}
