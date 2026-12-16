#include "../guard_ui.h"
#include "../session.h"
#include <assert.h>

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
    puts("OK UUID, session hook and manual input");
}
