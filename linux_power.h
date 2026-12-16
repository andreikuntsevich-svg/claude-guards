#ifndef GUARD_LINUX_POWER_H
#define GUARD_LINUX_POWER_H
// Use the stable libsystemd ABI at runtime so building doesn't require development headers.
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <time.h>
typedef struct sd_bus Bus;
typedef struct sd_bus_message Message;
typedef struct sd_bus_error Error;
typedef struct sd_bus_slot Slot;
typedef int (*Handler)(Message *, void *, Error *);
static int (*open_system)(Bus **);
static int (*call_method)(Bus *, const char *, const char *, const char *, const char *, Error *, Message **, const char *, ...);
static int (*read_msg)(Message *, const char *, ...);
static Message *(*unref_msg)(Message *);
static int (*get_prop)(Bus *, const char *, const char *, const char *, const char *, Error *, char, void *);
static int (*match)(Bus *, Slot **, const char *, const char *, const char *, const char *, Handler, void *);
static int (*get_fd)(Bus *);
static int (*process)(Bus *, Message **);
static int (*set_timeout)(Bus *, uint64_t);
static Bus *bus;
static char session[512];
static int inhibitor = -1;
static bool asleep, unavailable, forcedLock, sawLock;
static int64_t lastGap;
#define SERVICE "org.freedesktop.login1"
#define MANAGER SERVICE ".Manager"
#define SESSION SERVICE ".Session"
#define BASE "/org/freedesktop/login1"

static bool holdSleep(void) {
    if (inhibitor >= 0) return true;
    Message *reply = NULL;
    int fd;
    if (call_method(bus, SERVICE, BASE, MANAGER, "Inhibit", NULL, &reply, "ssss",
                    "sleep", "Claude Guard", "Stop the foreground session", "delay") >= 0 &&
        read_msg(reply, "h", &fd) > 0) inhibitor = fcntl(fd, F_DUPFD_CLOEXEC, 3);
    unref_msg(reply);
    return inhibitor >= 0;
}

static int powerMessage(Message *m, void *ctx, Error *error) {
    (void)ctx; (void)error;
    int state;
    if (read_msg(m, "b", &state) <= 0) { unavailable = true; stopAgent(); return 0; }
    asleep = state != 0;
    stopAgent();
    // The delay lock is closed by powerPoll after signaling the process group.
    return 0;
}

static int lockMessage(Message *m, void *ctx, Error *error) {
    (void)m; (void)error;
    forcedLock = (ctx != NULL);
    stopAgent();
    return 0;
}

static bool flag(const char *key, bool local, bool *out) {
    int b = 0;
    if (get_prop(bus, SERVICE, local ? session : BASE, local ? SESSION : MANAGER,
                 key, NULL, 'b', &b) < 0) return false;
    *out = b != 0;
    return true;
}

static bool setupPower(void) {
    void *lib = dlopen("libsystemd.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return false;
#define LOAD(f, sym) do { if (!((f) = dlsym(lib, "sd_bus_" sym))) return false; } while (0)
    LOAD(open_system,"open_system"); LOAD(call_method,"call_method");
    LOAD(read_msg,"message_read"); LOAD(unref_msg,"message_unref");
    LOAD(match,"match_signal"); LOAD(get_prop,"get_property_trivial");
    LOAD(process,"process"); LOAD(get_fd,"get_fd"); LOAD(set_timeout,"set_method_call_timeout");
#undef LOAD
    if (open_system(&bus) < 0 || set_timeout(bus, 1000000) < 0) return false;
    Message *reply = NULL;
    if (call_method(bus, SERVICE, BASE, MANAGER, "GetSessionByPID", NULL, &reply,
                    "u", (uint32_t)getpid()) < 0) {
        // GUI terminals launched under a user service may not belong to a session scope.
        const char *name = getenv("XDG_SESSION_ID");
        if (call_method(bus, SERVICE, BASE, MANAGER, "GetSession", NULL, &reply,
                        "s", name && *name ? name : "auto") < 0) return false;
    }
    const char *path = NULL;
    bool valid = read_msg(reply, "o", &path) > 0 && strlen(path) < sizeof session;
    if (valid) strcpy(session, path);
    unref_msg(reply);
    bool remote = false;
    if (!valid || !flag("Remote", true, &remote) || remote) return false;
    if (match(bus, NULL, SERVICE, BASE, MANAGER, "PrepareForSleep", powerMessage, NULL) < 0 ||
        match(bus, NULL, SERVICE, session, SESSION, "Lock", lockMessage, session) < 0 ||
        match(bus, NULL, SERVICE, session, SESSION, "Unlock", lockMessage, NULL) < 0)
        return false;
    return holdSleep();
}

static bool powerPoll(int timeout) {
    struct pollfd fd = { .fd = get_fd(bus), .events = POLLIN };
    if (fd.fd < 0 || (poll(&fd, 1, timeout) < 0 && errno != EINTR) ||
        (fd.revents & (POLLERR | POLLHUP | POLLNVAL))) unavailable = true;
    int result = 0;
    while (!unavailable && (result = process(bus, NULL)) > 0) {}
    if (result < 0 || unavailable) { unavailable = true; stopAgent(); return false; }
    if (asleep) {
        if (inhibitor >= 0) close(inhibitor);
        inhibitor = -1;
        return false;
    }
    bool locked, active, closed, preparing;
    if (!holdSleep() || !flag("PreparingForSleep", false, &preparing) ||
        !flag("LockedHint", true, &locked) || !flag("Active", true, &active) ||
        !flag("LidClosed", false, &closed)) {
        unavailable = true;
        stopAgent();
        return false;
    }
    if (sawLock && !locked) forcedLock = false;
    sawLock = locked;
    // Backstop for a suspend whose D-Bus signal was delayed until wake.
    struct timespec boot, mono;
    if (clock_gettime(CLOCK_BOOTTIME, &boot) || clock_gettime(CLOCK_MONOTONIC, &mono)) {
        unavailable = true; stopAgent(); return false;
    }
    int64_t gap = (boot.tv_sec - mono.tv_sec) * 1000000000LL + boot.tv_nsec - mono.tv_nsec;
    if (gap > lastGap + 100000000LL) stopAgent();
    lastGap = gap;
    if (locked || forcedLock || !active || closed || preparing) { stopAgent(); return false; }
    return true;
}
#endif
