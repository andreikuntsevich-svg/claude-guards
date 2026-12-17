// Test-only replacement for logind, fed from the PTY test process.
static bool unavailable;
static bool setupPower(void) { return true; }
static bool powerPoll(int timeout) {
    static bool paused;
    const char *path = getenv("TEST_EVENT");
    if (timeout) poll(NULL, 0, timeout);
    FILE *source = path ? fopen(path, "r") : NULL;
    if (source) {
        char event[64] = {0};
        (void)fread(event, 1, sizeof event - 1, source);
        fclose(source);
        paused = !strcmp(event, "lock") || !strcmp(event, "close") ||
                 !strcmp(event, "sleep") || !strcmp(event, "display-off");
        if (!strcmp(event, "lost")) unavailable = true;
        stopAgent();
        unlink(path);
    }
    return !paused && !unavailable;
}
