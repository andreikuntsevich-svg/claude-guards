// Test-only replacement for logind, fed from the PTY test process.
static bool unavailable, otherNetwork;
// One Wi-Fi link. Its router is 02:00:5e:00:00:01, or 02:00:5e:00:00:02 after offnet.
static int systemUplinks(CGUplink *out, int max) {
    if (max < 1) return 0;
    memset(out, 0, sizeof *out);
    snprintf(out->name, sizeof out->name, "wlan0");
    snprintf(out->gateway, sizeof out->gateway, "192.0.2.1");
    memcpy(out->mac, otherNetwork ? "\x02\x00\x5e\x00\x00\x02" : "\x02\x00\x5e\x00\x00\x01", 6);
    out->known = true;
    return 1;
}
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
        // A network change is not a logind event. The guard must find it on its own.
        if (!strcmp(event, "offnet") || !strcmp(event, "onnet")) {
            otherNetwork = !strcmp(event, "offnet");
            unlink(path);
            return !paused && !unavailable;
        }
        paused = !strcmp(event, "lock") || !strcmp(event, "close") ||
                 !strcmp(event, "sleep") || !strcmp(event, "display-off");
        if (!strcmp(event, "lost")) unavailable = true;
        stopAgent();
        unlink(path);
    }
    return !paused && !unavailable;
}
