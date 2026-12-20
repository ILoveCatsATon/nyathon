/* Module objects: creation, running a file's source as a module, attribute access. */
#include "modules.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "buf.h"
#include "call.h"
#include "diag.h"
#include "errors.h"
#include "gc.h"
#include "common.h"
#include "lexer.h"
#include "object.h"
#include "table.h"
#include "vm.h"
#include "parser.h"
#include "platform.h"
#include "resolver.h"
#include "fuzz_sandbox.h"

static char *dup_cstr(const char *s, size_t n) {
    char *p = malloc(size_add(n, 1));
    if (!p) buf_oom();
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

ObjModule *module_new(Interp *I, ObjStr *name, ObjStr *path) {
    ROOT(I, V_OBJ(name));
    if (!path) path = str_intern(I, "", 0);
    ROOT(I, V_OBJ(path));
    ObjModule *m = (ObjModule *)gc_alloc_obj(I, sizeof(ObjModule), OBJ_MODULE);
    UNROOT(I, 2);
    m->name = name;
    m->path = path;
    m->display = dup_cstr(path->chars, path->len);
    size_t fl = name->len + 10; /* "<module " + name + ">" */
    m->frame_name = malloc(size_add(fl, 1));
    if (!m->frame_name) buf_oom();
    snprintf(m->frame_name, fl + 1, "<module %s>", name->chars);
    table_init(&m->globals);
    table_init(&m->global_fixed);
    table_init(&m->global_types);
    m->nfixed = m->ntyped = 0;
    m->state = MOD_LOADING;
    return m;
}

ObjModule *interp_main_module(Interp *I) {
    if (!I->main_module) {
        ObjModule *m = module_new(I, str_intern(I, "main", 4), NULL);
        m->is_main = true;
        I->main_module = m; /* a root: it must stay reachable while other modules run */
        if (!I->module) I->module = m;
    }
    return I->main_module;
}

void module_enter(Interp *I, ObjModule *m, ModuleSwap *saved) {
    saved->module = I->module;
    saved->file = I->cur_file;
    saved->src = I->cur_src;
    saved->src_len = I->cur_src_len;
    if (!m) return;
    I->module = m;
    I->cur_file = m->display;
    I->cur_src = m->code;
    I->cur_src_len = m->code_len;
}

void module_leave(Interp *I, const ModuleSwap *saved) {
    I->module = saved->module;
    I->cur_file = saved->file;
    I->cur_src = saved->src;
    I->cur_src_len = saved->src_len;
}

void module_mark(Interp *I, ObjModule *m) {
    gc_mark_obj(I, (Obj *)m->name);
    gc_mark_obj(I, (Obj *)m->path);
    table_mark(I, &m->globals);
    table_mark(I, &m->global_fixed);
    table_mark(I, &m->global_types);
}

void module_free(Interp *I, ObjModule *m) {
    free(m->display);
    free(m->frame_name);
    free(m->src);
    if (m->arena) arena_free(m->arena);
    table_free(I, &m->globals);
    table_free(I, &m->global_fixed);
    table_free(I, &m->global_types);
}

/* A static error (lexer, parser, resolver) of an imported file becomes a runtime error of
 * the same kind at the same place. */
static void static_to_runtime(Interp *I, const Diag *d) {
    int kind = ERR_SYNTAX;
    for (int k = 0; k < ERR_KIND_COUNT; k++)
        if (strcmp(error_kind_name(k), d->kind) == 0) kind = k;
    Node at;
    memset(&at, 0, sizeof at);
    at.line = d->line;
    at.col = d->col;
    at.span = d->span < 1 ? 1 : d->span;
    Node *saved = I->cur_node;
    I->cur_node = &at;
    nya_raise(I, kind, "%s", d->message);
    if (d->hint[0]) nya_hint(I, "%s", d->hint);
    I->cur_node = saved;
}

static void import_push(Interp *I, ObjModule *m) {
    if (I->nimport == I->import_cap) {
        I->import_cap = I->import_cap ? I->import_cap * 2 : 8;
        I->import_stack =
            realloc(I->import_stack, size_mul((size_t)I->import_cap, sizeof(ObjModule *)));
        if (!I->import_stack) buf_oom();
    }
    I->import_stack[I->nimport++] = m;
}

static void import_pop(Interp *I) {
    if (I->nimport > 0) I->nimport--;
}

void module_main_begin(Interp *I, ObjModule *m) {
    m->state = MOD_LOADING;
    I->nimport = 0; /* the main script is entry 0 */
    import_push(I, m);
    if (m->path && m->path->len > 0) { /* a module adopting the main script finds it */
        char *key = plat_path_key(m->path->chars);
        if (!key) key = dup_cstr(m->path->chars, m->path->len);
        ObjStr *ks = str_new(I, key, strlen(key));
        ROOT(I, V_OBJ(ks));
        table_set(I, &I->modules, V_OBJ(ks), V_OBJ(m));
        UNROOT(I, 1);
        free(key);
    }
}

void module_main_end(Interp *I, ObjModule *m) {
    if (m->path && m->path->len > 0) {
        char *key = plat_path_key(m->path->chars);
        if (!key) key = dup_cstr(m->path->chars, m->path->len);
        ObjStr *ks = str_new(I, key, strlen(key));
        ROOT(I, V_OBJ(ks));
        bool had;
        table_delete(I, &I->modules, V_OBJ(ks), &had);
        UNROOT(I, 1);
        free(key);
    }
    I->nimport = 0;
}

bool module_exec_source(Interp *I, ObjModule *m, char *src, size_t len, bool push_frame) {
    NYA_ASSERT(m->src == NULL); /* a module runs its source once */
    m->src = src;
    m->src_len = len;
    m->code = src;
    m->code_len = len;
    import_push(I, m); /* popped on every exit below */

    ModuleSwap sw;
    module_enter(I, m, &sw);
    ObjEnv *saved_env = I->env;
    Node *saved_node = I->cur_node;
    Node *saved_program = I->program;
    int saved_frames = I->nframes;
    I->env = NULL; /* a module's top level has no env: every name there is global */
    if (I->nframes > 0 || push_frame)
        call_frame_push(I, m->frame_name, m->display, saved_node);

    bool ok = false;
    TokenList toks;
    Diag err;
    if (!lex_source(src, len, m->display, &toks, &err)) {
        static_to_runtime(I, &err);
    } else {
        Arena *arena = arena_new();
        Node *prog = parse_program(&toks, src, len, m->display, arena, &err);
        tokens_free(&toks);
        if (!prog || !resolve_program(prog, m->display, &err, arena)) {
            arena_free(arena);
            static_to_runtime(I, &err);
        } else {
            m->arena = arena;
            m->program = prog;
            I->program = prog;
            Value ret = V_VOID;
            const char *label = NULL;
            ok = (vm_enabled(I) ? vm_run_module(I, prog, &ret) : exec_stmt(I, prog, &ret, &label)) != EXEC_ERROR;
            if (I->ndefers > 0 && I->defers[I->ndefers - 1].frame >= I->nframes)
                ok = defers_run(I, I->nframes, !ok) && ok; /* this module's top-level defers */
        }
    }
    I->nframes = saved_frames;
    I->program = saved_program;
    I->env = saved_env;
    module_leave(I, &sw);
    import_pop(I);
    if (ok) {
        I->cur_node = saved_node;
        m->state = MOD_READY;
    }
    return ok;
}

/* ---- attributes ---- */

bool module_attr_get(Interp *I, ObjModule *m, ObjStr *name, Value *out) {
    return module_attr_get_c(I, m, name->chars, out);
}

bool module_attr_get_c(Interp *I, ObjModule *m, const char *nm, Value *out) {
    size_t nlen = strlen(nm);
    Value *v = table_get_str(&m->globals, nm, nlen, str_hash_bytes(nm, nlen));
    if (v) {
        if (IS_UNDEF(*v))
            return nya_raise(I, ERR_ATTRIBUTE, "'%s' of module %s has no value yet.", nm,
                             m->name->chars);
        *out = *v;
        return true;
    }
    const Table *t = &m->globals;
    const char **cands = malloc(size_mul((size_t)(t->count ? t->count : 1), sizeof(char *)));
    if (!cands) buf_oom();
    int n = 0;
    for (int i = 0; i < t->count; i++)
        if (!t->entries[i].deleted && IS_STR(t->entries[i].key))
            cands[n++] = AS_STR(t->entries[i].key)->chars;
    const char *best = n ? closest_name(nm, cands, n) : NULL;
    if (best)
        nya_raise(I, ERR_ATTRIBUTE, "Module %s has no attribute '%s'. Did you mean '%s'?",
                  m->name->chars, nm, best);
    else
        nya_raise(I, ERR_ATTRIBUTE, "Module %s has no attribute '%s'.", m->name->chars,
                  nm);
    free(cands);
    return false;
}

bool module_attr_set(Interp *I, ObjModule *m, const char *name) {
    return nya_raise(I, ERR_TYPE, "Can't change '%s' of module %s from outside it.", name,
                     m->name->chars);
}

/* ---- adopt: registry, search, cache, binding ---- */

/* Built-in modules (stdlib tasks add entries). */
static const BuiltinModule BUILTIN_MODULES[] = {
    { "math", mod_math_init },
    { "random", mod_random_init },
    { "time", mod_time_init },
    { "string", mod_string_init },
    { "path", mod_path_init },
    { "os", mod_os_init },
    { "filesystem", mod_filesystem_init },
    { "collections", mod_collections_init },
    { "statistics", mod_statistics_init },
    { "json", mod_json_init },
    { "regex", mod_regex_init },
    { "testing", mod_testing_init },
    { "gui", mod_gui_init },
    { "zoomies", mod_zoomies_init },
    { NULL, NULL },
};

bool module_add_value(Interp *I, ObjModule *m, const char *name, Value v) {
    ROOT(I, v);
    ObjStr *k = str_intern(I, name, strlen(name));
    bool ok = table_set(I, &m->globals, V_OBJ(k), v);
    UNROOT(I, 1);
    return ok;
}

bool module_add_fn(Interp *I, ObjModule *m, const char *name, const char *qualname, NativeFn fn) {
    ObjNative *n = native_new(I, qualname, fn, 0, -1); /* the natives validate with args_bind */
    return module_add_value(I, m, name, V_OBJ(n));
}

const BuiltinModule *module_builtin_list(void) { return BUILTIN_MODULES; }

static const BuiltinModule *find_builtin(const char *name) {
    for (const BuiltinModule *b = BUILTIN_MODULES; b->name; b++)
        if (strcmp(b->name, name) == 0) return b;
    return NULL;
}

#if NYA_WINDOWS
#define NATIVE_SEP '\\'
#define PATH_LIST_SEP ';'
#else
#define NATIVE_SEP '/'
#define PATH_LIST_SEP ':'
#endif

static bool is_sep(char c) {
#if NYA_WINDOWS
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

static char *join_path(const char *dir, char sep, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    bool need = dl > 0 && !is_sep(dir[dl - 1]);
    char *s = malloc(size_add(size_add(dl, nl), 2));
    if (!s) buf_oom();
    memcpy(s, dir, dl);
    if (need) s[dl++] = sep;
    memcpy(s + dl, name, nl + 1);
    return s;
}

/* One folder of the search path: `dir` as it is shown in messages and module displays ("" = the
 * cwd), `sep` the separator used to join names onto it; `real` the same folder as it is read
 * (absolute when known, names joined with NATIVE_SEP). They differ for the importer's own folder:
 * its display can be relative, and a relative text means another folder after a chdir. */
typedef struct SearchDir {
    char *dir;
    char *real;
    char sep;
} SearchDir;

typedef struct SearchPath {
    SearchDir *items;
    int count, cap;
} SearchPath;

/* `real` NULL = the same text as `dir`. Takes ownership of both. */
static void sp_add(SearchPath *sp, char *dir, char *real, char sep) {
    if (sp->count == sp->cap) {
        sp->cap = sp->cap ? sp->cap * 2 : 8;
        sp->items = realloc(sp->items, size_mul((size_t)sp->cap, sizeof(SearchDir)));
        if (!sp->items) buf_oom();
    }
    sp->items[sp->count].dir = dir;
    sp->items[sp->count].real = real ? real : dup_cstr(dir, strlen(dir));
    sp->items[sp->count].sep = sep;
    sp->count++;
}

static void sp_free(SearchPath *sp) {
    for (int i = 0; i < sp->count; i++) {
        free(sp->items[i].dir);
        free(sp->items[i].real);
    }
    free(sp->items);
}

/* The folder part of a file path, malloc'd ("/x.nya" -> "/", "C:\x.nya" -> "C:\"), or NULL
 * when it has no separator. *sep = the separator found. */
static char *folder_of(const char *file, char *sep) {
    size_t dl = strlen(file);
    for (size_t i = dl; i > 0; i--)
        if (is_sep(file[i - 1])) {
            size_t cut = i - 1;
            if (sep) *sep = file[cut];
            if (cut == 0) cut = 1;                    /* "/x.nya" -> "/" */
            else if (file[cut - 1] == ':') cut++;     /* "C:\x.nya" -> "C:\" */
            return dup_cstr(file, cut);
        }
    return NULL;
}

/* The importing file's folder (a snippet or a module without a file: the cwd), each
 * NYATHON_PATH entry, then the install lib folder. The importer's folder is READ from its
 * absolute `path` (fixed when it was loaded, so a later chdir can't change it) and SHOWN as the
 * folder of its display text. */
static void sp_build(Interp *I, SearchPath *sp) {
    ObjModule *imp = I->module;
    char sep = NATIVE_SEP;
    char *shown = NULL, *real = NULL;
    if (imp && imp == I->main_module && I->load_real) { /* REPL :load: the loaded file's folder */
        shown = folder_of(I->load_shown, &sep);
        real = folder_of(I->load_real, NULL);
    } else if (imp && imp->path->len > 0) {
        if (imp->display) shown = folder_of(imp->display, &sep);
        real = folder_of(imp->path->chars, NULL);
    }
    if (real && imp) { /* POSIX: a script run through a symlink searches its target's folder */
        const char *file = imp == I->main_module && I->load_real ? I->load_real : imp->path->chars;
        char *rf = plat_real_file_path(file);
        char *rd = rf ? folder_of(rf, NULL) : NULL;
        free(rf);
        if (rd) {
            if (strcmp(rd, real) != 0) { /* a link was followed: show the real folder too (like sys.path[0]) */
                free(shown);
                shown = dup_cstr(rd, strlen(rd));
                sep = NATIVE_SEP;
            }
            free(real);
            real = rd;
        }
    }
    if (!shown) shown = dup_cstr("", 0);
    sp_add(sp, shown, real, sep);

    char *env = plat_getenv("NYATHON_PATH");
    if (env) {
        const char *s = env;
        while (*s) {
            const char *e = s;
            while (*e && *e != PATH_LIST_SEP) e++;
            if (e > s) {
                char *one = dup_cstr(s, (size_t)(e - s));
                char *abs = plat_abs_path(one);
                if (abs) {
                    free(one);
                    one = abs;
                }
                sp_add(sp, one, NULL, NATIVE_SEP);
            }
            s = *e ? e + 1 : e;
        }
        free(env);
    }

    char *exe = plat_exe_dir();
    if (exe) {
#if NYA_WINDOWS
        sp_add(sp, join_path(exe, NATIVE_SEP, "lib"), NULL, NATIVE_SEP);
#else
        char *up = join_path(exe, NATIVE_SEP, "../lib");
        sp_add(sp, join_path(up, NATIVE_SEP, "nyathon"), NULL, NATIVE_SEP);
        free(up);
#endif
        free(exe);
    }
}

/* `x.nya` beats `x/_index.nya` inside one folder. Returns the path as shown (malloc'd) or NULL;
 * *real = the same file as it is read (malloc'd, only when found). */
static char *find_in_dir(const SearchDir *d, const char *name, char **real) {
    size_t nl = strlen(name);
    char *fname = malloc(size_add(nl, 5));
    if (!fname) buf_oom();
    memcpy(fname, name, nl);
    memcpy(fname + nl, ".nya", 5);
    char *rpath = join_path(d->real, NATIVE_SEP, fname);
    if (plat_path_kind(rpath) == 1) {
        char *path = join_path(d->dir, d->sep, fname);
        free(fname);
        *real = rpath;
        return path;
    }
    free(fname);
    free(rpath);
    char *rsub = join_path(d->real, NATIVE_SEP, name);
    char *ridx = join_path(rsub, NATIVE_SEP, "_index.nya");
    free(rsub);
    if (plat_path_kind(ridx) == 1) {
        char *sub = join_path(d->dir, d->sep, name);
        char *idx = join_path(sub, d->sep, "_index.nya");
        free(sub);
        *real = ridx;
        return idx;
    }
    free(ridx);
    return NULL;
}

/* ---- the unknown-module error ---- */

static void to_native_sep(char *s) {
    for (; *s; s++)
        if (is_sep(*s)) *s = NATIVE_SEP;
}

static bool ends_with(const char *s, const char *suffix) {
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && strcmp(s + a - b, suffix) == 0;
}

typedef struct NameList {
    char **items;
    int count, cap;
} NameList;

static void nl_add(NameList *l, char *s) {
    if (l->count == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 32;
        l->items = realloc(l->items, size_mul((size_t)l->cap, sizeof(char *)));
        if (!l->items) buf_oom();
    }
    l->items[l->count++] = s;
}

/* `.nya` stems and sub-folders of one folder ("" = the cwd), each prefixed with `prefix`
 * ("" or "games."); `_index` is not a name. */
static void dir_candidates(const char *dirname, char sep, const char *prefix, NameList *out) {
    const char *dir = dirname[0] ? dirname : ".";
    char **names;
    int cnt;
    if (!plat_list_dir(dir, &names, &cnt)) return;
    size_t pl = strlen(prefix);
    for (int k = 0; k < cnt; k++) {
        const char *nm = names[k];
        char *stem = NULL;
        if (ends_with(nm, ".nya") && strlen(nm) > 4) {
            stem = dup_cstr(nm, strlen(nm) - 4);
        } else {
            char *full = join_path(dir, sep, nm);
            if (plat_path_kind(full) == 2) stem = dup_cstr(nm, strlen(nm));
            free(full);
        }
        if (stem && strcmp(stem, "_index") != 0) {
            char *withp = malloc(size_add(pl, strlen(stem) + 1));
            if (!withp) buf_oom();
            memcpy(withp, prefix, pl);
            strcpy(withp + pl, stem);
            nl_add(out, withp);
        }
        free(stem);
        free(names[k]);
    }
    free(names);
}

/* Names someone may have meant: built-in modules, `.nya` stems and sub-folders of the searched
 * folders. */
static void candidate_names(const SearchPath *sp, NameList *out, bool with_builtins) {
    for (const BuiltinModule *b = BUILTIN_MODULES; with_builtins && b->name; b++)
        nl_add(out, dup_cstr(b->name, strlen(b->name)));
    for (int i = 0; i < sp->count && out->count < 5000; i++)
        dir_candidates(sp->items[i].real, NATIVE_SEP, "", out);
}

static void nl_free(NameList *l) {
    for (int i = 0; i < l->count; i++) free(l->items[i]);
    free(l->items);
}

#define IMPORT_MSG_MAX 499

/* `no module named 'NAME'. Did you mean 'BEST'? Searched: A, B, ...`, cut to 499 bytes with
 * "..." at a character boundary. `searched` entries are shown as they are (native separators
 * already); `with_builtins` puts "built-in modules" first. Returns the message in *out (Buf). */
void import_missing_message(Buf *b, const char *name, const char *best, bool with_builtins,
                            const char *const *searched, int nsearched) {
    if (best && strcmp(best, name) == 0) best = NULL; /* never "did you mean" the typed name */
    buf_appendf(b, "no module named '%s'.", name);
    if (best) buf_appendf(b, " Did you mean '%s'?", best);
    buf_appendf(b, " Searched:");
    bool first = true;
    if (with_builtins) {
        buf_appendf(b, " built-in modules");
        first = false;
    }
    for (int i = 0; i < nsearched; i++) {
        buf_appendf(b, first ? " %s" : ", %s", searched[i]);
        first = false;
    }
    if (b->len > IMPORT_MSG_MAX) {
        size_t cut = IMPORT_MSG_MAX - 3;
        while (cut > 0 && ((unsigned char)b->data[cut] & 0xC0) == 0x80) cut--;
        b->len = cut;
        buf_append(b, "...", 3);
    }
    buf_append(b, "", 1); /* NUL */
}

static bool raise_missing(Interp *I, const char *name, const char *best, bool with_builtins,
                          char **searched, int nsearched) {
    Buf b;
    buf_init(&b);
    import_missing_message(&b, name, best, with_builtins, (const char *const *)searched,
                           nsearched);
    nya_raise(I, ERR_IMPORT, "%s", b.data);
    buf_free(&b);
    return false;
}

/* Every searched folder shown with native separators; the caller frees the array and strings. */
static char **shown_dirs(const SearchPath *sp) {
    char **v = malloc(size_mul((size_t)(sp->count ? sp->count : 1), sizeof(char *)));
    if (!v) buf_oom();
    for (int i = 0; i < sp->count; i++) {
        const char *d = sp->items[i].dir[0] ? sp->items[i].dir : ".";
        v[i] = dup_cstr(d, strlen(d));
        to_native_sep(v[i]);
    }
    return v;
}

static void free_strs(char **v, int n) {
    for (int i = 0; i < n; i++) free(v[i]);
    free(v);
}

/* No module `name` anywhere on the search path. `rest` (".snake" of "games.snake" or "") is
 * put back after the best guess for the first part `head`. */
static bool raise_unknown_module(Interp *I, const char *head, const char *rest,
                                 const SearchPath *sp) {
    NameList cands = { 0 };
    bool plain = rest[0] == '\0'; /* a dotted name never lists built-in modules (no packages) */
    candidate_names(sp, &cands, plain);
    const char *best =
        cands.count ? closest_name(head, (const char **)cands.items, cands.count) : NULL;
    char *full = dup_cstr(head, strlen(head));
    char *bestfull = NULL;
    size_t rl = strlen(rest);
    if (rl) {
        full = realloc(full, size_add(strlen(head), rl + 1));
        if (!full) buf_oom();
        strcpy(full + strlen(head), rest);
    }
    if (best) {
        bestfull = malloc(size_add(strlen(best), rl + 1));
        if (!bestfull) buf_oom();
        strcpy(bestfull, best);
        strcat(bestfull, rest);
    }
    char **shown = shown_dirs(sp);
    raise_missing(I, full, bestfull, plain, shown, sp->count);
    free_strs(shown, sp->count);
    free(full);
    free(bestfull);
    nl_free(&cands);
    return false;
}

/* `games.snak` is not inside the package folder `pkgdir` (as shown; `pkgreal` as read). */
static bool raise_missing_in_package(Interp *I, const char *dotted_prefix, const char *prefix_dot,
                                     const char *pkgdir, const char *pkgreal) {
    NameList cands = { 0 };
    dir_candidates(pkgreal, NATIVE_SEP, prefix_dot, &cands);
    const char *best =
        cands.count ? closest_name(dotted_prefix, (const char **)cands.items, cands.count) : NULL;
    char *shown = dup_cstr(pkgdir, strlen(pkgdir));
    to_native_sep(shown);
    raise_missing(I, dotted_prefix, best, false, &shown, 1);
    free(shown);
    nl_free(&cands);
    return false;
}

/* ---- the cache ---- */

static ObjModule *cache_find(Interp *I, const char *key) {
    size_t kl = strlen(key);
    Value *v = table_get_str(&I->modules, key, kl, str_hash_bytes(key, kl));
    return v && IS_MODULE(*v) ? AS_MODULE(*v) : NULL;
}

static void graveyard_add(Interp *I, ObjModule *m) {
    if (!I->module_graveyard) I->module_graveyard = list_new(I, 4);
    list_push(I, I->module_graveyard, V_OBJ(m));
}

static bool load_builtin(Interp *I, const BuiltinModule *b, ObjModule **out) {
    char *key = malloc(size_add(strlen(b->name), 9));
    if (!key) buf_oom();
    sprintf(key, "builtin:%s", b->name);
    ObjModule *hit = cache_find(I, key);
    if (hit) {
        free(key);
        *out = hit;
        return true;
    }
    ObjStr *keystr = str_new(I, key, strlen(key));
    ROOT(I, V_OBJ(keystr));
    free(key);
    ObjModule *m = module_new(I, str_intern(I, b->name, strlen(b->name)), NULL);
    ROOT(I, V_OBJ(m));
    m->is_builtin = true;
    bool ok = b->init(I, m); /* a failing init caches nothing */
    if (ok) {
        m->state = MOD_READY;
        ok = table_set(I, &I->modules, V_OBJ(keystr), V_OBJ(m));
    }
    UNROOT(I, 2);
    if (ok) *out = m;
    return ok;
}

/* A cache hit on a module that is still running its top level. The message lists
 * the import stack (main first) and then the module hit. */
static bool raise_cycle(Interp *I, const ObjModule *hit) {
    Buf b;
    buf_init(&b);
    buf_appendf(&b, "circular import: ");
    for (int i = 0; i < I->nimport; i++)
        buf_appendf(&b, "%s \xE2\x86\x92 ", I->import_stack[i]->display);
    buf_appendf(&b, "%s", hit->display);
    buf_append(&b, "", 1);
    nya_raise(I, ERR_IMPORT, "%s", b.data);
    buf_free(&b);
    return false;
}

static bool is_index_file(const char *path) {
    size_t n = strlen(path);
    const char *base = "_index.nya";
    size_t bl = strlen(base);
    return n >= bl && strcmp(path + n - bl, base) == 0 && (n == bl || is_sep(path[n - bl - 1]));
}

/* A found file: cached by absolute path (case folded on Windows), else read, cached BEFORE it
 * runs and run. A hit on a module still running is a circular import, except when `allow_loading`
 * (a package whose own `_index.nya` adopts one of its sub-modules, `adopt games.snake` while
 * `games` runs: the package is only the way to the sub-module, not what is adopted). */
static bool load_file(Interp *I, const char *name, const char *found, const char *real,
                      bool allow_loading, ObjModule **out) {
    FUZZ_REFUSE(I, "importing a module from a file");
    char *abs = plat_abs_path(real); /* `found` is only what is shown; `real` is what is read */
    if (!abs) abs = dup_cstr(real, strlen(real));
    char *key = plat_path_key(abs);
    if (!key) key = dup_cstr(abs, strlen(abs));
    ObjModule *hit = cache_find(I, key);
    if (hit) {
        free(abs);
        free(key);
        if (hit->state == MOD_LOADING && !(allow_loading && hit == I->module)) return raise_cycle(I, hit);
        *out = hit;
        return true;
    }
    size_t len = 0;
    char *src = plat_read_file(abs, &len);
    if (!src) {
        free(abs);
        free(key);
        return nya_raise(I, ERR_IMPORT, "Can't read the module file '%s'.", found);
    }
    if (len >= 3 && (unsigned char)src[0] == 0xEF && (unsigned char)src[1] == 0xBB &&
        (unsigned char)src[2] == 0xBF) { /* skip a BOM like the main script does */
        memmove(src, src + 3, len - 3 + 1);
        len -= 3;
    }
    ObjStr *keystr = str_new(I, key, strlen(key));
    ROOT(I, V_OBJ(keystr));
    ObjStr *pathstr = str_new(I, abs, strlen(abs));
    ROOT(I, V_OBJ(pathstr));
    ObjModule *m = module_new(I, str_intern(I, name, strlen(name)), pathstr);
    ROOT(I, V_OBJ(m));
    m->is_package = is_index_file(found);
    free(m->display);
    m->display = dup_cstr(found, strlen(found)); /* shown as it was found */
    free(abs);
    free(key);
    bool ok = table_set(I, &I->modules, V_OBJ(keystr), V_OBJ(m));
    if (!ok) {
        free(src);
    } else {
        ok = module_exec_source(I, m, src, len, true); /* pushes/pops I->import_stack */
        if (!ok) {
            /* not cached, but alive: err_file/err_src/functions borrow its strings */
            bool had_key;
            table_delete(I, &I->modules, V_OBJ(keystr), &had_key);
            graveyard_add(I, m);
        }
    }
    UNROOT(I, 3);
    if (ok) *out = m;
    return ok;
}

/* A package folder without `_index.nya`: an empty module, cached by the folder's path. */
static bool load_bare_package(Interp *I, const char *name, const char *dir, ObjModule **out) {
    FUZZ_REFUSE(I, "importing a module from a folder");
    char *abs = plat_abs_path(dir);
    if (!abs) abs = dup_cstr(dir, strlen(dir));
    char *key = plat_path_key(abs);
    if (!key) key = dup_cstr(abs, strlen(abs));
    ObjModule *hit = cache_find(I, key);
    if (hit) {
        free(abs);
        free(key);
        *out = hit;
        return true;
    }
    ObjStr *keystr = str_new(I, key, strlen(key));
    ROOT(I, V_OBJ(keystr));
    ObjStr *pathstr = str_new(I, abs, strlen(abs));
    ROOT(I, V_OBJ(pathstr));
    ObjModule *m = module_new(I, str_intern(I, name, strlen(name)), pathstr);
    ROOT(I, V_OBJ(m));
    m->is_package = true;
    m->state = MOD_READY;
    free(abs);
    free(key);
    bool ok = table_set(I, &I->modules, V_OBJ(keystr), V_OBJ(m));
    UNROOT(I, 3);
    if (ok) *out = m;
    return ok;
}

/* The package folder `dir` (as shown; `real` as read) as a module called `name`: its
 * `_index.nya`, else a bare package. */
static bool load_package(Interp *I, const char *name, const char *dir, const char *real, char sep,
                         bool allow_loading, ObjModule **out) {
    char *ridx = join_path(real, NATIVE_SEP, "_index.nya");
    bool ok;
    if (plat_path_kind(ridx) == 1) {
        char *idx = join_path(dir, sep, "_index.nya");
        ok = load_file(I, name, idx, ridx, allow_loading, out);
        free(idx);
    } else {
        ok = load_bare_package(I, name, real, out);
    }
    free(ridx);
    return ok;
}

/* `child` becomes attribute `part` of the package; it replaces a value of that name the package
 * defined itself (like Python: the sub-module wins once it is loaded). */
static bool attach_child(Interp *I, ObjModule *parent, const char *part, ObjModule *child) {
    size_t pl = strlen(part);
    ROOT(I, V_OBJ(child));
    ObjStr *k = str_intern(I, part, pl);
    ROOT(I, V_OBJ(k));
    bool ok = table_set(I, &parent->globals, V_OBJ(k), V_OBJ(child));
    UNROOT(I, 2);
    return ok;
}

/* Cuts the last `steps` components off `d` in place ("a/b/c.nya", 2 -> "a"); *sep = the last
 * separator cut. False when `d` runs out of separators first. With `to_cwd`, a last cut that
 * takes the whole rest leaves "" (the cwd: "c.nya", 1 -> ""), which is how a bare display is
 * shown. */
static bool cut_components(char *d, int steps, char *sep, bool to_cwd) {
    for (int k = 0; k < steps; k++) {
        size_t i = strlen(d);
        while (i > 0 && !is_sep(d[i - 1])) i--;
        if (i == 0) {
            if (!to_cwd || k != steps - 1 || d[0] == '\0') return false;
            d[0] = '\0';
            return true;
        }
        *sep = d[i - 1];
        d[i - 1] = '\0';
    }
    return true;
}

/* The importer's folder `steps - 1` levels up, as shown (*dir, from its display; the real text
 * when the display has too few folders) and as read (*real, from its absolute path). */
static bool importer_folder(ObjModule *im, int steps, char **dir, char **real, char *sep) {
    char *r = dup_cstr(im->path->chars, im->path->len);
    char rs = NATIVE_SEP;
    if (!cut_components(r, steps, &rs, false)) {
        free(r);
        return false;
    }
    char *d = im->display ? dup_cstr(im->display, strlen(im->display)) : NULL;
    char ds = NATIVE_SEP;
    if (!d || !cut_components(d, steps, &ds, true)) {
        free(d);
        d = dup_cstr(r, strlen(r));
        ds = NATIVE_SEP;
    }
    *dir = d;
    *real = r;
    *sep = ds;
    return true;
}

/* When the importer is part of package `head` (it is `head/_index.nya` or a module
 * named `head.*`), `head` is found from that package's own folder, so `adopt games.snake` works
 * from anywhere inside games/ without NYATHON_PATH. *dir and *real = the package folder as shown and
 * as read (malloc'd); the folder name is judged on the real (absolute) path. */
static bool importer_package_dir(Interp *I, const char *head, char **dir, char **real,
                                 char *sep) {
    ObjModule *im = I->module;
    if (!im || im->path->len == 0) return false;
    const char *nm = im->name->chars;
    const char *dot = strchr(nm, '.');
    size_t topl = dot ? (size_t)(dot - nm) : strlen(nm);
    if (topl != strlen(head) || strncmp(nm, head, topl) != 0) return false;
    if (!im->is_package && !dot) return false; /* a plain module called like the package */
    int dots = 0;
    for (const char *c = nm; *c; c++)
        if (*c == '.') dots++;
    int up = im->is_package ? dots : dots - 1;
    char *d, *r;
    char s;
    if (!importer_folder(im, up + 1, &d, &r, &s)) return false; /* the file's folder, then `up` */
    const char *base = r;
    for (const char *c = r; *c; c++)
        if (is_sep(*c)) base = c + 1;
    if (strcmp(base, head) != 0) {
        free(d);
        free(r);
        return false;
    }
    *dir = d;
    *real = r;
    *sep = s;
    return true;
}

/* Last component of a folder text ("" when there is none). */
static const char *folder_base(const char *dir) {
    size_t n = strlen(dir);
    while (n > 0 && is_sep(dir[n - 1])) n--;
    size_t i = n;
    while (i > 0 && !is_sep(dir[i - 1])) i--;
    return dir + i; /* not NUL-terminated at n: callers compare with strncmp */
}

static bool folder_base_is(const char *dir, const char *name) {
    const char *b = folder_base(dir);
    size_t n = strlen(dir);
    while (n > 0 && is_sep(dir[n - 1])) n--;
    size_t bl = (size_t)(dir + n - b);
    return bl == strlen(name) && strncmp(b, name, bl) == 0;
}

/* Same for a module adopted by its plain name from inside the package folder (`adopt snake` in
 * games/_index.nya makes a module called `snake`): its folder is the package `head` when that
 * folder has an `_index.nya`. Judged on the real (absolute) folder. */
static bool importer_folder_package(Interp *I, const char *head, char **dir, char **real,
                                    char *sep) {
    ObjModule *im = I->module;
    if (!im || im->path->len == 0) return false;
    char *d, *r;
    char s;
    if (!importer_folder(im, 1, &d, &r, &s)) return false;
    char *idx = join_path(r, NATIVE_SEP, "_index.nya");
    bool ok = folder_base_is(r, head) && plat_path_kind(idx) == 1;
    free(idx);
    if (!ok) {
        free(d);
        free(r);
        return false;
    }
    *dir = d;
    *real = r;
    *sep = s;
    return true;
}

/* `base` + ".nya", malloc'd. */
static char *with_nya(const char *base) {
    char *f = malloc(size_add(strlen(base), 5));
    if (!f) buf_oom();
    sprintf(f, "%s.nya", base);
    return f;
}

/* Packages: `a.b.c` -> the first search folder D with a folder `D/a` gives package `a`
 * (D/a/_index.nya or bare), then D/a/b.nya (else the folder D/a/b as a package) as `a.b`, set as
 * attribute `b` of `a`, and so on. *root = `a`, *leaf = the last one. Every folder is carried
 * twice: as shown (`pkgdir`, for displays and messages) and as read (`pkgreal`). */
static bool load_dotted(Interp *I, const char *dotted, const SearchPath *sp, ObjModule **leaf,
                        ObjModule **root) {
    const char *end = strchr(dotted, '.'); /* end of the current part */
    char *head = dup_cstr(dotted, (size_t)(end - dotted));
    if (find_builtin(head)) {
        nya_raise(I, ERR_IMPORT, "'%s' is a built-in module, not a package.", head);
        free(head);
        return false;
    }
    char *pkgdir = NULL, *pkgreal = NULL;
    char sep = NATIVE_SEP;
    if (!importer_package_dir(I, head, &pkgdir, &pkgreal, &sep) &&
        !importer_folder_package(I, head, &pkgdir, &pkgreal, &sep)) {
        pkgdir = pkgreal = NULL;
        for (int i = 0; i < sp->count && !pkgdir; i++) {
            char *r = join_path(sp->items[i].real, NATIVE_SEP, head);
            if (plat_path_kind(r) == 2) {
                pkgreal = r;
                pkgdir = join_path(sp->items[i].dir, sp->items[i].sep, head);
                sep = sp->items[i].sep;
            } else {
                free(r);
            }
        }
    }
    if (!pkgdir) {
        for (int i = 0; i < sp->count; i++) { /* head.nya is a plain module, not a package */
            char *r = join_path(sp->items[i].real, NATIVE_SEP, head);
            char *f = with_nya(r);
            free(r);
            bool is_file = plat_path_kind(f) == 1;
            free(f);
            if (is_file) {
                nya_raise(I, ERR_IMPORT,
                          "'%s' is a module, not a package, so '%s' can't be inside it.", head,
                          dotted);
                free(head);
                return false;
            }
        }
        bool r = raise_unknown_module(I, head, end, sp);
        if (sp->count > 0 && folder_base_is(sp->items[0].real, head)) {
            const char *next = end + 1;
            const char *nend = strchr(next, '.');
            nya_hint(I, "Inside the %s folder, adopt its files by their own name: adopt %.*s.",
                     head, (int)(nend ? (size_t)(nend - next) : strlen(next)), next);
        }
        free(head);
        return r;
    }
    ObjModule *cur = NULL;
    /* only the package running its own `_index.nya` may be reached while it loads */
    bool ok = load_package(I, head, pkgdir, pkgreal, sep, true, &cur);
    free(head);
    if (ok) {
        *root = cur;
        *leaf = cur;
    }
    while (ok && end) {
        const char *part = end + 1;
        end = strchr(part, '.');
        size_t pl = end ? (size_t)(end - part) : strlen(part);
        size_t prefix_len = (size_t)(part - dotted) + pl;
        char *pname = dup_cstr(part, pl);
        char *prefix = dup_cstr(dotted, prefix_len);
        ObjModule *child = NULL;
        char *file = join_path(pkgdir, sep, pname);
        char *rfile = join_path(pkgreal, NATIVE_SEP, pname);
        char *nya = with_nya(file), *rnya = with_nya(rfile);
        if (plat_path_kind(rnya) == 1) {
            if (end)
                ok = nya_raise(I, ERR_IMPORT,
                               "'%s' is a module, not a package, so '%s' can't be inside it.",
                               prefix, dotted);
            else
                ok = load_file(I, prefix, nya, rnya, false, &child);
            free(file);
            free(rfile);
        } else if (plat_path_kind(rfile) == 2) {
            ok = load_package(I, prefix, file, rfile, sep, end != NULL, &child);
            free(pkgdir);
            free(pkgreal);
            pkgdir = file;
            pkgreal = rfile;
        } else {
            char *pdot = malloc(size_add(prefix_len, 2));
            if (!pdot) buf_oom();
            snprintf(pdot, prefix_len + 2, "%.*s", (int)(part - dotted), dotted); /* "a.b." */
            ok = raise_missing_in_package(I, prefix, pdot, pkgdir, pkgreal);
            free(pdot);
            free(file);
            free(rfile);
        }
        free(nya);
        free(rnya);
        if (ok) {
            ok = attach_child(I, cur, pname, child);
            cur = child;
            *leaf = child;
        }
        free(pname);
        free(prefix);
    }
    free(pkgdir);
    free(pkgreal);
    return ok;
}

/* `adopt pets` where `pets/` is a folder without `_index.nya`: say so (and name a file in it). */
static bool raise_folder_only(Interp *I, const char *name, const char *dir, char sep) {
    char *full = join_path(dir[0] ? dir : ".", sep, name);
    char **names;
    int cnt;
    char *example = NULL;
    if (plat_list_dir(full, &names, &cnt)) {
        for (int k = 0; k < cnt; k++) {
            if (!example && ends_with(names[k], ".nya") && strlen(names[k]) > 4 &&
                strcmp(names[k], "_index.nya") != 0)
                example = dup_cstr(names[k], strlen(names[k]) - 4);
            free(names[k]);
        }
        free(names);
    }
    if (example)
        nya_raise(I, ERR_IMPORT,
                  "'%s' is a folder without _index.nya; adopt a file inside it, like adopt %s.%s.",
                  name, name, example);
    else
        nya_raise(I, ERR_IMPORT, "'%s' is a folder without _index.nya; adopt a file inside it.",
                  name);
    free(example);
    free(full);
    return false;
}

static bool module_load_ex(Interp *I, const char *dotted, ObjModule **out, ObjModule **root) {
    *out = NULL;
    *root = NULL;
    bool is_dotted = strchr(dotted, '.') != NULL;
    if (!is_dotted) {
        const BuiltinModule *b = find_builtin(dotted);
        if (b) {
            bool ok = load_builtin(I, b, out);
            *root = *out;
            return ok;
        }
    }
    SearchPath sp = { 0 };
    sp_build(I, &sp);
    bool ok;
    if (is_dotted) {
        ok = load_dotted(I, dotted, &sp, out, root);
    } else {
        char *found = NULL, *real = NULL;
        for (int i = 0; i < sp.count && !found; i++)
            found = find_in_dir(&sp.items[i], dotted, &real);
        if (found) {
            ok = load_file(I, dotted, found, real, false, out);
            free(found);
            free(real);
            *root = *out;
        } else {
            ok = false;
            bool folder = false;
            for (int i = 0; i < sp.count && !folder; i++) {
                char *d = join_path(sp.items[i].real, NATIVE_SEP, dotted);
                if (plat_path_kind(d) == 2) {
                    folder = true;
                    raise_folder_only(I, dotted, sp.items[i].real, NATIVE_SEP);
                }
                free(d);
            }
            if (!folder) raise_unknown_module(I, dotted, "", &sp);
        }
    }
    sp_free(&sp);
    return ok;
}

bool module_load(Interp *I, const char *dotted, ObjModule **out) {
    ObjModule *root;
    return module_load_ex(I, dotted, out, &root);
}

/* ---- binding ---- */

static bool raise_missing_name(Interp *I, ObjModule *m, const char *name) {
    const Table *t = &m->globals;
    const char **cands = malloc(size_mul((size_t)(t->count ? t->count : 1), sizeof(char *)));
    if (!cands) buf_oom();
    int n = 0;
    for (int i = 0; i < t->count; i++)
        if (!t->entries[i].deleted && IS_STR(t->entries[i].key))
            cands[n++] = AS_STR(t->entries[i].key)->chars;
    const char *best = n ? closest_name(name, cands, n) : NULL;
    if (best)
        nya_raise(I, ERR_IMPORT, "Module %s has no name '%s'. Did you mean '%s'?", m->name->chars,
                  name, best);
    else
        nya_raise(I, ERR_IMPORT, "Module %s has no name '%s'.", m->name->chars, name);
    free(cands);
    return false;
}

bool module_adopt(Interp *I, Node *n) {
    I->cur_node = n;
    ObjModule *m, *root;
    if (!module_load_ex(I, n->as.adopt.module, &m, &root)) return false;
    ROOT(I, V_OBJ(m));
    ROOT(I, V_OBJ(root));
    I->cur_node = n;
    /* Whatever the cache returned, a module never adopts itself. This check comes before any
     * binding, so the star loop below can never walk the table it binds into. */
    if (m == I->module) {
        UNROOT(I, 2);
        return raise_cycle(I, m);
    }
    bool ok = true;
    if (!n->as.adopt.is_from) {
        const char *mod = n->as.adopt.module;
        if (n->as.adopt.alias) { /* `adopt a.b as s`: s is the leaf */
            ok = bind_global_name(I, n, n->as.adopt.alias, V_OBJ(m));
        } else { /* `adopt a.b`: the name `a` is the top package */
            const char *dot = strchr(mod, '.');
            char *first = dup_cstr(mod, dot ? (size_t)(dot - mod) : strlen(mod));
            ok = bind_global_name(I, n, first, V_OBJ(root));
            free(first);
        }
    } else if (n->as.adopt.star) {
        /* every global not starting with '_' (also what m adopted itself); binds into I->module */
        for (int i = 0; ok && i < m->globals.count; i++) {
            const struct Entry *e = &m->globals.entries[i];
            if (e->deleted || !IS_STR(e->key) || IS_UNDEF(e->value)) continue;
            const char *nm = AS_STR(e->key)->chars;
            if (nm[0] == '_') continue;
            ok = bind_global_name(I, n, nm, e->value);
        }
    } else {
        for (int i = 0; ok && i < n->as.adopt.names.count; i++) {
            Node *it = n->as.adopt.names.items[i];
            const char *nm = it->as.adopt.module;
            size_t nl = strlen(nm);
            Value *v = table_get_str(&m->globals, nm, nl, str_hash_bytes(nm, nl));
            I->cur_node = it;
            if (!v) {
                ok = raise_missing_name(I, m, nm);
            } else if (IS_UNDEF(*v)) {
                ok = nya_raise(I, ERR_IMPORT, "'%s' of module %s has no value yet.", nm,
                               m->name->chars);
            } else {
                ok = bind_global_name(I, it, it->as.adopt.alias ? it->as.adopt.alias : nm, *v);
            }
        }
    }
    UNROOT(I, 2);
    return ok;
}
