#include "../guard_ui.h"
#include "../session.h"
#define CG_FAKE_UPLINKS
#include "../network.h"
#include <assert.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned char router[6] = {2, 0, 0x5e, 0, 0, 1};
static int uplinks = 1;
static bool resolved = true;
static int systemUplinks(CGUplink *out, int max) {
    for (int i = 0; i < uplinks && i < max; ++i) {
        memset(&out[i], 0, sizeof out[i]);
        snprintf(out[i].name, sizeof out[i].name, "en%d", i);
        memcpy(out[i].mac, router, 6);
        out[i].known = resolved;
    }
    return uplinks;
}

static void list(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    assert(f);
    fputs(text, f);
    fclose(f);
}

static void network(void) {
    unsigned char mac[6];
    assert(cg_mac("04:f4:1c:52:43:40", mac) && mac[0] == 4 && mac[5] == 0x40);
    assert(cg_mac("4:F4:1C:52:43:40", mac) && cg_mac("04-f4-1c-52-43-40", mac));
    assert(!cg_mac("04:f4:1c:52:43", mac) && !cg_mac("04:f4:1c:52:43:40:00", mac));
    assert(!cg_mac("040:f4:1c:52:43:40", mac) && !cg_mac("office", mac));
    char home[] = "/tmp/claude-guard-test.XXXXXX", folder[96], path[128];
    assert(mkdtemp(home) && !setenv("HOME", home, 1));
    snprintf(folder, sizeof folder, "%s/.config", home);
    assert(!mkdir(folder, 0700));
    snprintf(folder, sizeof folder, "%s/.config/claude-guard", home);
    assert(!mkdir(folder, 0700));
    snprintf(path, sizeof path, "%s/networks", folder);
    assert(!cg_network(true));                      // no list: the rule is off
    uplinks = 0;
    assert(!cg_network(true));
    list(path, "# office\n02:00:5e:00:00:01  Office Wi-Fi\n");
    assert(!strcmp(cg_network(true), "no network"));
    uplinks = 2;
    assert(!cg_network(true));
    router[5] = 2;
    assert(!cg_network(false));                     // reused for a second
    assert(!strcmp(cg_network(true), "not on the corporate network"));
    list(path, "\xEF\xBB\xBF" "02-00-5E-00-00-02\r\n02:00:5e:00:00:01 # second floor\r\n");
    assert(!cg_network(true));
    resolved = false;
    assert(!strcmp(cg_network(true), "router address unavailable"));
    resolved = true;
    const char *bad[] = {"", "# only a note\n", "02:00:5e:00:00:02 office\nhome\n"};
    for (int i = 0; i < 3; ++i) {
        list(path, bad[i]);
        assert(!strcmp(cg_network(true), "router list invalid"));
    }
    unlink(path);
    rmdir(folder);
    snprintf(folder, sizeof folder, "%s/.config", home);
    rmdir(folder);
    rmdir(home);
}

#define SAMPLE "01234567-89ab-cdef-0123-456789abcdef"

static void parse(const char *data, bool ok) {
    FILE *f = tmpfile();
    assert(f);
    fputs(data, f);
    rewind(f);
    char id[37];
    assert(cg_hook_id(f, id) == ok);
    if (ok) assert(!strcmp(id, SAMPLE));
    fclose(f);
}
int main(void) {
    assert(!cg_uuid(NULL) && !cg_uuid("--help") && !cg_uuid(SAMPLE "1"));
    assert(cg_uuid(SAMPLE));
    assert(cg_action("send", 4) == CG_SEND && cg_action("q", 1) == CG_QUIT);
    assert(cg_action("", 0) == CG_CONFIRM && cg_action("send ", 5) == CG_RETRY);
    assert(cg_action("send\0", 5) == CG_RETRY);
    parse("{\"session_id\":\"" SAMPLE "\"}", true);
    parse("{\"nested\":{\"session_id\":\"11111111-2222-3333-4444-555555555555\"},"
          "\"cwd\":\"C:\\\\Test Files\",\"session_id\" : \"" SAMPLE "\"}", true);
    parse("{\"session_id\":\"../../tmp\"}", false);
    parse("{\"nested\":{\"session_id\":\"" SAMPLE "\"}}", false);
    parse("{\"session_id\":null}", false);
    FILE *f = tmpfile();
    assert(f);
    fputs(SAMPLE, f);
    rewind(f);
    char id[37];
    assert(cg_load(f, id) && !strcmp(id, SAMPLE));
    assert(cg_settings(tmpfile(), "C:\\Program Files\\Claude Guard\\guard.exe", SAMPLE));
    if (getenv("GUARD_PREVIEW")) cg_pause(id, true, NULL);
    if (getenv("GUARD_EXIT_PREVIEW")) cg_exit_screen(id);
    network();
    puts("OK UUID, session hook, manual input and router list");
}
