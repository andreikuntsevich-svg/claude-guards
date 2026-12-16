#ifndef GUARD_SESSION_H
#define GUARD_SESSION_H
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The Linux and Windows launchers pass an opaque UUID to the hook, not a path.
static bool cg_uuid(const char *id) {
    if (!id || strlen(id) != 36) return false;
    for (int i = 0; i < 36; ++i) {
        bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? id[i] != '-' : !isxdigit((unsigned char)id[i])) return false;
    }
    return true;
}

static bool cg_load(FILE *file, char id[37]) {
    if (!file) return false;
    char data[38] = {0};
    size_t n = fread(data, 1, 37, file);
    fclose(file);
    if (n != 36 || !cg_uuid(data)) return false;
    memcpy(id, data, 37);
    return true;
}

// The only field we consume is a top-level literal UUID in a SessionStart
// object. Skip quoted/escaped text and nested values. Never store hook input.
static bool cg_hook_id(FILE *input, char id[37]) {
    char field[64];
    int depth = 0, c;
    bool wantID = false;
    while ((c = fgetc(input)) != EOF) {
        if (isspace((unsigned char)c)) continue;
        if (c == '{' || c == '[') { ++depth; continue; }
        if (c == '}' || c == ']') { if (--depth < 1) return false; continue; }
        if (c != '"') continue;
        bool plain = true;
        size_t used = 0;
        while ((c = fgetc(input)) != EOF && c != '"') {
            if (c == '\\') { plain = false; if (fgetc(input) == EOF) return false; }
            else if (c < 32 || used >= sizeof(field)-1) plain = false;
            else field[used++] = (char)c;
        }
        if (c == EOF) return false;
        field[used] = 0;
        if (depth != 1 || !plain) continue;
        if (wantID) {
            if (!cg_uuid(field)) return false;
            memcpy(id, field, 37);
            // Drain the pipe so the sending CLI never gets a broken pipe.
            while (fgetc(input) != EOF) {}
            return true;
        }
        if (!strcmp(field, "session_id")) {
            do { c = fgetc(input); } while (c != EOF && isspace((unsigned char)c));
            if (c == ':') wantID = true;
            else if (c != EOF) ungetc(c, input);
        }
    }
    return false;
}

static bool cg_settings(FILE *out, const char *binary, const char *token) {
    if (!out) return false;
    fputs("{\"hooks\":{\"SessionStart\":[{\"hooks\":[{\"type\":\"command\",\"command\":\"", out);
    for (const unsigned char *p = (const unsigned char *)binary; *p; ++p) {
        if (*p < 32) { fclose(out); return false; }
        if (*p == '"' || *p == '\\') fputc('\\', out);
        fputc(*p, out);
    }
    fprintf(out, "\",\"args\":[\"--record\",\"%s\"]}]}]}}", token);
    bool ok = !ferror(out);
    return fclose(out) == 0 && ok;
}
#endif
