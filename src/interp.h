/* Interpreter state: GC bookkeeping, globals, frames, current error. */
#ifndef NYA_INTERP_H
#define NYA_INTERP_H

#include "buf.h"
#include "platform.h"
#include "rng.h"
#include "table.h"
#include "value.h"

/* One active function call. `line`/`col` = where the call was made in the
 * CALLER (so the traceback can show each context's current line). `name` must
 * outlive the call (use the AST name, not a GC string). Top level has no frame. */
typedef struct CallFrame {
    const char *name;
    const char *file;
    int line;
    int col;
} CallFrame;

/* One traceback line captured by nya_raise. */
typedef struct TbEntry {
    const char *name; /* "<main>" or "greet()" */
    const char *file;
    int line;
} TbEntry;
void nya_free_tb(TbEntry *tb, int n); /* frees a detached traceback snapshot (errors.c) */

/* Recycled call envs (env_acquire/env_release, object.h): only for slot counts 0..ENV_POOL_MAX_SLOTS,
 * at most ENV_POOL_PER_COUNT envs per slot count. */
#define ENV_POOL_MAX_SLOTS 16
#define ENV_POOL_PER_COUNT 64
/* Small-object free lists (gc.c): object sizes up to SMALL_CLASSES*16 bytes, by 16-byte class. */
#define SMALL_CLASSES 10

typedef struct DeferEntry {
    Node *expr;
    ObjEnv *env;
    int frame;
    ObjModule *module; /* the module that pushed it (swapped in while it runs) */
    const char *file, *src;
    size_t src_len;
} DeferEntry;

struct Interp {
    /* gc */
    Obj *objects;
    size_t bytes, next_gc;
    bool gc_stress;
    size_t total_allocs, total_frees, collections;
    Value *roots;
    int nroots, roots_cap;
    Obj **gray; /* mark work list; plain malloc, outside the GC heap */
    size_t ngray, gray_cap;
    bool in_gc;
    /* Free lists of released call envs, by slot count (env_pool_n[c] envs in env_pool[c][0..]).
     * Every listed env is an ordinary live GC object (still on `objects`) that mark_roots marks, so
     * it is never swept while listed. A listed env is clean: slots V_UNDEF, parent/fn/owner NULL. */
    ObjEnv *env_pool[ENV_POOL_MAX_SLOTS + 1][ENV_POOL_PER_COUNT];
    int env_pool_n[ENV_POOL_MAX_SLOTS + 1];
    /* Free lists of dead small GC objects (gc.c small_alloc/small_release), by 16-byte size class.
     * Blocks are plain malloc memory outside the object list; the first word links the next. */
    void *small_free[SMALL_CLASSES + 1];
    int small_free_n[SMALL_CLASSES + 1];
    /* runtime */
    ObjModule *module;      /* the running module (GC root); its tables are the globals */
    ObjModule *main_module; /* the main script's module (GC root: stays reachable while another module runs) */
    Table modules;          /* module cache (GC root) */
    Table native_clans;     /* clans made by native modules, by key (handle.h; GC root) */
    ObjList *module_graveyard; /* failed modules, kept alive; GC root */
    ObjModule **import_stack;  /* modules running their top level, main first (cycle message); malloc'd, entries are reachable elsewhere */
    int nimport, import_cap;
    const char *load_real;  /* REPL :load: while set and the importer is the main module, adopt searches the folder of this absolute path (read) and of load_shown (shown) instead of the cwd; not owned (repl.c's buffers), cleared on every path */
    const char *load_shown;
    Rng rng;        /* random module state; seeded from OS entropy on first use */
    bool rng_seeded;
    Table builtins;
    Table interned;
    ObjEnv *env;
    Node *cur_node;
    const char *cur_file;
    const char *cur_src;
    size_t cur_src_len;
    CallFrame *frames; /* plain malloc/realloc, freed by interp_free */
    int nframes, frames_cap, max_depth;
    uintptr_t stack_base; /* address near the top of the C stack; 0 = no guard */
    size_t stack_limit;   /* bytes of C stack the interpreter may use */
    DeferEntry *defers; /* plain malloc/realloc, freed by interp_free */
    int ndefers, defers_cap;
    bool has_error;
    Value error; /* current exception */
    struct ParkedError *handling_pk; /* original raise position+traceback of `handling`; owned by run_catches */
    Value handling; /* error being handled by the running catch block (bare hiss); rooted by exec_try */
    int error_kind;
    ObjClan *type_clans[32];  /* built-in type clans */
    ObjClan *error_clans[32]; /* Error, NameError, ... */
    /* the error being raised: position and traceback snapshot (nya_raise) */
    const char *err_file;
    const char *err_src; /* source of the pending error (snapshotted with err_file) */
    size_t err_src_len;
    int err_line, err_col, err_span;
    TbEntry *err_tb; /* plain malloc, outermost first */
    int err_ntb;
    char err_hint[256];
    /* generators (coroutine.h) */
    ObjGenerator *running_gen;  /* generator whose body is executing (GC root), NULL = main stack */
    struct ParkedError *parked; /* ParkedErrors alive on the current C stack, newest first */
    int gen_live;               /* generators currently holding a stack */
    void *repr_cur;             /* ReprCtx of the repr walk now running a handle's repr (object.c), else NULL */
    int hooks_off;             /* >0: repr/str/hash ignore user hooks (building a hook error message) */
    int next_gen_gc;            /* collect abandoned generators once gen_live reaches this */
    int parked_live;            /* ParkedErrors alive on any stack (leak canary) */
    struct ZoomLoop *loop;      /* the running zoomies loop (zoom.c; GC root through zoom_loop_mark), else NULL */
    const char *main_file;
    Node *program; /* N_PROGRAM of the running script (top_thinks) */
    bool debug;
    int error_format; /* ErrFormat */
    int script_argc;
    int exit_code; /* os.exit(): the code of a pending ERR_EXIT (errors.h) */
    bool test_mode;  /* nyathon --test: the main file is not "main" (is_main asleep) and its AST stays alive */
    char **script_argv;
    Buf *capture;    /* --help-examples: when non-NULL, purr, REPL results and help() text are appended here instead of going to stdout (interp_write) */
#ifdef NYA_FUZZ
    int64_t fuzz_steps_left; /* NYA_FUZZ (fuzz_sandbox.h): steps still allowed; 0 = unlimited */
    size_t fuzz_bytes_left;  /* most live GC bytes allowed; 0 = unlimited */
    bool fuzz_over;          /* a budget ran out: every safe point raises the uncatchable end again */
#endif
};

typedef enum { EXEC_OK, EXEC_RETURN, EXEC_BREAK, EXEC_CONTINUE, EXEC_ERROR } ExecStatus;

/* interp.c */
void interp_init(Interp *I);
void interp_free(Interp *I); /* frees every object and all interpreter arrays */
void interp_ensure_init(Interp *I); /* types_init + builtins_init, once */
/* Lex, parse, resolve and run `src` (which must outlive the call). Prints any
 * error to stderr. Returns the exit code: 0 ok, 1 runtime error, 2 syntax/check error. */
int interp_run_source(Interp *I, const char *file, const char *src, size_t len);
/* REPL: back to a clean top level after a failed input (error state, parked errors, frames, defers,
 * roots, env, running generator, current module). Frees nothing a global can reach. */
void interp_reset_top(Interp *I);

/* Program output (purr, REPL results, help text): to I->capture when set, else stdout. */
void interp_write(Interp *I, const char *s, size_t n);

/* Ctrl+C (errors.h ERR_INTERRUPT): clears g_nya_interrupt and raises the uncatchable
 * ERR_INTERRUPT (I->error = void, no position, no traceback). Always returns false. */
bool interp_interrupt_raise(Interp *I);
/* The safe-point poll: true = go on, false = ERR_INTERRUPT was raised (return false/EXEC_ERROR). */
#define NYA_POLL_INTERRUPT(I) (g_nya_interrupt ? interp_interrupt_raise(I) : true)

/* eval.c */
bool eval_expr(Interp *I, Node *n, Value *out);   /* false = error raised; *out unrooted */
/* `a < b` with the interpreter's ordering rules (mixed types raise TypeError). */
bool value_less(Interp *I, Value a, Value b, bool *res);
ExecStatus exec_stmt(Interp *I, Node *n, Value *ret, const char **label);
/* Binds a module-level name of the running module like `cat` does (create or rebind; a `fixed`
 * name refuses with TypeError). Errors are positioned at `at`. */
bool bind_global_name(Interp *I, Node *at, const char *name, Value v);
/* Type annotations (exported for call.c). value_brief appends `str "x"`. */
bool type_matches(Interp *I, Node *t, Value v, bool *match);
/* Same for a catch clause type: a non-type raises the catch-specific TypeError. */
bool catch_matches(Interp *I, Node *t, Value v, bool *match);
/* The binary operator `op` (a TOK_ value) applied like `a op b` (used by sum). */
bool arith_values(Interp *I, int op, Value a, Value b, Value *out);
void type_text(const Node *t, Buf *b);
bool value_brief(Interp *I, Value v, Buf *b);

#endif
