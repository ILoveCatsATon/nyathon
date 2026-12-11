/* Modules. Every file runs as an ObjModule that owns its three
 * globals tables; I->module is the running module and is swapped wherever code created
 * elsewhere runs (the "swap rule": the module being run replaces the current one in the interpreter while it runs). */
#ifndef NYA_MODULES_H
#define NYA_MODULES_H

#include "buf.h"
#include "interp.h"
#include "platform.h"
#include "value.h"

/* New module (unrooted result; tables empty, state MOD_LOADING). `path` may be NULL = "".
 * display = path, frame_name = "<module NAME>". */
ObjModule *module_new(Interp *I, ObjStr *name, ObjStr *path);

/* Lex, parse, resolve and run `src` (a malloc'd buffer; ownership passes to m, also on
 * failure) as m's top level, with I->module = m, cur_file = m->display, cur_src = src, and a
 * frame m->frame_name at the current node when I->nframes > 0 or `push_frame`; runs m's
 * top-level defers before returning. Static errors become runtime errors of the same kind
 * Restores everything it swapped. false = error pending. m must be rooted and must not
 * have run before (m->src is NULL). Precondition: with I->nframes == 0 and push_frame false
 * the module's defer depth is 0, so pass push_frame = true unless no other defers can be pending
 * (an adopt always does). */
bool module_exec_source(Interp *I, ObjModule *m, char *src, size_t len, bool push_frame);

/* `m.name`: AttributeError `Module helper has no attribute 'gret'. Did you mean 'greet'?` */
bool module_attr_get(Interp *I, ObjModule *m, ObjStr *name, Value *out);
/* Same with a C string (no interning; the evaluator's path). */
bool module_attr_get_c(Interp *I, ObjModule *m, const char *name, Value *out);
/* Writing or removing an attribute from outside: TypeError. Always false. */
bool module_attr_set(Interp *I, ObjModule *m, const char *name);

/* The main module (I->main_module, a GC root), created on first use (name "main");
 * interp_run_source reuses it, so natives can be put into its `globals` before a run.
 * Invariant: a module swapped out must stay reachable from a root. */
ObjModule *interp_main_module(Interp *I);

/* The values the evaluator swaps together when it starts running code from elsewhere. */
typedef struct ModuleSwap {
    ObjModule *module;
    const char *file, *src;
    size_t src_len;
} ModuleSwap;
/* Saves the current ones into *saved and switches to m's (a NULL m changes nothing). */
void module_enter(Interp *I, ObjModule *m, ModuleSwap *saved);
void module_leave(Interp *I, const ModuleSwap *saved);


/* ---- adopt: registry, search, cache, binding ---- */

typedef bool (*ModuleInitFn)(Interp *I, ObjModule *m); /* fill m->globals; false = error raised */
typedef struct BuiltinModule {
    const char *name;
    ModuleInitFn init;
} BuiltinModule;
/* The registry (BUILTIN_MODULES), ending with a {NULL, NULL} row (help coverage walks it). */
const BuiltinModule *module_builtin_list(void);
bool mod_math_init(Interp *I, ObjModule *m); /* each later module task adds its own mod_<name>_init */
bool mod_string_init(Interp *I, ObjModule *m);
bool mod_path_init(Interp *I, ObjModule *m);
bool mod_os_init(Interp *I, ObjModule *m);
bool mod_random_init(Interp *I, ObjModule *m);
bool mod_time_init(Interp *I, ObjModule *m);
bool mod_filesystem_init(Interp *I, ObjModule *m);
bool mod_collections_init(Interp *I, ObjModule *m);
bool mod_statistics_init(Interp *I, ObjModule *m);
bool mod_json_init(Interp *I, ObjModule *m);
bool mod_regex_init(Interp *I, ObjModule *m);
bool mod_testing_init(Interp *I, ObjModule *m);
bool mod_gui_init(Interp *I, ObjModule *m);
bool mod_zoomies_init(Interp *I, ObjModule *m);
/* nyathon --test: after a file's top level has run in a test_mode Interp, runs the tests it
 * registered with testing.test() and did not run itself, printing PASS/FAIL lines and a summary
 * as testing.run() does (nothing when none were pending). *passed / *failed = this file's totals,
 * including tests it ran itself. false = the exit signal (os.exit) is pending; the caller stops. */
bool testing_run_pending(Interp *I, int *passed, int *failed);
/* filesystem.remove_dir(recursive=awake) refuses these (plat_abs_path results): a drive or
 * filesystem root, a bare UNC share, `home` itself and any ancestor of it. Case-insensitive on
 * Windows. Pure text work, safe to call with home NULL (roots only). */
bool filesystem_is_protected(const char *abs_path, const char *home);
/* Why a recursive remove_dir target is refused (filesystem_remove_target). */
enum { RT_OK = 0, RT_HOME, RT_CONTAINS_HOME, RT_CWD, RT_MISSING, RT_LINK, RT_UNSAFE, RT_CANT_OPEN };
/* Decides what remove_dir (plain or recursive) or move of `p` may do. `homes` = NULL-terminated
 * folders to protect (the home folder as the environment and as the OS name it), `cwd` the
 * current folder (NULL = none). p is first normalised (GetFullPathNameW unless it starts with a
 * verbatim prefix, then trailing separators stripped); that string decides link-ness. Judges the
 * text form (plat_abs_path) and the canonical form (plat_final_path), each against the roots,
 * every home and its ancestors, and the cwd and its ancestors; then by IDENTITY (plat_file_id:
 * volume serial + file id) the entry itself and what it leads to against each home, every
 * ancestor of each home, the cwd and its ancestors and the volume root (catches loopback shares,
 * mapped drives, 8.3 names of links). An entry that exists but whose identity cannot be read is
 * RT_CANT_OPEN. RT_OK: *walk = the canonical, prefix-keeping final path (the \\?\ form on
 * Windows, so no trailing-dot/space or MAX_PATH normalisation) that was checked (malloc'd), the
 * ONLY path the caller may act on. RT_LINK: p is a link (neither it nor its destination is
 * protected); *walk = the normalised link path that was judged, only the link itself may go.
 * Other results leave *walk NULL. */
int filesystem_remove_target(const char *p, const char *const *homes, const char *cwd, char **walk);
/* File identity rules used by the protection (filesystem.c): an all-zero id (no 128-bit id and no
 * file index) is unusable and the target is refused (RT_CANT_OPEN); two ids are the same entry
 * when the volume matches and either the 128-bit id or the 64-bit file index matches. */
bool filesystem_id_unusable(const PlatFileId *id);
bool filesystem_same_id(const PlatFileId *a, const PlatFileId *b);
/* True when no home in `homes` (NULL-terminated) and not `cwd` exists and can be opened for its
 * identity: recursive remove_dir and folder moves are then refused (fail closed). */
bool filesystem_refs_missing(const char *const *homes, const char *cwd);
/* "C:" alone (drive-relative); remove_dir/delete/move reject it before anything else. */
bool filesystem_is_bare_drive(const char *p);
/* Windows paths writes refuse: the device namespace (`\\.\...`, `\??\...`, `\\?\GLOBALROOT...`,
 * `\\?\Volume{..}`, a raw volume `\\?\C:`) and a DOS device name as the final component (CON PRN
 * AUX NUL CONIN$ CONOUT$ COM0-9 LPT0-9, any case, with or without an extension). POSIX: false. */
bool filesystem_is_device_path(const char *p);
/* Members of built-in modules. `qualname` ("math.sqrt") is the native's name and must be static. */
bool module_add_fn(Interp *I, ObjModule *m, const char *name, const char *qualname, NativeFn fn);
bool module_add_value(Interp *I, ObjModule *m, const char *name, Value v); /* v rooted by the callee */
/* The registry table lives in modules.c, terminated by {NULL, NULL}; the stdlib tasks add entries. */

/* Runs one N_ADOPT (`adopt a [as x]`, `from a adopt n [as x], ...`, `from a adopt *`): finds and
 * loads the module, then binds names in I->module like `cat` does. false = error raised. */
bool module_adopt(Interp *I, Node *n);

/* The module called `dotted`, cached or loaded now (importer = I->module, which decides the
 * folder searched first). *out is unrooted but reachable from I->modules. false = error raised.
 * A module whose top level fails is not cached; it moves to I->module_graveyard. */
bool module_load(Interp *I, const char *dotted, ObjModule **out);

/* ---- packages, cycles ---- */

/* The main script's run (interp_run_source): marks m MOD_LOADING, makes it entry 0 of
 * I->import_stack and caches it under its path (a module adopting the main script is a
 * circular import, not a second run); `end` takes it out of the cache again. */
void module_main_begin(Interp *I, ObjModule *m);
void module_main_end(Interp *I, ObjModule *m);

/* The ImportError text for an unknown module: `no module named 'NAME'. Did you mean 'BEST'?
 * Searched: ...` (best may be NULL; `with_builtins` adds "built-in modules" first), appended
 * to *b with a NUL, cut to 499 bytes ending in "..." at a UTF-8 character boundary. */
void import_missing_message(Buf *b, const char *name, const char *best, bool with_builtins,
                            const char *const *searched, int nsearched);

/* GC (gc.c). */
void module_mark(Interp *I, ObjModule *m);
void module_free(Interp *I, ObjModule *m);

#endif
