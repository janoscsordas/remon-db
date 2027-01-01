// Native database driver for remon-db: libsqlite3, libpq and the keyring behind a few calls.
//
// Every request runs on its own worker thread, so the UI thread only submits, polls and copies.
// A session runs one request at a time. Requests and results are flat little-endian buffers
// (src/wire.blood is the other end of the format).
//
// Request:  u32 max_rows | u32 flags | u32 n | n * { str sql | i64 expect | u32 np | np * { u8 tag | str } }
// Result:   u8 ok | u8 in_tx | i64 err_at | u32 error_offset | i64 micros | u32 nsets |
//           nsets * { i64 affected | u8 has_rows | u8 truncated | u32 ncols | ncols * str |
//                     u32 nrows | nrows * ncols * { u8 tag | str } } | str error
// where str is u32 length + UTF-8 bytes.

#define _GNU_SOURCE
#define __STDC_WANT_LIB_EXT1__ 1 // memset_s on macOS
#include <dlfcn.h>
#include <fcntl.h>
#include <libpq-fe.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#endif

enum { KIND_SQLITE = 0, KIND_SQLITE_CREATE = 1, KIND_POSTGRES = 2, KIND_FORGET = 3, KIND_MASK = 15 };
// Added to the kind. The keyring flags need an account.
enum { OPEN_READ_ONLY = 16, OPEN_LOOKUP = 32, OPEN_REMEMBER = 64, OPEN_DROP = 128 };
enum { TAG_NULL = 0, TAG_INT = 1, TAG_REAL = 2, TAG_TEXT = 3, TAG_BLOB = 4 };
enum { FLAG_ATOMIC = 1 };
#define MAX_RESULT_BYTES (512u * 1024u * 1024u)

typedef struct { uint8_t *p; size_t len, cap; bool failed; } Buf;

typedef struct {
    pthread_mutex_t mu;
    bool running, done, abandoned;
    volatile bool cancelled;
    uint32_t kind, flags;
    char *target, *password, *account;
    uint8_t *req;
    size_t req_len;
    Buf out;
    sqlite3 *lite;
    PGconn *pg;
    PGcancel *pg_cancel;
} Session;

static void put(Buf *b, const void *src, size_t n) {
    if (b->failed) return;
    if (b->len + n > MAX_RESULT_BYTES) { b->failed = true; return; }
    if (b->len + n > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (cap < b->len + n) cap *= 2;
        uint8_t *p = realloc(b->p, cap);
        if (!p) { b->failed = true; return; }
        b->p = p;
        b->cap = cap;
    }
    if (n) memcpy(b->p + b->len, src, n);
    b->len += n;
}
static void put_u8(Buf *b, uint8_t v) { put(b, &v, 1); }
static void put_u32(Buf *b, uint32_t v) { put(b, &v, 4); }
static void put_i64(Buf *b, int64_t v) { put(b, &v, 8); }
static void patch(Buf *b, size_t at, const void *src, size_t n) {
    if (!b->failed) memcpy(b->p + at, src, n);
}

// Length of the valid UTF-8 sequence at s, or 0.
static size_t utf8_len(const uint8_t *s, size_t n) {
    uint8_t c = s[0];
    if (c < 0x80) return 1;
    size_t k = c >= 0xC2 && c <= 0xDF ? 2 : (c & 0xF0) == 0xE0 ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
    if (!k || k > n) return 0;
    for (size_t i = 1; i < k; i++) if ((s[i] & 0xC0) != 0x80) return 0;
    if ((c == 0xE0 && s[1] < 0xA0) || (c == 0xED && s[1] > 0x9F) ||
        (c == 0xF0 && s[1] < 0x90) || (c == 0xF4 && s[1] > 0x8F)) return 0;
    return k;
}

// The UI only holds valid UTF-8, and SQLite does not enforce it.
static void put_str(Buf *b, const char *str, size_t n) {
    const uint8_t *s = (const uint8_t *)str;
    size_t at = b->len;
    put_u32(b, 0);
    size_t from = 0, i = 0;
    while (i < n) {
        size_t k = utf8_len(s + i, n - i);
        if (k) { i += k; continue; }
        put(b, s + from, i - from);
        put(b, "\xEF\xBF\xBD", 3);
        from = ++i;
    }
    put(b, s + from, n - from);
    uint32_t len = (uint32_t)(b->len - at - 4);
    patch(b, at, &len, 4);
}

typedef struct { const uint8_t *p; size_t len, at; bool bad; } Rd;
static void rd(Rd *r, void *dst, size_t n) {
    if (r->bad || r->len - r->at < n) { r->bad = true; memset(dst, 0, n); return; }
    memcpy(dst, r->p + r->at, n);
    r->at += n;
}
static uint8_t rd_u8(Rd *r) { uint8_t v; rd(r, &v, 1); return v; }
static uint32_t rd_u32(Rd *r) { uint32_t v; rd(r, &v, 4); return v; }
static int64_t rd_i64(Rd *r) { int64_t v; rd(r, &v, 8); return v; }
// Owned, NUL-terminated.
static char *rd_str(Rd *r, uint32_t *len) {
    uint32_t n = rd_u32(r);
    if (r->bad || r->len - r->at < n) { r->bad = true; n = 0; }
    char *s = malloc((size_t)n + 1);
    if (!s) { r->bad = true; *len = 0; return NULL; }
    memcpy(s, r->p + r->at, n);
    s[n] = 0;
    r->at += n;
    *len = n;
    return s;
}

typedef struct { uint8_t tag; char *s; uint32_t len; } Param;
typedef struct { bool failed; char msg[2048]; int64_t at; } Fail;

static void fail_with(Fail *f, const char *msg) {
    if (f->failed) return;
    f->failed = true;
    snprintf(f->msg, sizeof f->msg, "%s", msg ? msg : "unknown error");
    size_t n = strlen(f->msg);
    while (n && (f->msg[n - 1] == '\n' || f->msg[n - 1] == ' ')) f->msg[--n] = 0;
}

typedef struct { size_t affected_at, trunc_at, rows_at; uint32_t rows; } Set;
static Set set_begin(Buf *b, bool has_rows) {
    Set s = {0};
    s.affected_at = b->len;
    put_i64(b, 0);
    put_u8(b, has_rows);
    s.trunc_at = b->len;
    put_u8(b, 0);
    return s;
}
static void set_end(Buf *b, Set *s, int64_t affected, bool truncated) {
    uint8_t t = truncated;
    patch(b, s->affected_at, &affected, 8);
    patch(b, s->trunc_at, &t, 1);
    patch(b, s->rows_at, &s->rows, 4);
}

static void put_hex(Buf *b, const uint8_t *p, size_t n) {
    static const char d[] = "0123456789abcdef";
    put_u32(b, (uint32_t)(2 + n * 2));
    put(b, "\\x", 2);
    for (size_t i = 0; i < n && !b->failed; i++) {
        char h[2] = { d[p[i] >> 4], d[p[i] & 15] };
        put(b, h, 2);
    }
}
static int nibble(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// ---- SQLite ----------------------------------------------------------------------------------

static int lite_bind(sqlite3_stmt *st, int i, const Param *p) {
    switch (p->tag) {
    case TAG_NULL: return sqlite3_bind_null(st, i);
    case TAG_INT: return sqlite3_bind_int64(st, i, strtoll(p->s, NULL, 10));
    case TAG_REAL: return sqlite3_bind_double(st, i, strtod(p->s, NULL));
    case TAG_BLOB: {
        size_t n = p->len >= 2 ? (p->len - 2) / 2 : 0;
        uint8_t *raw = malloc(n + 1);
        if (!raw) return SQLITE_NOMEM;
        for (size_t k = 0; k < n; k++) {
            int hi = nibble(p->s[2 + 2 * k]), lo = nibble(p->s[3 + 2 * k]);
            if (hi < 0 || lo < 0) { free(raw); return SQLITE_MISMATCH; }
            raw[k] = (uint8_t)(hi << 4 | lo);
        }
        return sqlite3_bind_blob64(st, i, raw, n, free);
    }
    default: return sqlite3_bind_text(st, i, p->s, (int)p->len, SQLITE_TRANSIENT);
    }
}

static void lite_row(Buf *b, sqlite3_stmt *st, int ncols) {
    for (int c = 0; c < ncols; c++) {
        int t = sqlite3_column_type(st, c);
        if (t == SQLITE_NULL) { put_u8(b, TAG_NULL); put_u32(b, 0); continue; }
        if (t == SQLITE_BLOB) {
            const uint8_t *p = sqlite3_column_blob(st, c);
            put_u8(b, TAG_BLOB);
            put_hex(b, p, (size_t)sqlite3_column_bytes(st, c));
            continue;
        }
        put_u8(b, t == SQLITE_INTEGER ? TAG_INT : t == SQLITE_FLOAT ? TAG_REAL : TAG_TEXT);
        const char *s = (const char *)sqlite3_column_text(st, c);
        put_str(b, s ? s : "", s ? (size_t)sqlite3_column_bytes(st, c) : 0);
    }
}

// Runs every statement in sql, one result set each.
static int64_t lite_run(Session *s, const char *sql, uint32_t len, const Param *ps, uint32_t np,
                        uint32_t max_rows, uint32_t *nsets, Fail *f) {
    const char *at = sql, *end = sql + len;
    int64_t affected = 0;
    while (at < end && !f->failed) {
        if (s->cancelled) { fail_with(f, "Query cancelled"); break; }
        sqlite3_stmt *st = NULL;
        const char *tail = NULL;
        int rc = sqlite3_prepare_v2(s->lite, at, (int)(end - at), &st, &tail);
        if (rc != SQLITE_OK) {
            fail_with(f, sqlite3_errmsg(s->lite));
            int off = sqlite3_error_offset(s->lite);
            f->at = (at - sql) + (off > 0 ? off : 0);
            break;
        }
        if (!st) { // comment or whitespace
            if (!tail || tail <= at) break;
            at = tail;
            continue;
        }
        int want = sqlite3_bind_parameter_count(st);
        if ((uint32_t)want != np) {
            fail_with(f, np ? "Wrong number of parameters" : "Query parameters (?, :name) are not supported here");
            f->at = at - sql;
        }
        for (uint32_t i = 0; i < np && !f->failed; i++)
            if (lite_bind(st, (int)i + 1, &ps[i]) != SQLITE_OK) fail_with(f, sqlite3_errmsg(s->lite));
        if (f->failed) { sqlite3_finalize(st); break; }

        int ncols = sqlite3_column_count(st);
        int64_t before = sqlite3_total_changes64(s->lite);
        size_t rewind = s->out.len;
        Set set = set_begin(&s->out, ncols > 0);
        put_u32(&s->out, (uint32_t)ncols);
        for (int c = 0; c < ncols; c++) {
            const char *n = sqlite3_column_name(st, c);
            put_str(&s->out, n ? n : "", n ? strlen(n) : 0);
        }
        set.rows_at = s->out.len;
        put_u32(&s->out, 0);
        bool truncated = false;
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            if (set.rows >= max_rows) { truncated = true; rc = SQLITE_DONE; break; }
            lite_row(&s->out, st, ncols);
            set.rows++;
            if (s->out.failed) break;
        }
        if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
            fail_with(f, s->cancelled ? "Query cancelled" : sqlite3_errmsg(s->lite));
            f->at = at - sql;
            s->out.len = rewind;
            sqlite3_finalize(st);
            break;
        }
        // changes() keeps its old value across statements that write no rows.
        affected = sqlite3_total_changes64(s->lite) != before ? sqlite3_changes64(s->lite) : 0;
        rc = sqlite3_finalize(st);
        if (rc != SQLITE_OK && !truncated) { fail_with(f, sqlite3_errmsg(s->lite)); s->out.len = rewind; break; }
        set_end(&s->out, &set, affected, truncated);
        (*nsets)++;
        if (!tail || tail <= at) break;
        at = tail;
    }
    return affected;
}

// ---- PostgreSQL ------------------------------------------------------------------------------

static uint8_t pg_tag(Oid t) {
    switch (t) {
    case 20: case 21: case 23: case 26: return TAG_INT;
    case 700: case 701: case 1700: return TAG_REAL;
    case 17: return TAG_BLOB;
    default: return TAG_TEXT;
    }
}

// PostgreSQL counts characters from 1; the editor wants a byte offset.
static int64_t pg_byte_offset(const char *sql, const char *pos) {
    long want = pos ? strtol(pos, NULL, 10) : 0;
    if (want <= 0) return -1;
    const char *p = sql;
    for (long i = 1; i < want && *p; i++) { p++; while ((*p & 0xC0) == 0x80) p++; }
    return p - sql;
}

static int64_t pg_run(Session *s, const char *sql, const Param *ps, uint32_t np,
                      uint32_t max_rows, uint32_t *nsets, Fail *f) {
    int sent;
    if (np) {
        const char **vals = calloc(np, sizeof *vals);
        if (!vals) { fail_with(f, "Out of memory"); return 0; }
        for (uint32_t i = 0; i < np; i++) vals[i] = ps[i].tag == TAG_NULL ? NULL : ps[i].s;
        sent = PQsendQueryParams(s->pg, sql, (int)np, NULL, vals, NULL, NULL, 0);
        free(vals);
    } else {
        sent = PQsendQuery(s->pg, sql);
    }
    if (!sent) { fail_with(f, PQerrorMessage(s->pg)); return 0; }
    PQsetSingleRowMode(s->pg);

    int64_t affected = 0;
    bool open = false, truncated = false;
    size_t rewind = s->out.len;
    Set set = {0};
    PGresult *r;
    while ((r = PQgetResult(s->pg))) {
        ExecStatusType st = PQresultStatus(r);
        bool rows = st == PGRES_SINGLE_TUPLE || st == PGRES_TUPLES_OK;
        if (f->failed) { PQclear(r); continue; } // drain
        if (rows || st == PGRES_COMMAND_OK) {
            int ncols = PQnfields(r);
            if (!open) {
                rewind = s->out.len;
                set = set_begin(&s->out, rows);
                put_u32(&s->out, (uint32_t)ncols);
                for (int c = 0; c < ncols; c++) put_str(&s->out, PQfname(r, c), strlen(PQfname(r, c)));
                set.rows_at = s->out.len;
                put_u32(&s->out, 0);
                open = true;
                truncated = false;
            }
            for (int i = 0; i < PQntuples(r); i++) {
                if (set.rows >= max_rows || s->out.failed) { truncated = true; break; }
                for (int c = 0; c < ncols; c++) {
                    if (PQgetisnull(r, i, c)) { put_u8(&s->out, TAG_NULL); put_u32(&s->out, 0); continue; }
                    put_u8(&s->out, pg_tag(PQftype(r, c)));
                    put_str(&s->out, PQgetvalue(r, i, c), (size_t)PQgetlength(r, i, c));
                }
                set.rows++;
            }
            if (st != PGRES_SINGLE_TUPLE) {
                const char *n = PQcmdTuples(r);
                const char *cmd = PQcmdStatus(r);
                affected = strncmp(cmd, "SELECT", 6) && strncmp(cmd, "FETCH", 5) && *n ? strtoll(n, NULL, 10) : 0;
                set_end(&s->out, &set, affected, truncated);
                (*nsets)++;
                open = false;
            }
        } else if (st == PGRES_COPY_IN || st == PGRES_COPY_OUT || st == PGRES_COPY_BOTH) {
            fail_with(f, "COPY FROM STDIN / TO STDOUT is not supported");
            PQclear(r);
            // The only way out of COPY without a peer is to drop the connection.
            PQfreeCancel(s->pg_cancel);
            s->pg_cancel = NULL;
            PQreset(s->pg);
            s->pg_cancel = PQgetCancel(s->pg);
            if (open) s->out.len = rewind;
            return 0;
        } else if (st != PGRES_EMPTY_QUERY) {
            const char *msg = PQresultErrorField(r, PG_DIAG_MESSAGE_PRIMARY);
            const char *detail = PQresultErrorField(r, PG_DIAG_MESSAGE_DETAIL);
            const char *hint = PQresultErrorField(r, PG_DIAG_MESSAGE_HINT);
            char text[2048];
            snprintf(text, sizeof text, "%s%s%s%s%s", msg ? msg : PQerrorMessage(s->pg),
                     detail ? "\n" : "", detail ? detail : "", hint ? "\nHint: " : "", hint ? hint : "");
            fail_with(f, text);
            f->at = pg_byte_offset(sql, PQresultErrorField(r, PG_DIAG_STATEMENT_POSITION));
            if (open) s->out.len = rewind;
            open = false;
        }
        PQclear(r);
    }
    return affected;
}

// ---- Passwords -------------------------------------------------------------------------------
//
#ifdef __APPLE__

// The Keychain. These calls can wait for the person to allow them, so only a worker makes them.
static CFMutableDictionaryRef keychain_item(const char *account) {
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFStringRef name = CFStringCreateWithCString(NULL, account, kCFStringEncodingUTF8);
    if (q && name) {
        CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
        CFDictionarySetValue(q, kSecAttrService, CFSTR("remon-db"));
        CFDictionarySetValue(q, kSecAttrAccount, name);
    } else if (q) { CFRelease(q); q = NULL; }
    if (name) CFRelease(name);
    return q;
}

static void keychain_error(OSStatus rc, char *note, size_t cap) {
    char why[200] = "unknown error";
    CFStringRef text = SecCopyErrorMessageString(rc, NULL);
    if (text) { CFStringGetCString(text, why, sizeof why, kCFStringEncodingUTF8); CFRelease(text); }
    snprintf(note, cap, "The Keychain is not available: %s", why);
}

// The password kept for the account, or NULL with the reason in `note`.
static char *keyring_find(const char *account, char *note, size_t cap) {
    CFMutableDictionaryRef q = keychain_item(account);
    if (!q) { keychain_error(errSecParam, note, cap); return NULL; }
    CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
    CFTypeRef got = NULL;
    OSStatus rc = SecItemCopyMatching(q, &got);
    CFRelease(q);
    char *out = NULL;
    if (rc == errSecSuccess && got) {
        size_t n = (size_t)CFDataGetLength(got);
        out = malloc(n + 1);
        if (out) { memcpy(out, CFDataGetBytePtr(got), n); out[n] = 0; }
    } else if (rc == errSecItemNotFound) snprintf(note, cap, "The system keyring has no password for this connection.");
    else keychain_error(rc, note, cap);
    if (got) CFRelease(got);
    return out;
}

static void keyring_keep(const char *account, const char *password, char *note, size_t cap) {
    CFMutableDictionaryRef q = keychain_item(account);
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)password, (CFIndex)strlen(password));
    OSStatus rc = errSecParam;
    if (q && data) {
        const void *key = kSecValueData, *value = data;
        CFDictionaryRef change = CFDictionaryCreate(NULL, &key, &value, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        rc = change ? SecItemUpdate(q, change) : errSecAllocate;
        if (change) CFRelease(change);
        if (rc == errSecItemNotFound) {
            CFDictionarySetValue(q, kSecValueData, data);
            rc = SecItemAdd(q, NULL);
        }
    }
    if (rc != errSecSuccess) keychain_error(rc, note, cap);
    if (data) CFRelease(data);
    if (q) CFRelease(q);
}

static void keyring_drop(const char *account, char *note, size_t cap) {
    CFMutableDictionaryRef q = keychain_item(account);
    OSStatus rc = q ? SecItemDelete(q) : errSecParam;
    if (rc != errSecSuccess && rc != errSecItemNotFound) keychain_error(rc, note, cap);
    if (q) CFRelease(q);
}

#else

// The system keyring through libsecret, which is loaded on first use so that remon also starts
// without it. These calls can wait for the person to unlock the keyring, so only a worker makes them.

typedef struct { uint32_t domain; int code; char *message; } GErr;
typedef struct { const char *name; int type; } SecretAttr;
// SecretSchema of libsecret-1, whose layout is part of its stable interface.
typedef struct { const char *name; int flags; SecretAttr attributes[32]; int reserved; void *more[7]; } SecretSchema_;

static const SecretSchema_ remon_schema = { .name = "remon-db.password", .attributes = { { "account", 0 } } };

static struct {
    char *(*lookup)(const void *, void *, GErr **, ...);
    int (*store)(const void *, const char *, const char *, const char *, void *, GErr **, ...);
    int (*clear)(const void *, void *, GErr **, ...);
    void (*release)(char *);
    void (*free_error)(GErr *);
    bool ready;
} secret;
static pthread_once_t secret_once = PTHREAD_ONCE_INIT;

static void secret_load(void) {
    void *h = dlopen("libsecret-1.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!h) return;
    *(void **)&secret.lookup = dlsym(h, "secret_password_lookup_sync");
    *(void **)&secret.store = dlsym(h, "secret_password_store_sync");
    *(void **)&secret.clear = dlsym(h, "secret_password_clear_sync");
    *(void **)&secret.release = dlsym(h, "secret_password_free");
    *(void **)&secret.free_error = dlsym(h, "g_error_free"); // libsecret brings GLib with it
    secret.ready = secret.lookup && secret.store && secret.clear && secret.release && secret.free_error;
}

static bool keyring_ready(char *note, size_t cap) {
    pthread_once(&secret_once, secret_load);
    if (!secret.ready) snprintf(note, cap, "The system keyring is not available: libsecret is not installed.");
    return secret.ready;
}

static void keyring_error(GErr *e, char *note, size_t cap) {
    snprintf(note, cap, "The system keyring is not available: %s", e->message ? e->message : "unknown error");
    secret.free_error(e);
}

// The password kept for the account, or NULL with the reason in `note`.
static char *keyring_find(const char *account, char *note, size_t cap) {
    if (!keyring_ready(note, cap)) return NULL;
    GErr *e = NULL;
    char *got = secret.lookup(&remon_schema, NULL, &e, "account", account, NULL);
    if (e) keyring_error(e, note, cap);
    else if (!got) snprintf(note, cap, "The system keyring has no password for this connection.");
    char *out = got ? strdup(got) : NULL;
    if (got) secret.release(got);
    return out;
}

static void keyring_keep(const char *account, const char *password, char *note, size_t cap) {
    if (!keyring_ready(note, cap)) return;
    GErr *e = NULL;
    char label[300];
    snprintf(label, sizeof label, "remon: %s", account);
    secret.store(&remon_schema, "default", label, password, NULL, &e, "account", account, NULL);
    if (e) keyring_error(e, note, cap);
}

static void keyring_drop(const char *account, char *note, size_t cap) {
    if (!keyring_ready(note, cap)) return;
    GErr *e = NULL;
    secret.clear(&remon_schema, NULL, &e, "account", account, NULL); // false only means there was none
    if (e) keyring_error(e, note, cap);
}

#endif

// ---- Sessions --------------------------------------------------------------------------------

static void pg_quiet(void *arg, const PGresult *r) { (void)arg; (void)r; }

static void wipe(char *p) {
    if (!p) return;
#ifdef __APPLE__
    memset_s(p, strlen(p), 0, strlen(p));
#else
    explicit_bzero(p, strlen(p));
#endif
    free(p);
}

// The password inside a connection string, or NULL.
static char *target_password(const char *target) {
    PQconninfoOption *all = PQconninfoParse(target, NULL);
    char *out = NULL;
    for (PQconninfoOption *o = all; o && o->keyword; o++)
        if (!strcmp(o->keyword, "password") && o->val && *o->val) out = strdup(o->val);
    PQconninfoFree(all);
    return out;
}

// One text value as the result of connecting: what the keyring has to say.
static void put_note(Session *s, const char *text, uint32_t *nsets) {
    Set set = set_begin(&s->out, true);
    put_u32(&s->out, 1);
    put_str(&s->out, "keyring", 7);
    set.rows_at = s->out.len;
    put_u32(&s->out, 0);
    put_u8(&s->out, TAG_TEXT);
    put_str(&s->out, text, strlen(text));
    set.rows = 1;
    set_end(&s->out, &set, 0, false);
    (*nsets)++;
}

static void pg_connect(Session *s, Fail *f, uint32_t *nsets) {
    char note[256] = "";
    char *password = s->password && *s->password ? strdup(s->password) : target_password(s->target);
    bool typed = password != NULL;
    if (!typed && (s->flags & OPEN_LOOKUP)) password = keyring_find(s->account, note, sizeof note);
    // Later keywords win over the ones inside dbname, and empty ones are ignored.
    const char *keys[] = { "connect_timeout", "client_encoding", "application_name", "dbname", "password", NULL };
    const char *vals[] = { "10", "UTF8", "remon-db", s->target, password, NULL };
    s->pg = PQconnectdbParams(keys, vals, 1);
    if (PQstatus(s->pg) != CONNECTION_OK) {
        fail_with(f, PQerrorMessage(s->pg));
        if (note[0]) put_note(s, note, nsets);
        wipe(password);
        return;
    }
    PQsetNoticeReceiver(s->pg, pg_quiet, NULL);
    if (s->flags & OPEN_READ_ONLY) {
        PGresult *r = PQexec(s->pg, "SET default_transaction_read_only = on");
        if (PQresultStatus(r) != PGRES_COMMAND_OK) fail_with(f, PQerrorMessage(s->pg));
        PQclear(r);
    }
    note[0] = 0;
    pthread_mutex_lock(&s->mu);
    bool gone = s->abandoned;
    pthread_mutex_unlock(&s->mu);
    if (!f->failed && !gone) {
        if ((s->flags & OPEN_REMEMBER) && typed) keyring_keep(s->account, password, note, sizeof note);
        if (s->flags & OPEN_DROP) keyring_drop(s->account, note, sizeof note);
    }
    if (note[0]) put_note(s, note, nsets);
    wipe(password);
    s->pg_cancel = PQgetCancel(s->pg);
}

static void do_connect(Session *s, Fail *f, uint32_t *nsets) {
    if (s->kind == KIND_FORGET) {
        char note[256] = "";
        keyring_drop(s->account, note, sizeof note);
        if (note[0]) fail_with(f, note);
        return;
    }
    if (s->kind == KIND_POSTGRES) { pg_connect(s, f, nsets); return; }
    // Without CREATE a mistyped path is an error, not a new empty file.
    int flags = SQLITE_OPEN_FULLMUTEX | (s->flags & OPEN_READ_ONLY ? SQLITE_OPEN_READONLY
        : SQLITE_OPEN_READWRITE | (s->kind == KIND_SQLITE_CREATE ? SQLITE_OPEN_CREATE : 0));
    int rc = sqlite3_open_v2(s->target, &s->lite, flags, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_busy_timeout(s->lite, 5000);
        sqlite3_extended_result_codes(s->lite, 1);
        // The file is only read, and so only recognised as a database, on first use.
        rc = sqlite3_exec(s->lite, "PRAGMA foreign_keys = ON; SELECT count(*) FROM sqlite_schema", NULL, NULL, NULL);
    }
    if (rc != SQLITE_OK) fail_with(f, s->lite ? sqlite3_errmsg(s->lite) : "Out of memory");
}

static bool in_tx(Session *s) {
    if (s->pg) { PGTransactionStatusType t = PQtransactionStatus(s->pg); return t == PQTRANS_INTRANS || t == PQTRANS_INERROR; }
    return s->lite && !sqlite3_get_autocommit(s->lite);
}

static int64_t run_one(Session *s, const char *sql, uint32_t len, const Param *ps, uint32_t np,
                       uint32_t max_rows, uint32_t *nsets, Fail *f) {
    return s->pg ? pg_run(s, sql, ps, np, max_rows, nsets, f) : lite_run(s, sql, len, ps, np, max_rows, nsets, f);
}
// Transaction control: no result set, and it runs even after a failure.
static void control(Session *s, const char *sql, Fail *f) {
    uint32_t sink = 0;
    size_t keep = s->out.len;
    bool cancelled = s->cancelled;
    s->cancelled = false;
    run_one(s, sql, (uint32_t)strlen(sql), NULL, 0, 0, &sink, f);
    s->cancelled = cancelled;
    s->out.len = keep;
}

static uint32_t do_request(Session *s, Fail *f) {
    Rd r = { s->req, s->req_len, 0, false };
    uint32_t max_rows = rd_u32(&r), flags = rd_u32(&r), n = rd_u32(&r), nsets = 0;
    bool atomic = flags & FLAG_ATOMIC, nested = atomic && in_tx(s);
    if (atomic) control(s, nested ? "SAVEPOINT remon_apply" : "BEGIN", f);
    bool began = atomic && !f->failed;
    for (uint32_t i = 0; i < n && !f->failed; i++) {
        uint32_t len = 0;
        char *sql = rd_str(&r, &len);
        int64_t expect = rd_i64(&r);
        uint32_t np = rd_u32(&r);
        if (np > 65535) r.bad = true;
        Param *ps = r.bad ? NULL : calloc(np + 1, sizeof *ps);
        for (uint32_t k = 0; ps && k < np; k++) { ps[k].tag = rd_u8(&r); ps[k].s = rd_str(&r, &ps[k].len); }
        if (r.bad || !ps || !sql) {
            fail_with(f, "Malformed request");
        } else {
            int64_t got = run_one(s, sql, len, ps, np, max_rows, &nsets, f);
            if (!f->failed && expect >= 0 && got != expect) {
                char msg[160];
                snprintf(msg, sizeof msg, "Expected to change %lld row(s), but matched %lld. The data may have changed since it was loaded.",
                         (long long)expect, (long long)got);
                fail_with(f, msg);
            }
        }
        for (uint32_t k = 0; ps && k < np; k++) free(ps[k].s);
        free(ps);
        free(sql);
    }
    if (began && !f->failed) control(s, nested ? "RELEASE SAVEPOINT remon_apply" : "COMMIT", f);
    if (began && f->failed && in_tx(s)) {
        Fail ignored = {0};
        control(s, nested ? "ROLLBACK TO SAVEPOINT remon_apply" : "ROLLBACK", &ignored);
    }
    return nsets;
}

static void session_free(Session *s) {
    if (s->pg_cancel) PQfreeCancel(s->pg_cancel);
    if (s->pg) PQfinish(s->pg);
    if (s->lite) sqlite3_close_v2(s->lite);
    pthread_mutex_destroy(&s->mu);
    wipe(s->target);
    wipe(s->password);
    free(s->account);
    free(s->req);
    free(s->out.p);
    free(s);
}

static void *worker(void *arg) {
    Session *s = arg;
    struct timespec a, b;
    Fail f = { .at = -1 };
    clock_gettime(CLOCK_MONOTONIC, &a);
    s->out.len = 0;
    s->out.failed = false;
    put(&s->out, "\0\0", 2);
    put_i64(&s->out, -1);
    put_u32(&s->out, 0);          // error text is appended after the sets
    put_i64(&s->out, 0);          // micros
    put_u32(&s->out, 0);          // nsets
    uint32_t nsets = 0;
    if (s->req) nsets = do_request(s, &f); else do_connect(s, &f, &nsets);
    clock_gettime(CLOCK_MONOTONIC, &b);
    if (s->out.failed) {
        free(s->out.p);
        s->out = (Buf){0};
        f.failed = false;
        fail_with(&f, "The result is too large to load. Add a LIMIT or select fewer columns.");
        f.at = -1;
        nsets = 0;
        uint8_t zero[26] = {0};
        put(&s->out, zero, sizeof zero);
    }
    uint8_t ok = !f.failed, tx = in_tx(s);
    int64_t us = (b.tv_sec - a.tv_sec) * 1000000ll + (b.tv_nsec - a.tv_nsec) / 1000;
    size_t err_at = s->out.len;
    put_str(&s->out, f.msg, f.failed ? strlen(f.msg) : 0);
    uint32_t err_off = (uint32_t)err_at;
    patch(&s->out, 0, &ok, 1);
    patch(&s->out, 1, &tx, 1);
    patch(&s->out, 2, &f.at, 8);
    patch(&s->out, 10, &err_off, 4);
    patch(&s->out, 14, &us, 8);
    patch(&s->out, 22, &nsets, 4);

    pthread_mutex_lock(&s->mu);
    s->running = false;
    s->done = true;
    bool abandoned = s->abandoned;
    pthread_mutex_unlock(&s->mu);
    if (abandoned) session_free(s);
    return NULL;
}

static bool start(Session *s) {
    s->running = true;
    s->done = false;
    s->cancelled = false;
    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&t, &attr, worker, s);
    pthread_attr_destroy(&attr);
    if (rc) s->running = false;
    return rc == 0;
}

static char *copy_text(const uint8_t *p, size_t n) {
    char *out = malloc(n + 1);
    if (!out) return NULL;
    if (n) memcpy(out, p, n);
    out[n] = 0;
    return out;
}

// Starts connecting and returns a session, or 0. The outcome arrives through remon_db_poll, with
// one text value when the keyring could not do what the flags asked. `account` names the password.
uint64_t remon_db_open(uint32_t kind, const uint8_t *target, size_t n, const uint8_t *password, size_t np,
                       const uint8_t *account, size_t na) {
    Session *s = calloc(1, sizeof *s);
    if (!s) return 0;
    pthread_mutex_init(&s->mu, NULL);
    s->kind = kind & KIND_MASK;
    s->flags = kind & ~(uint32_t)KIND_MASK;
    s->target = copy_text(target, n);
    s->password = copy_text(password, np);
    s->account = copy_text(account, na);
    if (!s->target || !s->password || !s->account || !start(s)) { session_free(s); return 0; }
    return (uint64_t)(uintptr_t)s;
}

// 1 when started, 0 when the session is busy.
int32_t remon_db_submit(uint64_t h, const uint8_t *req, size_t n) {
    Session *s = (Session *)(uintptr_t)h;
    pthread_mutex_lock(&s->mu);
    bool busy = s->running || s->done;
    pthread_mutex_unlock(&s->mu);
    if (busy) return 0;
    uint8_t *copy = malloc(n ? n : 1);
    if (!copy) return 0;
    memcpy(copy, req, n);
    free(s->req);
    s->req = copy;
    s->req_len = n;
    return start(s);
}

// Result length once finished, -1 while running, -2 when idle.
int64_t remon_db_poll(uint64_t h) {
    Session *s = (Session *)(uintptr_t)h;
    pthread_mutex_lock(&s->mu);
    int64_t n = s->running ? -1 : s->done ? (int64_t)s->out.len : -2;
    pthread_mutex_unlock(&s->mu);
    return n;
}

// Copies the finished result out and makes the session ready for the next request.
int64_t remon_db_take(uint64_t h, uint8_t *dst, size_t cap) {
    Session *s = (Session *)(uintptr_t)h;
    int64_t n = remon_db_poll(h);
    if (n < 0 || (size_t)n > cap) return -1;
    if (n) memcpy(dst, s->out.p, (size_t)n);
    free(s->out.p);
    s->out = (Buf){0};
    pthread_mutex_lock(&s->mu);
    s->done = false;
    pthread_mutex_unlock(&s->mu);
    return n;
}

void remon_db_cancel(uint64_t h) {
    Session *s = (Session *)(uintptr_t)h;
    pthread_mutex_lock(&s->mu);
    // While connecting (no request yet) the worker still owns the handles.
    if (s->running && s->req) {
        s->cancelled = true;
        char err[256];
        if (s->pg_cancel) PQcancel(s->pg_cancel, err, sizeof err);
        else if (s->lite) sqlite3_interrupt(s->lite);
    }
    pthread_mutex_unlock(&s->mu);
}

// Never blocks: a running worker frees the session when it finishes.
void remon_db_close(uint64_t h) {
    Session *s = (Session *)(uintptr_t)h;
    remon_db_cancel(h);
    pthread_mutex_lock(&s->mu);
    bool running = s->running;
    if (running) s->abandoned = true;
    pthread_mutex_unlock(&s->mu);
    if (!running) session_free(s);
}

// ---- Files -----------------------------------------------------------------------------------

// Replaces a file in one step, readable only by this user. 1 when it is written.
int32_t remon_db_write_private(const uint8_t *path, size_t path_len, const uint8_t *data, size_t n) {
    char *to = copy_text(path, path_len);
    char *real = to ? realpath(to, NULL) : NULL; // a linked settings file stays a link
    if (real) { free(to); to = real; }
    size_t cap = to ? strlen(to) + 8 : 0;
    char *tmp = to ? malloc(cap) : NULL;
    if (!tmp) { free(to); return 0; }
    snprintf(tmp, cap, "%s.XXXXXX", to);
    int fd = mkstemp(tmp); // created with mode 0600
    bool ok = fd >= 0;
    for (size_t at = 0; ok && at < n;) {
        ssize_t got = write(fd, data + at, n - at);
        if (got <= 0) ok = false; else at += (size_t)got;
    }
    if (fd >= 0) { ok = ok && fsync(fd) == 0; ok = close(fd) == 0 && ok; }
    ok = ok && rename(tmp, to) == 0;
    if (!ok && fd >= 0) unlink(tmp);
    free(to);
    free(tmp);
    return ok;
}
