/* See linkutil.h. */
#include "linkutil.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Header prefixes, upper case, compared on the short form the meter takes
 * (long forms start with the short ones). Order doesn't matter. */
static const char *const allow[] = {
    "CONF", "FUNC", "RANGE", "AUTO", "RATE", "CALC", "MEAS",
    "SYST:SETT", "SYST:KEY", "SYST:BEEP", "SYST:DATE", "SYST:TIME", "SYST:REM", "SYST:LOC",
    "SYST:STAT", "SYST:ERR", "TEMP", "CONT:THRE", "LOG", "*IDN?", "*CLS", "CAL:FACT:LIST?",
    "CALIBRATION:FACTORY:LIST?", "INT:REC?", "INTERNAL:RECORD?",
    "SYSTEM:SETT", "SYSTEM:KEY", "SYSTEM:BEEP", "SYSTEM:DATE", "SYSTEM:TIME", "SYSTEM:REM",
    "SYSTEM:LOC", "SYSTEM:STAT", "SYSTEM:ERR",
    "CONFIGURE", "FUNCTION", "MEASURE", "CALCULATE", "TEMPERATURE", "CONTINUITY:THRESHOLD",
    "SAVE",                                      /* saved readings (0.2.0) */
};
/* Never, even if an allowed prefix would take it. */
static const char *const deny[] = {
    "SYST:LINK", "SYSTEM:LINK", "SYST:TERM", "SYSTEM:TERM", "DOWNLOAD", "VERSION",
    "INT:START", "INTERNAL:START", "MODEL", "PRO", "DIAG", "HYREG", "KEYRANDOM", "CAL:USER",
    "CALIBRATION:USER", "JPG", "BMP", "TXT", "WTXT",
};

static bool starts(const char *s, const char *p)
{
    for (; *p; s++, p++) if (toupper((unsigned char)*s) != *p) return false;
    return true;
}

static bool part_ok(const char *s, size_t n)
{
    char b[64];
    while (n && isspace((unsigned char)*s)) { s++; n--; }
    if (*s == ':') { s++; if (n) n--; }
    if (!n) return false;
    size_t k = 0;
    for (; k < n && k < sizeof b - 1 && !isspace((unsigned char)s[k]); k++) b[k] = s[k];
    b[k] = 0;                                    /* the header only */
    for (size_t i = 0; i < sizeof deny / sizeof deny[0]; i++) if (starts(b, deny[i])) return false;
    for (size_t i = 0; i < sizeof allow / sizeof allow[0]; i++) if (starts(b, allow[i])) return true;
    return false;
}

bool lu_allowed(const char *scpi)
{
    if (!scpi || !*scpi) return false;
    const char *start = scpi;
    bool q = false;
    for (const char *p = scpi; ; p++) {
        if ((unsigned char)*p >= 0x80 || (*p && *p < 0x20)) return false;   /* text only */
        if (*p == '"') q = !q;
        if (*p == 0 || (*p == ';' && !q)) {
            if (!part_ok(start, (size_t)(p - start))) return false;
            if (!*p) break;
            start = p + 1;
        }
    }
    return true;
}

size_t lu_json_esc(char *out, size_t cap, const char *s)
{
    size_t n = 0;
    if (!cap) return 0;
    for (; *s; s++) {
        char e[8];
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { e[0] = '\\'; e[1] = (char)c; e[2] = 0; }
        else if (c == '\n') strcpy(e, "\\n");
        else if (c == '\r') strcpy(e, "\\r");
        else if (c == '\t') strcpy(e, "\\t");
        else if (c < 0x20) snprintf(e, sizeof e, "\\u%04x", c);
        else { e[0] = (char)c; e[1] = 0; }
        size_t k = strlen(e);
        if (n + k >= cap) break;
        memcpy(out + n, e, k);
        n += k;
    }
    out[n] = 0;
    return n;
}

/* The value after "key": in a flat object, or NULL. */
static const char *value_of(const char *j, const char *key)
{
    size_t kl = strlen(key);
    for (const char *p = j; (p = strchr(p, '"')); p++) {
        if (!strncmp(p + 1, key, kl) && p[1 + kl] == '"') {
            const char *v = p + 2 + kl;
            while (isspace((unsigned char)*v)) v++;
            if (*v != ':') continue;
            v++;
            while (isspace((unsigned char)*v)) v++;
            return v;
        }
        /* skip this string, escapes included */
        for (p++; *p && *p != '"'; p++) if (*p == '\\' && p[1]) p++;
        if (!*p) return NULL;
    }
    return NULL;
}

bool lu_json_str(const char *j, const char *key, char *out, size_t cap)
{
    const char *v = value_of(j, key);
    if (!v || *v != '"' || !cap) return false;
    size_t n = 0;
    for (v++; *v && *v != '"'; v++) {
        char c = *v;
        if (c == '\\') {
            v++;
            if (!*v) return false;
            c = *v == 'n' ? '\n' : *v == 'r' ? '\r' : *v == 't' ? '\t' : *v;
        }
        if (n + 1 < cap) out[n++] = c;
    }
    if (*v != '"') return false;
    out[n] = 0;
    return true;
}

bool lu_json_int(const char *j, const char *key, long *v)
{
    const char *p = value_of(j, key);
    if (!p || !(*p == '-' || isdigit((unsigned char)*p))) return false;
    *v = strtol(p, NULL, 10);
    return true;
}

bool lu_state_get(const char *st, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key);
    for (const char *p = st; p && *p; ) {
        const char *e = strchr(p, ';');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len > kl && !strncmp(p, key, kl) && p[kl] == '=') {
            size_t vl = len - kl - 1;
            if (vl >= cap) vl = cap - 1;
            memcpy(out, p + kl + 1, vl);
            out[vl] = 0;
            return true;
        }
        p = e ? e + 1 : NULL;
    }
    return false;
}

long lu_state_int(const char *st, const char *key, long dflt)
{
    char v[24];
    return lu_state_get(st, key, v, sizeof v) ? strtol(v, NULL, 10) : dflt;
}

void lu_lines_init(lu_lines_t *l) { l->n = 0; l->over = false; }

void lu_lines_feed(lu_lines_t *l, const uint8_t *b, size_t n,
                   void (*line)(void *ctx, const char *s), void *ctx)
{
    for (size_t i = 0; i < n; i++) {
        char c = (char)b[i];
        if (c == '\r' || c == '\n') {
            if (!l->over && l->n) { l->b[l->n] = 0; line(ctx, l->b); }
            l->n = 0;
            l->over = false;
        } else if (l->n < LU_LINE_MAX) {
            l->b[l->n++] = c;
        } else {
            l->over = true;                      /* too long: drop it, up to its end */
        }
    }
}

bool lu_esp_app_image(const uint8_t *b, size_t n)
{
    return n >= 36 && b[0] == 0xE9 && b[32] == 0x32 && b[33] == 0x54 && b[34] == 0xCD && b[35] == 0xAB;
}

bool lu_reclaim_due(uint32_t now, uint32_t last_record, uint32_t last_claim)
{
    return now - last_record > LU_RECLAIM_MS && now - last_claim > LU_RECLAIM_MS;
}

int lu_txq_clamp(int qdbm)
{
    return qdbm < LU_TXQ_MIN ? LU_TXQ_MIN : qdbm > LU_TXQ_MAX ? LU_TXQ_MAX : qdbm;
}

void lu_trial_start(lu_trial_t *t, int qdbm, int n)
{
    t->qdbm = lu_txq_clamp(qdbm);
    t->n = n < 1 ? 1 : n > LU_TRIAL_MAX ? LU_TRIAL_MAX : n;
    t->i = 0;
    t->active = true;
}

int lu_trial_next(lu_trial_t *t)
{
    if (!t->active) return -1;
    if (t->i >= t->n) { t->active = false; return -1; }
    t->i++;
    return t->qdbm;
}
