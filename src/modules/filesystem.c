/* Built-in module `filesystem`: files, folders and the current
 * folder. Text is UTF-8; `read_text`/`read_lines` skip a BOM and turn CRLF into LF; the platform
 * layer does the work (wide APIs on Windows). Every failure is a FileError whose reason is
 * Nyathon's own wording (plat_err_text), never localized OS text. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "collections.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "platform.h"
#include "table.h"
#include "ustr.h"
#include "fuzz_sandbox.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

#if NYA_WINDOWS
#define SEP_CHAR '\\'
static bool is_sep(char c) { return c == '/' || c == '\\'; }
#else
#define SEP_CHAR '/'
static bool is_sep(char c) { return c == '/'; }
#endif

/* ---- the protection predicate (declared in modules.h) ---- */

/* Copy of s with native separators, no trailing separator (a root keeps its own), and on Windows
 * lower case (ASCII) and without a `\\?\` prefix before a drive letter. malloc'd. */
static char *norm_path(const char *s) {
    size_t n = strlen(s);
    char *r = malloc(n + 1);
    if (!r) buf_oom();
    size_t from = 0, k = 0;
#if NYA_WINDOWS
    /* `\\?\C:\x` and `\\.\C:\x` mean `C:\x`; `\\?\UNC\server\share` means `\\server\share` */
    if (n >= 6 && s[0] == '\\' && s[1] == '\\' && (s[2] == '?' || s[2] == '.') && s[3] == '\\' &&
        ((s[4] >= 'A' && s[4] <= 'Z') || (s[4] >= 'a' && s[4] <= 'z')) && s[5] == ':') {
        from = 4;
    } else if (n >= 8 && s[0] == '\\' && s[1] == '\\' && s[2] == '?' && s[3] == '\\' &&
               (s[4] == 'U' || s[4] == 'u') && (s[5] == 'N' || s[5] == 'n') &&
               (s[6] == 'C' || s[6] == 'c') && s[7] == '\\') {
        r[k++] = '\\';
        r[k++] = '\\';
        from = 8;
    }
#endif
    for (size_t i = from; i < n; i++) {
        char c = s[i];
#if NYA_WINDOWS
        if (c == '/') c = '\\';
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
#endif
        r[k++] = c;
    }
    r[k] = '\0';
    while (k > 1 && r[k - 1] == SEP_CHAR && !(NYA_WINDOWS && k == 3 && r[1] == ':')) r[--k] = '\0';
    return r;
}

/* A filesystem root, a bare UNC share (or server), or nothing at all. */
static bool is_root_path(const char *p) {
    size_t n = strlen(p);
    if (n == 0) return true;
#if NYA_WINDOWS
    if (n == 1 && p[0] == '\\') return true;
    if (n == 2 && p[1] == ':') return true;
    if (n == 3 && p[1] == ':' && p[2] == '\\') return true;
    if (n >= 2 && p[0] == '\\' && p[1] == '\\') {
        int comps = 0;
        for (size_t i = 2; i < n; i++)
            if (p[i] != '\\' && (i == 2 || p[i - 1] == '\\')) comps++;
        return comps <= 2;
    }
    return false;
#else
    return n == 1 && p[0] == '/';
#endif
}

/* 0 = fine, 1 = a root, 2 = `ref` itself, 3 = a folder that contains `ref`. Text only. */
static int prot_reason(const char *abs_path, const char *ref) {
    if (!abs_path) return 1;
    char *a = norm_path(abs_path);
    int r = is_root_path(a) ? 1 : 0;
    if (!r && ref && ref[0]) {
        char *h = norm_path(ref);
        size_t la = strlen(a), lh = strlen(h);
        if (lh >= la && memcmp(a, h, la) == 0 &&
            (lh == la || h[la] == SEP_CHAR || a[la - 1] == SEP_CHAR))
            r = lh == la ? 2 : 3;
        free(h);
    }
    free(a);
    return r;
}

bool filesystem_is_protected(const char *abs_path, const char *home) {
    return prot_reason(abs_path, home) != 0;
}

bool filesystem_is_bare_drive(const char *p) {
#if NYA_WINDOWS
    return p && strlen(p) == 2 && p[1] == ':' &&
           ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z'));
#else
    (void)p;
    return false;
#endif
}

static char *dup_str(const char *s) {
    char *r = malloc(strlen(s) + 1);
    if (!r) buf_oom();
    return strcpy(r, s);
}

/* Copy of p without trailing separators (a root such as `C:\`, `\\?\C:\` or `/` keeps its own). */
static char *strip_trailing_seps(const char *p) {
    size_t n = strlen(p);
    while (n > 1 && is_sep(p[n - 1]) && !(NYA_WINDOWS && p[n - 2] == ':')) n--;
    char *r = malloc(n + 1);
    if (!r) buf_oom();
    memcpy(r, p, n);
    r[n] = '\0';
    return r;
}

/* The final path without its `\\?\` prefix (`\\?\UNC\s\x` becomes `\\s\x`); same text if none. */
static char *strip_final_prefix(const char *raw) {
    if (strncmp(raw, "\\\\?\\UNC\\", 8) == 0) {
        char *r = malloc(strlen(raw) - 6 + 1);
        if (!r) buf_oom();
        r[0] = r[1] = '\\';
        strcpy(r + 2, raw + 8);
        return r;
    }
    if (strncmp(raw, "\\\\?\\", 4) == 0) return dup_str(raw + 4);
    return dup_str(raw);
}

#if NYA_WINDOWS
static bool is_alpha(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

static bool word_ieq(const char *s, size_t n, const char *w) {
    if (strlen(w) != n) return false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != w[i]) return false;
    }
    return true;
}

/* The final component of p is a DOS device name: CON PRN AUX NUL CONIN$ CONOUT$ COM0-9 LPT0-9
 * (also COM/LPT with a superscript 1-3), any case, with or without an extension or a stream, and
 * with trailing spaces before the extension (`nul .txt`). */
static bool is_dos_device_name(const char *p) {
    size_t n = strlen(p);
    while (n > 0 && is_sep(p[n - 1])) n--;
    size_t start = n;
    while (start > 0 && !is_sep(p[start - 1])) start--;
    if (start == 0 && n >= 2 && p[1] == ':' && is_alpha(p[0])) start = 2; /* `C:nul` */
    size_t e = start;
    while (e < n && p[e] != '.' && p[e] != ':') e++;
    while (e > start && p[e - 1] == ' ') e--;
    const char *b = p + start;
    size_t len = e - start;
    static const char *const names[] = {"con", "prn", "aux", "nul", "conin$", "conout$"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (word_ieq(b, len, names[i])) return true;
    if (len >= 4 && (word_ieq(b, 3, "com") || word_ieq(b, 3, "lpt"))) {
        if (len == 4 && b[3] >= '0' && b[3] <= '9') return true; /* COM0 and LPT0 too */
        if (len == 5 && (unsigned char)b[3] == 0xC2 &&
            ((unsigned char)b[4] == 0xB9 || (unsigned char)b[4] == 0xB2 ||
             (unsigned char)b[4] == 0xB3))
            return true; /* COM¹ COM² COM³ */
    }
    return false;
}
#endif

bool filesystem_is_device_path(const char *p) {
#if NYA_WINDOWS
    if (!p) return false;
    /* `\??\...`: an NT object path, passed through unchanged */
    if (is_sep(p[0]) && p[1] == '?' && p[2] == '?' && is_sep(p[3])) return true;
    if (is_sep(p[0]) && is_sep(p[1])) {
        if (p[2] == '.' && is_sep(p[3])) return true; /* \\.\anything: the device namespace */
        if (p[2] == '?' && is_sep(p[3])) {
            const char *r = p + 4;
            bool drive = is_alpha(r[0]) && r[1] == ':';
            if (drive && !is_sep(r[2])) return true; /* `\\?\C:` alone is the raw volume */
            bool unc = (r[0] == 'U' || r[0] == 'u') && (r[1] == 'N' || r[1] == 'n') &&
                       (r[2] == 'C' || r[2] == 'c') && is_sep(r[3]);
            if (!drive && !unc) return true; /* GLOBALROOT, Volume{..}, PhysicalDriveN, ... */
        }
    }
    return is_dos_device_name(p);
#else
    (void)p;
    return false;
#endif
}

/* The form a target is judged and acted on: a `\\?\` (or `\??\`) argument as given, anything else
 * through plat_abs_path, which is text only on both platforms and never follows a link (Windows
 * GetFullPathNameW, exactly what Win32 does with the name anyway, so `jn\ ` and `jn\ .` become
 * `jn\`; POSIX plat_real_parent_path: the parent resolved through links, the last component not,
 * so a symlink argument stays the link but `dirlink/../x` is the x the kernel reaches; the
 * lexical form when the parent is missing); then without trailing separators. malloc'd. */
static char *normalise_target(const char *p) {
    bool verbatim = NYA_WINDOWS && p[0] == '\\' &&
                    ((p[1] == '\\' && p[2] == '?' && p[3] == '\\') ||
                     (p[1] == '?' && p[2] == '?' && p[3] == '\\'));
    char *abs = verbatim ? NULL : plat_real_parent_path(p);
    if (!verbatim && !abs) abs = plat_abs_path(p); /* the parent is missing */
    char *r = strip_trailing_seps(abs ? abs : p);
    free(abs);
    return r;
}

/* ---- identity protection (fix round 4) ---- */

typedef struct {
    PlatFileId id;
    int why; /* RT_HOME, RT_CONTAINS_HOME or RT_CWD */
} ProtId;

typedef struct {
    ProtId *v;
    size_t n, cap;
} ProtSet;

static void prot_push(ProtSet *s, const PlatFileId *id, int why) {
    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 32;
        ProtId *nv = realloc(s->v, s->cap * sizeof *nv);
        if (!nv) buf_oom();
        s->v = nv;
    }
    s->v[s->n].id = *id;
    s->v[s->n].why = why;
    s->n++;
}

/* The entry itself and, if it is a link, where it leads (unreadable ones are skipped). */
static void prot_add_path(ProtSet *s, const char *p, int why) {
    PlatFileId id;
    if (plat_file_id(p, true, &id) == 0) prot_push(s, &id, why);
    if (plat_file_id(p, false, &id) == 0) prot_push(s, &id, why);
}

/* The parent folder of an absolute path without trailing separators, by text; NULL at a root. */
static char *parent_text(const char *p) {
    char *np = norm_path(p);
    bool root = is_root_path(np);
    free(np);
    if (root) return NULL;
    size_t n = strlen(p);
    while (n > 0 && !is_sep(p[n - 1])) n--;
    if (n == 0) return NULL;
    size_t k = n;
    while (k > 1 && is_sep(p[k - 1]) && p[k - 2] != ':') k--; /* keep `C:\` and `/` */
    char *r = malloc(k + 2);
    if (!r) buf_oom();
    memcpy(r, p, k);
    r[k] = '\0';
    if (k > 0 && r[k - 1] == ':') { /* `C:` alone is drive-relative: the root is `C:\` */
        r[k] = SEP_CHAR;
        r[k + 1] = '\0';
    }
    return r;
}

/* `path` (text form and final form) and every folder above it; a root counts as RT_HOME. */
static void prot_add_chain(ProtSet *s, const char *path, int why_self, int why_above) {
    char *forms[2] = {plat_abs_path(path), plat_final_path(path)};
    for (int f = 0; f < 2; f++) {
        if (!forms[f]) continue;
        char *cur = strip_trailing_seps(forms[f]);
        int why = why_self;
        while (cur) {
            char *np = norm_path(cur);
            bool root = is_root_path(np);
            free(np);
            prot_add_path(s, cur, root ? RT_HOME : why);
            char *up = parent_text(cur);
            free(cur);
            cur = up;
            why = why_above;
        }
        free(forms[f]);
    }
}

bool filesystem_id_unusable(const PlatFileId *id) {
    return id->hi == 0 && id->lo == 0 && id->idx == 0;
}

/* Same volume and the same 128-bit id OR the same 64-bit file index (both kinds are compared:
 * over SMB, ReFS can report one of them differently); a zero id part never matches. */
bool filesystem_same_id(const PlatFileId *a, const PlatFileId *b) {
    if (a->vol != b->vol) return false;
    bool id128 = (a->hi || a->lo) && a->hi == b->hi && a->lo == b->lo;
    bool index = a->idx && a->idx == b->idx;
    return id128 || index;
}

/* No usable reference: no home (environment or OS profile) and no cwd exists or can be opened.
 * Then nothing protects the folders that matter most, so recursive remove_dir and folder moves
 * fail closed. */
bool filesystem_refs_missing(const char *const *homes, const char *cwd) {
    PlatFileId id;
    for (int h = 0; homes && homes[h]; h++)
        if (plat_file_id(homes[h], true, &id) == 0 && !filesystem_id_unusable(&id)) return false;
    return !(cwd && plat_file_id(cwd, true, &id) == 0 && !filesystem_id_unusable(&id));
}


/* RT_OK, a refusal (RT_HOME / RT_CONTAINS_HOME / RT_CWD) when the entry `pc` or what it leads to
 * IS one of the protected folders by identity, or RT_MISSING / RT_CANT_OPEN (fail closed: an entry
 * that exists but whose identity cannot be read is refused). */
static int judge_identity(const char *pc, const char *raw, bool link, const char *const *homes,
                          const char *cwd) {
    PlatFileId own, dest;
    int e = plat_file_id(pc, false, &own);
    if (e != 0) return e == PLAT_ENOENT && plat_path_kind(pc) == 0 ? RT_MISSING : RT_CANT_OPEN;
    if (filesystem_id_unusable(&own)) return RT_CANT_OPEN; /* an all-zero id: fail closed */
    int ed = plat_file_id(pc, true, &dest);
    bool have_dest = ed == 0;
    if (!have_dest && !(link && ed == PLAT_ENOENT)) return RT_CANT_OPEN; /* only a dangling link */
    if (have_dest && filesystem_id_unusable(&dest)) return RT_CANT_OPEN;
    ProtSet s = {0};
    /* the root of the volume the target is on, in each of its spellings */
    const char *vols_of[2] = {pc, raw};
    for (int i = 0; i < 2; i++) {
        if (!vols_of[i]) continue;
        char *vr = plat_volume_root(vols_of[i]);
        if (vr) prot_add_path(&s, vr, RT_HOME);
        free(vr);
    }
    for (int h = 0; homes && homes[h]; h++) prot_add_chain(&s, homes[h], RT_HOME, RT_CONTAINS_HOME);
    if (cwd) prot_add_chain(&s, cwd, RT_CWD, RT_CWD);
    int res = RT_OK;
    for (size_t i = 0; i < s.n && res == RT_OK; i++)
        if (filesystem_same_id(&s.v[i].id, &own) || (have_dest && filesystem_same_id(&s.v[i].id, &dest)))
            res = s.v[i].why;
    free(s.v);
    return res;
}

int filesystem_remove_target(const char *p, const char *const *homes, const char *cwd,
                             char **walk) {
    *walk = NULL;
    /* the normalised form (`lnk\`, `lnk\ `, `lnk\ .` all name the link `lnk`): link-ness, the
     * judgment and the walk all start from this one string */
    char *pc = normalise_target(p);
    char *abs = plat_abs_path(pc);
    char *raw = plat_final_path_raw(pc); /* one open: judged and walked forms both come from it */
    char *fin = raw ? strip_final_prefix(raw) : NULL;
    bool link = plat_is_link(pc); /* only the link itself goes: judge its own path */
    const char *forms[2] = {abs, link ? NULL : fin};
    int res = RT_OK;
    for (int pass = 0; pass < 2 && res == RT_OK; pass++) {
        const char *x = forms[pass];
        if (!x) continue;
        if (prot_reason(x, NULL)) res = RT_HOME; /* a root */
        for (int h = 0; res == RT_OK && homes && homes[h]; h++) {
            char *hf = plat_final_path(homes[h]);
            for (int v = 0; v < 2 && res == RT_OK; v++) {
                const char *ref = v == 0 ? homes[h] : hf;
                int r = ref ? prot_reason(x, ref) : 0;
                if (r == 2) res = RT_HOME;
                else if (r == 3) res = RT_CONTAINS_HOME;
            }
            free(hf);
        }
        if (res == RT_OK && cwd) {
            char *cf = plat_final_path(cwd);
            if (prot_reason(x, cwd) || (cf && prot_reason(x, cf))) res = RT_CWD;
            free(cf);
        }
    }
    /* then by identity: catches every other spelling of a protected folder (loopback shares such
     * as `\\localhost\C$\...`, mapped drives, 8.3 names of links), the link itself included */
    if (res == RT_OK) res = judge_identity(pc, raw, link, homes, cwd);
    if (res == RT_OK) {
        if (link) {
            *walk = dup_str(pc); /* the normalised link path that was judged */
            res = RT_LINK;
        } else if (!raw) {
            res = plat_open_error(pc) == 0 || plat_path_kind(pc) == 0 ? RT_MISSING : RT_CANT_OPEN;
        } else {
            /* Walk the prefix-keeping form (what was judged, minus the prefix). It must name
             * itself exactly, and must not have turned into a link meanwhile. */
            char *again = plat_final_path_raw(raw);
            if (!again || strcmp(raw, again) != 0 || plat_is_link(raw)) {
                res = RT_UNSAFE;
            } else {
                *walk = raw;
                raw = NULL;
            }
            free(again);
        }
    }
    free(pc);
    free(abs);
    free(raw);
    free(fin);
    return res;
}

/* ---- helpers ---- */

static bool ferr(Interp *I, const char *what, const char *p, const char *reason) {
    return nya_raise(I, ERR_FILE, "Can't %s '%s' (%s).", what, p, reason);
}

static bool ferr_code(Interp *I, const char *what, const char *p, int code) {
    char buf[32];
    return ferr(I, what, p, plat_err_text(code, buf));
}

/* A C errno after a failed stdio call, as a PLAT_E* code; `p` tells a folder from a denial. */
static int errno_code(int e, const char *p) {
    switch (e) {
    case ENOENT: return PLAT_ENOENT;
    case EEXIST: return PLAT_EEXIST;
    case EISDIR: return PLAT_EISDIR;
    case ENOTDIR: return PLAT_ENOTDIR;
    case EACCES: {
        PlatStat st;
        return (plat_stat(p, &st) == 0 && st.kind == 2) ? PLAT_EISDIR : PLAT_EACCES;
    }
    default: return e > 0 ? e : PLAT_EACCES;
    }
}

/* Why a read of p failed, found out after the fact. */
static int why_unreadable(const char *p) {
    PlatStat st;
    int c = plat_stat(p, &st);
    if (c != 0) return c;
    return st.kind == 2 ? PLAT_EISDIR : PLAT_EACCES;
}

/* The path argument: a str without a NUL. */
static bool path_arg(Interp *I, const char *fq, const char *pname, Value v, ObjStr **s) {
    if (!arg_str(I, fq, pname, v, s)) return false;
    if (strlen((*s)->chars) != (*s)->len)
        return nya_raise(I, ERR_VALUE, "%s() path can't contain a NUL character.", fq);
    return true;
}

static bool device_error(Interp *I, const char *fq) {
    return nya_raise(I, ERR_VALUE, "%s() can't write to a device path.", fq);
}

static bool device_use_error(Interp *I, const char *fq) {
    return nya_raise(I, ERR_VALUE, "%s() can't use a device path.", fq);
}

/* `Can't open 'p' (reason).` for a target that exists but could not be inspected. */
static bool open_error(Interp *I, const char *p) {
    int c = plat_open_error(p);
    return ferr_code(I, "open", p, c != 0 ? c : PLAT_EACCES);
}

static bool bare_drive_error(Interp *I, const char *fq) {
    return nya_raise(I, ERR_VALUE, "%s() needs a full path, not just a drive like 'C:'.", fq);
}

static bool void_result(Value *out) {
    *out = V_VOID;
    return true;
}

static int path_kind(const char *p) { return plat_path_kind(p); }

FN(fs_exists) {
    FUZZ_REFUSE(I, "filesystem.exists()");
    BIND("filesystem.exists", 1, "p");
    ObjStr *p;
    if (!path_arg(I, "filesystem.exists", "p", a[0], &p)) return false;
    *out = V_BOOL(path_kind(p->chars) != 0);
    return true;
}

FN(fs_is_file) {
    FUZZ_REFUSE(I, "filesystem.is_file()");
    BIND("filesystem.is_file", 1, "p");
    ObjStr *p;
    if (!path_arg(I, "filesystem.is_file", "p", a[0], &p)) return false;
    *out = V_BOOL(path_kind(p->chars) == 1);
    return true;
}

FN(fs_is_dir) {
    FUZZ_REFUSE(I, "filesystem.is_dir()");
    BIND("filesystem.is_dir", 1, "p");
    ObjStr *p;
    if (!path_arg(I, "filesystem.is_dir", "p", a[0], &p)) return false;
    *out = V_BOOL(path_kind(p->chars) == 2);
    return true;
}

/* The file's text, BOM skipped and CRLF turned into LF, as a malloc'd buffer. */
static bool read_normalized(Interp *I, ObjStr *p, char **text, size_t *len) {
    size_t n = 0;
    errno = 0;
    char *raw = plat_read_file(p->chars, &n);
    int read_errno = errno;
    if (!raw)
        return ferr_code(I, "read", p->chars,
                         read_errno ? errno_code(read_errno, p->chars) : why_unreadable(p->chars));
    if (!utf8_valid(raw, n)) {
        free(raw);
        return ferr(I, "read", p->chars, "not valid UTF-8 text");
    }
    size_t from = (n >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB &&
                   (unsigned char)raw[2] == 0xBF)
                      ? 3
                      : 0;
    size_t k = 0;
    for (size_t i = from; i < n; i++) {
        if (raw[i] == '\r' && i + 1 < n && raw[i + 1] == '\n') continue;
        raw[k++] = raw[i];
    }
    raw[k] = '\0';
    *text = raw;
    *len = k;
    return true;
}

FN(fs_read_text) {
    FUZZ_REFUSE(I, "filesystem.read_text()");
    BIND("filesystem.read_text", 1, "p");
    ObjStr *p;
    if (!path_arg(I, "filesystem.read_text", "p", a[0], &p)) return false;
    ROOT(I, a[0]);
    char *t;
    size_t n;
    bool ok = read_normalized(I, p, &t, &n);
    if (ok) {
        *out = V_OBJ(str_new(I, t, n));
        free(t);
    }
    UNROOT(I, 1);
    return ok;
}

FN(fs_read_lines) {
    FUZZ_REFUSE(I, "filesystem.read_lines()");
    BIND("filesystem.read_lines", 1, "p");
    ObjStr *p;
    if (!path_arg(I, "filesystem.read_lines", "p", a[0], &p)) return false;
    ROOT(I, a[0]);
    char *t;
    size_t n;
    if (!read_normalized(I, p, &t, &n)) {
        UNROOT(I, 1);
        return false;
    }
    ObjList *l = list_new(I, 0);
    ROOT(I, V_OBJ(l));
    size_t i = 0;
    while (i < n) { /* a final newline ends the last line; it does not start another */
        size_t e = i;
        while (e < n && t[e] != '\n') e++;
        ObjStr *line = str_new(I, t + i, e - i);
        ROOT(I, V_OBJ(line));
        list_push(I, l, V_OBJ(line));
        UNROOT(I, 1);
        i = e + 1;
    }
    free(t);
    UNROOT(I, 2);
    *out = V_OBJ(l);
    return true;
}

static bool write_impl(Interp *I, const char *fq, Value *a, const char *mode, Value *out) {
    ObjStr *p, *text;
    if (!path_arg(I, fq, "p", a[0], &p) || !arg_str(I, fq, "text", a[1], &text)) return false;
    if (filesystem_is_device_path(p->chars)) return device_error(I, fq);
    errno = 0;
    FILE *f = plat_fopen(p->chars, mode);
    if (!f) return ferr_code(I, "write", p->chars, errno_code(errno, p->chars));
    errno = 0;
    bool bad = text->len > 0 && fwrite(text->chars, 1, text->len, f) != text->len;
    int e = errno;
    if (fclose(f) != 0 && !bad) {
        bad = true;
        e = errno;
    }
    if (bad) return ferr_code(I, "write", p->chars, errno_code(e, p->chars));
    return void_result(out);
}

FN(fs_write_text) {
    FUZZ_REFUSE(I, "filesystem.write_text()");
    BIND("filesystem.write_text", 2, "p", "text");
    return write_impl(I, "filesystem.write_text", a, "wb", out);
}

FN(fs_append_text) {
    FUZZ_REFUSE(I, "filesystem.append_text()");
    BIND("filesystem.append_text", 2, "p", "text");
    return write_impl(I, "filesystem.append_text", a, "ab", out);
}

FN(fs_create) {
    FUZZ_REFUSE(I, "filesystem.create()");
    BIND("filesystem.create", 1, "p");
    ObjStr *p;
    if (!path_arg(I, "filesystem.create", "p", a[0], &p)) return false;
    if (filesystem_is_device_path(p->chars)) return device_error(I, "filesystem.create");
    if (path_kind(p->chars) != 0) return ferr(I, "create", p->chars, "already exists");
    errno = 0;
    FILE *f = plat_fopen(p->chars, "wbx"); /* exclusive: never truncates a file made meanwhile */
    if (!f) return ferr_code(I, "create", p->chars, errno_code(errno, p->chars));
    fclose(f);
    return void_result(out);
}

FN(fs_delete) {
    FUZZ_REFUSE(I, "filesystem.delete()");
    BIND("filesystem.delete", 1, "p");
    ObjStr *p;
    if (!path_arg(I, "filesystem.delete", "p", a[0], &p)) return false;
    if (filesystem_is_bare_drive(p->chars)) return bare_drive_error(I, "filesystem.delete");
    if (path_kind(p->chars) == 2)
        return ferr(I, "delete", p->chars, "is a folder; use filesystem.remove_dir");
    int c = plat_remove_file(p->chars);
    if (c != 0) return ferr_code(I, "delete", p->chars, c);
    return void_result(out);
}

/* make_dir core: creates `p`; with parents, also what is missing above it. Returns the PLAT_E*
 * code of the failure (0 = ok or already a folder). */
static int mkdir_walk(const char *p, bool parents) {
    int c = plat_mkdir(p);
    if (c == 0) return 0;
    if (c == PLAT_EEXIST || c == PLAT_EACCES) {
        if (path_kind(p) == 2) return 0; /* already there (a root reports `denied`) */
        return c;
    }
    if (c == PLAT_ENOENT && parents) {
        size_t n = strlen(p);
        while (n > 0 && is_sep(p[n - 1])) n--;
        size_t e = n;
        while (e > 0 && !is_sep(p[e - 1])) e--;
        while (e > 0 && is_sep(p[e - 1])) e--;
        if (e == 0 || e >= n) return c;
        char *parent = malloc(e + 1);
        if (!parent) buf_oom();
        memcpy(parent, p, e);
        parent[e] = '\0';
        int pc = mkdir_walk(parent, true);
        free(parent);
        if (pc != 0) return pc;
        c = plat_mkdir(p);
        if (c == PLAT_EEXIST && path_kind(p) == 2) return 0;
    }
    return c;
}

FN(fs_make_dir) {
    FUZZ_REFUSE(I, "filesystem.make_dir()");
    BIND("filesystem.make_dir", 1, "p", "parents");
    ObjStr *p;
    bool parents = true;
    if (!path_arg(I, "filesystem.make_dir", "p", a[0], &p)) return false;
    if (!IS_UNDEF(a[1]) && !arg_bool(I, "filesystem.make_dir", "parents", a[1], &parents))
        return false;
    int c = mkdir_walk(p->chars, parents);
    if (c != 0) return ferr_code(I, "make folder", p->chars, c);
    return void_result(out);
}

/* ---- recursive removal ---- */

typedef struct {
    char **v;
    size_t n, cap;
} PathList;

static void pl_push(PathList *l, char *s) { /* takes ownership */
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 16;
        char **nv = realloc(l->v, l->cap * sizeof *nv);
        if (!nv) buf_oom();
        l->v = nv;
    }
    l->v[l->n++] = s;
}

static void pl_free(PathList *l) {
    for (size_t i = 0; i < l->n; i++) free(l->v[i]);
    free(l->v);
    l->v = NULL;
    l->n = l->cap = 0;
}

static char *join2(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    bool sep = dl > 0 && !is_sep(dir[dl - 1]);
    char *r = malloc(dl + nl + 2);
    if (!r) buf_oom();
    memcpy(r, dir, dl);
    if (sep) r[dl++] = SEP_CHAR;
    memcpy(r + dl, name, nl + 1);
    return r;
}

/* Removes a link (symbolic link or junction) itself, never what it points to. */
static int remove_link(const char *p) {
#if NYA_WINDOWS
    return path_kind(p) == 2 ? plat_rmdir(p) : plat_remove_file(p);
#else
    return plat_remove_file(p); /* unlink: also right for a symlink to a folder */
#endif
}

/* A plain (non-recursive) remove_dir of a link: the link itself goes when it leads to a folder,
 * as on Windows (rmdir of a directory link/junction); a link to a file or a dangling one is
 * "not a folder". POSIX rmdir refuses every symlink (ENOTDIR), so it unlinks instead. */
static int rmdir_link(const char *p) {
#if NYA_WINDOWS
    return plat_rmdir(p);
#else
    return path_kind(p) == 2 ? plat_remove_file(p) : PLAT_ENOTDIR;
#endif
}

/* Deletes the tree at `root` (the canonical path that remove_target checked, a folder), walking
 * with a heap stack: files first, folders last (deepest first). Links are removed, never
 * followed. Returns 0 or the first failure's code; *failed = the entry that failed (malloc'd). */
static int remove_tree(const char *root, char **failed) {
    PathList stack = {0}, dirs = {0};
    pl_push(&stack, dup_str(root));
    int rc = 0;
    *failed = NULL;
    while (stack.n > 0 && rc == 0) {
        char *d = stack.v[--stack.n];
        if (plat_is_link(d)) { /* it turned into a link since it was seen: remove only the link */
            rc = remove_link(d);
            if (rc != 0) *failed = dup_str(d);
            free(d);
            continue;
        }
        pl_push(&dirs, d); /* parents are pushed before their children */
        char **names;
        int count;
        if (!plat_list_dir(d, &names, &count)) {
            rc = why_unreadable(d);
            *failed = dup_str(d);
            break;
        }
        for (int i = 0; i < count; i++) {
            if (rc == 0) {
                char *child = join2(d, names[i]);
                int kind = path_kind(child);
                if (kind == 2 && !plat_is_link(child)) {
                    pl_push(&stack, child);
                    child = NULL;
                } else {
                    rc = plat_is_link(child) ? remove_link(child) : plat_remove_file(child);
                    if (rc != 0) *failed = dup_str(child);
                }
                free(child);
            }
            free(names[i]);
        }
        free(names);
    }
    for (size_t i = dirs.n; rc == 0 && i > 0; i--) {
        rc = plat_rmdir(dirs.v[i - 1]);
        if (rc != 0) *failed = dup_str(dirs.v[i - 1]);
    }
    pl_free(&stack);
    pl_free(&dirs);
    return rc;
}

/* The protection judgment for `p` against the real home (environment and OS), the roots and the
 * current folder; *no_refs = none of the homes nor the cwd could be found and opened. See
 * filesystem_remove_target. */
static int judge_target(const char *p, char **walk, bool *no_refs) {
    char *home = plat_home(), *prof = plat_profile_dir(), *cwd = plat_cwd();
    const char *homes[3] = {home, prof, NULL};
    if (!home) {
        homes[0] = prof;
        homes[1] = NULL;
    }
    int t = filesystem_remove_target(p, homes, cwd, walk);
    *no_refs = filesystem_refs_missing(homes, cwd);
    free(home);
    free(prof);
    free(cwd);
    return t;
}
enum { REFUSE_RECURSIVE, REFUSE_PLAIN, REFUSE_MOVE };

/* Raises the refusal for a protected target (recursive or plain remove_dir wording, or move
 * wording); false when `t` is not a refusal. */
static bool raise_refusal(Interp *I, int t, const char *p, int mode) {
    bool moving = mode == REFUSE_MOVE;
    const char *how = mode == REFUSE_RECURSIVE ? " recursively" : "";
    switch (t) {
    case RT_HOME:
        if (moving)
            nya_raise(I, ERR_FILE,
                      "filesystem.move() won't move '%s': it is a drive root or your home folder.",
                      p);
        else
            nya_raise(I, ERR_FILE,
                      "Refusing to delete '%s'%s: it is a drive root or your home folder.", p, how);
        return true;
    case RT_CONTAINS_HOME:
        if (moving)
            nya_raise(I, ERR_FILE, "filesystem.move() won't move '%s': it contains your home folder.",
                      p);
        else
            nya_raise(I, ERR_FILE, "Refusing to delete '%s'%s: it contains your home folder.", p,
                      how);
        return true;
    case RT_CWD:
        nya_raise(I, ERR_FILE,
                  moving ? "filesystem.move() won't move the folder you're running in or one that "
                           "contains it."
                         : "filesystem.remove_dir() won't delete the folder you're running in or "
                           "one that contains it.");
        return true;
    default: return false;
    }
}

FN(fs_remove_dir) {
    FUZZ_REFUSE(I, "filesystem.remove_dir()");
    BIND("filesystem.remove_dir", 1, "p", "recursive");
    ObjStr *p;
    bool recursive = false;
    if (!path_arg(I, "filesystem.remove_dir", "p", a[0], &p)) return false;
    if (!IS_UNDEF(a[1]) && !arg_bool(I, "filesystem.remove_dir", "recursive", a[1], &recursive))
        return false;
    if (filesystem_is_bare_drive(p->chars)) return bare_drive_error(I, "filesystem.remove_dir");
    if (filesystem_is_device_path(p->chars)) return device_use_error(I, "filesystem.remove_dir");
    /* Everything is decided before anything is touched (plain or recursive: a plain rmdir of a
     * link that IS the home folder would remove it too), and only the path that was judged is
     * ever acted on. */
    char *walk;
    bool no_refs;
    int t = judge_target(p->chars, &walk, &no_refs);
    if (raise_refusal(I, t, p->chars, recursive ? REFUSE_RECURSIVE : REFUSE_PLAIN)) return false;
    if (recursive && no_refs && (t == RT_OK || t == RT_LINK)) { /* fail closed */
        free(walk);
        return nya_raise(I, ERR_FILE,
                         "filesystem.remove_dir() can't find your home folder or the current "
                         "folder, so it won't delete folders recursively.");
    }
    switch (t) {
    case RT_MISSING: return ferr(I, "remove folder", p->chars, "not found");
    case RT_UNSAFE:
        return nya_raise(I, ERR_FILE, "filesystem.remove_dir() can't safely delete '%s'.",
                         p->chars);
    case RT_CANT_OPEN: return open_error(I, p->chars);
    case RT_LINK: {
        /* still a link right before removing it, and the judged link path is what goes */
        int c = !plat_is_link(walk) ? PLAT_EBUSY : recursive ? remove_link(walk) : rmdir_link(walk);
        free(walk);
        if (c != 0) return ferr_code(I, "remove folder", p->chars, c);
        return void_result(out);
    }
    default: break;
    }
    if (!recursive) {
        int c = plat_rmdir(walk);
        free(walk);
        if (c == PLAT_ENOTEMPTY)
            return ferr(I, "remove folder", p->chars,
                        "not empty; pass recursive=awake to delete everything in it");
        if (c != 0) return ferr_code(I, "remove folder", p->chars, c);
        return void_result(out);
    }
    {
        if (path_kind(walk) != 2) {
            free(walk);
            return ferr(I, "remove folder", p->chars, "not a folder");
        }
        char *failed;
        int c = remove_tree(walk, &failed);
        free(walk);
        if (c != 0) {
            char buf[32];
            bool r = nya_raise(I, ERR_FILE, "Can't remove '%s' (%s).", failed ? failed : p->chars,
                               plat_err_text(c, buf));
            free(failed);
            return r;
        }
        return void_result(out);
    }
}

static int cmp_names(const void *x, const void *y) {
    return strcmp(*(char *const *)x, *(char *const *)y);
}

FN(fs_list_dir) {
    FUZZ_REFUSE(I, "filesystem.list_dir()");
    BIND("filesystem.list_dir", 1, "p");
    ObjStr *p;
    if (!path_arg(I, "filesystem.list_dir", "p", a[0], &p)) return false;
    int kind = path_kind(p->chars);
    if (kind == 0) return ferr(I, "list", p->chars, "not found");
    if (kind == 1) return ferr(I, "list", p->chars, "not a folder");
    char **names;
    int count;
    if (!plat_list_dir(p->chars, &names, &count))
        return ferr(I, "list", p->chars, "permission denied");
    if (count > 1) qsort(names, (size_t)count, sizeof *names, cmp_names);
    ROOT(I, a[0]);
    ObjList *l = list_new(I, 0);
    ROOT(I, V_OBJ(l));
    for (int i = 0; i < count; i++) {
        ObjStr *s = str_new(I, names[i], strlen(names[i]));
        ROOT(I, V_OBJ(s));
        list_push(I, l, V_OBJ(s));
        UNROOT(I, 1);
    }
    for (int i = 0; i < count; i++) free(names[i]);
    free(names);
    UNROOT(I, 2);
    *out = V_OBJ(l);
    return true;
}

FN(fs_copy) {
    FUZZ_REFUSE(I, "filesystem.copy()");
    BIND("filesystem.copy", 2, "src", "dst");
    ObjStr *s, *d;
    if (!path_arg(I, "filesystem.copy", "src", a[0], &s) ||
        !path_arg(I, "filesystem.copy", "dst", a[1], &d))
        return false;
    if (filesystem_is_bare_drive(s->chars) || filesystem_is_bare_drive(d->chars))
        return bare_drive_error(I, "filesystem.copy");
    if (filesystem_is_device_path(d->chars)) return device_error(I, "filesystem.copy");
    int kind = path_kind(s->chars);
    if (kind == 2)
        return ferr(I, "copy", s->chars, "is a folder; only files can be copied");
    if (kind == 0) return ferr(I, "copy", s->chars, "not found");
    if (plat_same_file(s->chars, d->chars))
        return nya_raise(I, ERR_FILE, "Can't copy '%s' onto itself.", s->chars);
    int c = path_kind(d->chars) == 2 ? PLAT_EISDIR : plat_copy_file(s->chars, d->chars);
    if (c != 0) {
        char buf[32];
        return nya_raise(I, ERR_FILE, "Can't copy '%s' to '%s' (%s).", s->chars, d->chars,
                         plat_err_text(c, buf));
    }
    return void_result(out);
}

FN(fs_move) {
    FUZZ_REFUSE(I, "filesystem.move()");
    BIND("filesystem.move", 2, "src", "dst");
    ObjStr *s, *d;
    if (!path_arg(I, "filesystem.move", "src", a[0], &s) ||
        !path_arg(I, "filesystem.move", "dst", a[1], &d))
        return false;
    if (filesystem_is_bare_drive(s->chars) || filesystem_is_bare_drive(d->chars))
        return bare_drive_error(I, "filesystem.move");
    if (filesystem_is_device_path(d->chars)) return device_error(I, "filesystem.move");
    if (filesystem_is_device_path(s->chars)) return device_use_error(I, "filesystem.move");
    /* Nothing is moved away if it is a root, the home folder, one that contains it or the folder
     * we are running in (judged in text, canonical and identity form, a link by its own identity
     * and its destination's); the path that was judged is the one that is moved. */
    char *walk;
    bool no_refs;
    int t = judge_target(s->chars, &walk, &no_refs);
    if (raise_refusal(I, t, s->chars, REFUSE_MOVE)) return false;
    if (t == RT_UNSAFE)
        return nya_raise(I, ERR_FILE, "filesystem.move() can't safely move '%s'.", s->chars);
    if (t == RT_CANT_OPEN) return open_error(I, s->chars);
    if (no_refs && walk && path_kind(walk) == 2) { /* fail closed */
        free(walk);
        return nya_raise(I, ERR_FILE,
                         "filesystem.move() can't find your home folder or the current folder, so "
                         "it won't move folders.");
    }
    int c;
    if (t == RT_MISSING || !walk) c = PLAT_ENOENT;
    else if (t == RT_LINK && !plat_is_link(walk)) c = PLAT_EBUSY;
    else if (path_kind(d->chars) == 2 && !plat_same_file(walk, d->chars)) c = PLAT_EEXIST;
    else c = plat_rename(walk, d->chars);
    free(walk);
    if (c == PLAT_EXDEV) return nya_raise(I, ERR_FILE, "Can't move a folder to another drive.");
    if (c != 0) {
        char buf[32];
        return nya_raise(I, ERR_FILE, "Can't move '%s' to '%s' (%s).", s->chars, d->chars,
                         plat_err_text(c, buf));
    }
    return void_result(out);
}

static bool dict_put(Interp *I, ObjDict *d, const char *key, Value v) {
    ROOT(I, v);
    ObjStr *k = str_intern(I, key, strlen(key));
    bool ok = table_set(I, &d->t, V_OBJ(k), v);
    UNROOT(I, 1);
    return ok;
}

FN(fs_info) {
    FUZZ_REFUSE(I, "filesystem.info()");
    BIND("filesystem.info", 1, "p");
    ObjStr *p;
    if (!path_arg(I, "filesystem.info", "p", a[0], &p)) return false;
    PlatStat st;
    int c = plat_stat(p->chars, &st);
    if (c != 0) return ferr_code(I, "get info about", p->chars, c);
    ROOT(I, a[0]);
    ObjDict *d = dict_new(I);
    ROOT(I, V_OBJ(d));
    bool ok = dict_put(I, d, "size", V_INT(st.size)) &&
              dict_put(I, d, "modified", V_FLOAT(st.modified)) &&
              dict_put(I, d, "created", V_FLOAT(st.created)) &&
              dict_put(I, d, "is_dir", V_BOOL(st.kind == 2)) &&
              dict_put(I, d, "is_file", V_BOOL(st.kind == 1));
    UNROOT(I, 2);
    *out = V_OBJ(d);
    return ok;
}

FN(fs_size) {
    FUZZ_REFUSE(I, "filesystem.size()");
    BIND("filesystem.size", 1, "p");
    ObjStr *p;
    if (!path_arg(I, "filesystem.size", "p", a[0], &p)) return false;
    PlatStat st;
    int c = plat_stat(p->chars, &st);
    if (c != 0) return ferr_code(I, "get info about", p->chars, c);
    *out = V_INT(st.size);
    return true;
}

FN(fs_cwd) {
    FUZZ_REFUSE(I, "filesystem.cwd()");
    BIND0("filesystem.cwd");
    char *s = plat_cwd();
    if (!s) return nya_raise(I, ERR_ERROR, "filesystem.cwd() couldn't find out the current folder.");
    ObjStr *r = str_new(I, s, strlen(s));
    free(s);
    *out = V_OBJ(r);
    return true;
}

FN(fs_chdir) {
    FUZZ_REFUSE(I, "filesystem.chdir()");
    BIND("filesystem.chdir", 1, "p");
    ObjStr *p;
    if (!path_arg(I, "filesystem.chdir", "p", a[0], &p)) return false;
    int c = plat_chdir(p->chars);
    if (c != 0) return ferr_code(I, "change to folder", p->chars, c);
    return void_result(out);
}

bool mod_filesystem_init(Interp *I, ObjModule *m) {
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"exists", "filesystem.exists", fs_exists},
        {"is_file", "filesystem.is_file", fs_is_file},
        {"is_dir", "filesystem.is_dir", fs_is_dir},
        {"read_text", "filesystem.read_text", fs_read_text},
        {"write_text", "filesystem.write_text", fs_write_text},
        {"append_text", "filesystem.append_text", fs_append_text},
        {"read_lines", "filesystem.read_lines", fs_read_lines},
        {"create", "filesystem.create", fs_create},
        {"delete", "filesystem.delete", fs_delete},
        {"make_dir", "filesystem.make_dir", fs_make_dir},
        {"remove_dir", "filesystem.remove_dir", fs_remove_dir},
        {"list_dir", "filesystem.list_dir", fs_list_dir},
        {"copy", "filesystem.copy", fs_copy},
        {"move", "filesystem.move", fs_move},
        {"info", "filesystem.info", fs_info},
        {"size", "filesystem.size", fs_size},
        {"cwd", "filesystem.cwd", fs_cwd},
        {"chdir", "filesystem.chdir", fs_chdir},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    /* `join` and `absolute` are the path module's own functions. */
    ObjModule *pm;
    if (!module_load(I, "path", &pm)) return false;
    static const char *const shared[] = {"join", "absolute"};
    for (size_t i = 0; i < 2; i++) {
        Value v;
        if (!module_attr_get_c(I, pm, shared[i], &v)) return false;
        if (!module_add_value(I, m, shared[i], v)) return false;
    }
    return true;
}
