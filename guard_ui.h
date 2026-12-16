#ifndef GUARD_UI_H
#define GUARD_UI_H
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CG_PROMPT "Continue where you left off."
#define CG_RETRY_HINT "Type send or q, then press Enter."
#define CG_QUESTION "Send \"" CG_PROMPT "\" to the saved session?"
// End synchronized drawing, leave alternate screen, cancel mouse/keyboard modes,
// reset scrolling margins, origin, wrapping and attributes, and show the cursor.
// ED 2 clears just the visible display. Never send ED 3 (erase scrollback).
#define CG_RESET "\030\033[?2026l\033[?1049l\033[?2026l" \
    "\033[?1000l\033[?1002l\033[?1003l\033[?1004l\033[?1006l\033[?1015l" \
    "\033[?2004l\033[>4;0m\033[?1l\033>\033[?6l\033[r\033[?7h\033[0m\033[?25h"
#define CG_CLEAR "\033[0m\033[H\033[2J\033[H"

static void cg_clear(void) {
    fputs(CG_CLEAR, stderr);
    fflush(stderr);
}

static void cg_exit_screen(const char *id) {
    cg_clear();
    fprintf(stderr, "  claude-guard --resume %s\n",id);
}

static void cg_pause(const char *id, bool ready, const char *hint) {
    bool color = !getenv("NO_COLOR");
    const char *title = color ? "\033[1;38;5;215m" : "";
    const char *key = color ? "\033[1m" : "";
    const char *end = color ? "\033[0m" : "";
    cg_clear();
    fprintf(stderr, "\n  %sClaude Code  ·  Paused%s\n  Session  %.8s\n\n", title, end, id);
    if (!ready) {
        // When Claude cannot resume yet, hint says what the guard waits for.
        fprintf(stderr, "  Claude stopped. %s\n", hint ? hint : "Waiting for unlock.");
    } else {
        fprintf(stderr, "  " CG_QUESTION "\n\n"
                        "  %sEnter%s         Review before sending\n"
                        "  %ssend + Enter%s  Send now\n"
                        "  %sq + Enter%s     Quit without sending\n",
                        key, end, key, end, key, end);
        if (hint) fprintf(stderr, "\n  %s\n", hint);
        fputs("\n  > ", stderr);
    }
    fflush(stderr);
}

typedef enum { CG_RETRY, CG_CONFIRM, CG_SEND, CG_QUIT } CGAction;
static CGAction cg_action(const char *s, size_t length) {
    if (length == 0) return CG_CONFIRM;
    if (length == 1 && s[0] == 'q') return CG_QUIT;
    if (length == 4 && !memcmp(s, "send", 4)) return CG_SEND;
    return CG_RETRY;
}
#endif
