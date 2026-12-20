/* Runtime value and heap-object layout shared by every runtime file.
 *
 * Value is a 16-byte tagged union. Heap objects all start with an Obj header
 * (type, GC mark bit, intrusive all-objects list link) so any object pointer
 * can be cast to Obj *. Constructors/tests/casts are macros at the bottom.
 */
#ifndef NYA_VALUE_H
#define NYA_VALUE_H

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef enum {
    VAL_UNDEF, /* internal: declared, not assigned */
    VAL_VOID,
    VAL_BOOL,
    VAL_INT,
    VAL_FLOAT,
    VAL_OBJ
} ValueType;

typedef struct Obj Obj;
typedef struct Value {
    ValueType type;
    union {
        bool b;
        int64_t i;
        double f;
        Obj *obj;
    } as;
} Value;

typedef enum {
    OBJ_STR, OBJ_LIST, OBJ_TUPLE, OBJ_DICT, OBJ_SET, OBJ_RANGE, OBJ_FUNCTION,
    OBJ_NATIVE, OBJ_BOUND, OBJ_CLAN, OBJ_INSTANCE, OBJ_ENV, OBJ_ITER, OBJ_FILE, OBJ_GENERATOR, OBJ_PROPERTY,
    OBJ_BREED, OBJ_VARIANT, OBJ_MODULE, OBJ_HANDLE, OBJ_ZOOM, OBJ_CODE
} ObjType;

struct Obj {
    ObjType type;
    bool marked;
    Obj *next;
};

/* Forward declarations. `Node` is the AST node from ast.h (same typedef). */
typedef struct Node Node;
typedef struct Interp Interp;
typedef struct ObjStr ObjStr;
typedef struct ObjList ObjList;
typedef struct ObjTuple ObjTuple;
typedef struct ObjDict ObjDict;
typedef struct ObjSet ObjSet;
typedef struct ObjRange ObjRange;
typedef struct ObjFunction ObjFunction;
typedef struct ObjNative ObjNative;
typedef struct ObjBound ObjBound;
typedef struct ObjClan ObjClan;
typedef struct ObjInstance ObjInstance;
typedef struct ObjBreed ObjBreed;
typedef struct ObjVariant ObjVariant;
typedef struct ObjEnv ObjEnv;
typedef struct ObjIter ObjIter;
typedef struct ObjFile ObjFile;
typedef struct ObjGenerator ObjGenerator;
typedef struct ObjModule ObjModule;
typedef struct ObjHandle ObjHandle;   /* handle.h */
typedef struct ObjZoom ObjZoom;       /* zoom.h */
typedef struct ObjCode ObjCode;       /* code.h */
typedef struct HandleType HandleType; /* handle.h */
typedef struct Arena Arena;

/* Insertion-ordered hash table. Defined here because dict/set/clan/instance
 * objects embed one; table.c owns all its functions and the
 * `struct Entry` definition. */
typedef struct Table {
    struct Entry *entries;
    int count, live;
    int32_t *index;
    int index_cap;
    /* Changes whenever a slot may move or vanish: a new key, a delete, a rebuild, a free (never on
     * an overwrite). Always drawn from one process-wide counter, so no two tables, and no two
     * states of one table, ever share a version (see table.c). Caches of `Value *` slots compare
     * it. */
    uint64_t version;
} Table;

typedef bool (*NativeFn)(Interp *I, Value self, int argc, Value *argv,
                         ObjDict *kwargs, Value *out);

struct ObjStr {
    Obj obj;
    size_t len;  /* bytes */
    size_t ncp;  /* code points */
    bool ascii;
    uint64_t hash;
    char chars[]; /* NUL-terminated */
};

struct ObjList {
    Obj obj;
    Value *items;
    int count, cap;
};

struct ObjTuple {
    Obj obj;
    int count;
    Value items[];
};

struct ObjDict {
    Obj obj;
    Table t;
};

struct ObjSet {
    Obj obj;
    Table t;
};

struct ObjRange {
    Obj obj;
    int64_t start, end, step;
    bool exclusive;
};

struct ObjFunction {
    Obj obj;
    Node *decl;
    struct ObjEnv *closure;
    ObjStr *name;
    const char *file;
    const char *src;
    size_t src_len;
    ObjClan *owner; /* the clan whose body defined this method (NULL for plain functions) */
    ObjModule *module; /* the module whose code this is (NULL before the first module exists) */
    ObjCode *code;     /* bytecode, compiled on first call (NULL until then; always NULL under --tree) */
};

struct ObjNative {
    Obj obj;
    const char *name;
    NativeFn fn;
    int min_args, max_args; /* max_args -1 = varargs */
    bool is_method;         /* a type method: called unbound, argv[0] is the receiver */
    int self_type;          /* TY_* the receiver must have (is_method only) */
};

/* A @property stored in a clan's attrs. setter is void when there is none. */
typedef struct ObjProperty {
    Obj obj;
    ObjStr *name;
    Value getter, setter;
} ObjProperty;

struct ObjBound {
    Obj obj;
    Value self;
    Value method;
};

/* A declared instance field (cat x: T [= def]). type and def are AST nodes
 * evaluated with I->env = env (the env the clan statement ran in; NULL = module). */
typedef struct ClanField {
    ObjStr *name;
    Node *type;
    Node *def;
    ObjEnv *env;
    ObjModule *module; /* module of the clan statement that declared it (type and default run there) */
    const char *file, *src; /* file name and text of the clan statement (NULL = the module's own); shown in errors from the type/default */
    size_t src_len;
} ClanField;

struct ObjClan {
    Obj obj;
    ObjStr *name;
    struct ObjClan *parent;
    Table methods;
    Table attrs;
    int builtin_type; /* -1 for user clans */
    ClanField *fields; /* declared fields, inherited first; malloc'd, freed on sweep */
    int nfields;
    ObjEnv *closure;   /* env the clan statement ran in (user clans) */
    Table fixed;       /* names of fixed attributes (key -> void) */
    bool is_data;      /* fields, no born in the chain, not an Error clan */
    Node *decl;        /* the N_CLAN node (NULL for built-in clans) */
    ObjModule *module; /* module the clan statement ran in (field defaults and types run there) */
    const HandleType *handle_type; /* native-backed clan: instances are ObjHandle */
    bool is_record;    /* C-made read-only data clan: is_data, untyped fields, decl NULL */
    const char *maker; /* static text, what makes one ("time.stopwatch()"); handle/record clans */
};

struct ObjInstance {
    Obj obj;
    ObjClan *clan;
    Table fields;
};

/* Breeds. A variant with no fields is a singleton (unit_or_ctor, nfields 0);
 * a variant with fields keeps its constructor there (is_ctor) and every call makes a new
 * ObjVariant holding the field values (is_ctor false, nfields = number of values). */
typedef struct BreedVariant {
    ObjStr *name;
    Value value;           /* explicit value or the position index */
    int nfields;           /* payload field names (0 = unit variant) */
    ObjStr **field_names;  /* malloc'd, freed on sweep */
    struct ObjVariant *unit_or_ctor;
} BreedVariant;

struct ObjBreed {
    Obj obj;
    ObjStr *name;
    int count;
    BreedVariant *variants; /* malloc'd, freed on sweep */
    Table by_name;          /* variant name -> V_INT(index) */
};

struct ObjVariant {
    Obj obj;
    ObjBreed *breed;
    int index;
    bool is_ctor;
    int nfields;
    Value fields[];
};

struct ObjEnv {
    Obj obj;
    struct ObjEnv *parent;
    int count;
    Node *fn; /* N_FUNC/N_LAMBDA this call env belongs to (slot_types), or NULL */
    ObjClan *owner; /* method call envs: the clan that defined the method (elder reads it) */
    Value slots[];
};

enum { ITER_PLAIN = 0, ITER_MAP, ITER_FILTER, ITER_ZIP, ITER_ENUMERATE };

/* ITER_PLAIN: `source` + `pos` (iter() of a collection/str). Lazy kinds: `srcs` holds one
 * iterator per data argument (generator, file, or ObjIter); `fn` is the callback
 * (map/filter; void = truthiness for filter); `count` = enumerate's next number. */
struct ObjIter {
    Obj obj;
    int kind;
    Value source;
    int64_t pos;
    Value fn;
    ObjList *srcs;
    int64_t count;
};

struct ObjFile {
    Obj obj;
    FILE *fp;
    ObjStr *path;
    bool readable, writable, closed;
};

typedef enum { MOD_LOADING, MOD_READY } ModState;

/* A module: every file runs as one and owns its three globals tables (modules.h). */
struct ObjModule {
    Obj obj;
    ObjStr *name;      /* dotted name ("games.snake"); main script: its file stem */
    ObjStr *path;      /* absolute path; "" for built-in C modules and empty packages */
    char *display;     /* path shown in messages and tracebacks; malloc'd */
    char *frame_name;  /* "<module games.snake>" (CallFrame.name); malloc'd */
    Table globals, global_fixed, global_types;
    int nfixed, ntyped; /* live entries of global_fixed / global_types: assignment skips those lookups at 0 */
    ModState state;
    bool is_main, is_builtin, is_package;
    char *src;         /* file modules: owned source, kept until the module is swept */
    size_t src_len;
    Arena *arena;      /* file modules: the AST arena, freed when the module is swept */
    const char *code;  /* the source text code of this module runs against (not owned for main) */
    size_t code_len;
    Node *program;     /* its N_PROGRAM while the AST is alive (undefined-name hints); NULL otherwise */
};

/* The layout is relied on for performance and GC; keep it at 16 bytes. */
static_assert(sizeof(void *) != 8 || sizeof(Value) == 16,
              "Value must be 16 bytes on 64-bit targets");

/* ---- Constructors ---- */
#define V_VOID ((Value){VAL_VOID, {0}})
#define V_UNDEF ((Value){VAL_UNDEF, {0}})
#define V_INT(x) ((Value){VAL_INT, {.i = (x)}})
#define V_FLOAT(x) ((Value){VAL_FLOAT, {.f = (x)}})
#define V_BOOL(x) ((Value){VAL_BOOL, {.b = (x)}})
#define V_OBJ(o) ((Value){VAL_OBJ, {.obj = (Obj *)(o)}})

/* ---- Type tests ---- */
#define IS_VOID(v) ((v).type == VAL_VOID)
#define IS_UNDEF(v) ((v).type == VAL_UNDEF)
#define IS_BOOL(v) ((v).type == VAL_BOOL)
#define IS_INT(v) ((v).type == VAL_INT)
#define IS_FLOAT(v) ((v).type == VAL_FLOAT)
#define IS_OBJ(v) ((v).type == VAL_OBJ)
#define IS_OBJ_TYPE(v, t) (IS_OBJ(v) && (v).as.obj->type == (t))

#define IS_STR(v) IS_OBJ_TYPE(v, OBJ_STR)
#define IS_LIST(v) IS_OBJ_TYPE(v, OBJ_LIST)
#define IS_TUPLE(v) IS_OBJ_TYPE(v, OBJ_TUPLE)
#define IS_DICT(v) IS_OBJ_TYPE(v, OBJ_DICT)
#define IS_SET(v) IS_OBJ_TYPE(v, OBJ_SET)
#define IS_RANGE(v) IS_OBJ_TYPE(v, OBJ_RANGE)
#define IS_FUNCTION(v) IS_OBJ_TYPE(v, OBJ_FUNCTION)
#define IS_NATIVE(v) IS_OBJ_TYPE(v, OBJ_NATIVE)
#define IS_BOUND(v) IS_OBJ_TYPE(v, OBJ_BOUND)
#define IS_CLAN(v) IS_OBJ_TYPE(v, OBJ_CLAN)
#define IS_INSTANCE(v) IS_OBJ_TYPE(v, OBJ_INSTANCE)
#define IS_FILE(v) IS_OBJ_TYPE(v, OBJ_FILE)
#define IS_GENERATOR(v) IS_OBJ_TYPE(v, OBJ_GENERATOR)
#define IS_PROPERTY(v) IS_OBJ_TYPE(v, OBJ_PROPERTY)
#define IS_BREED(v) IS_OBJ_TYPE(v, OBJ_BREED)
#define IS_VARIANT(v) IS_OBJ_TYPE(v, OBJ_VARIANT)
#define IS_MODULE(v) IS_OBJ_TYPE(v, OBJ_MODULE)
#define IS_HANDLE(v) IS_OBJ_TYPE(v, OBJ_HANDLE)
#define IS_ZOOM(v) IS_OBJ_TYPE(v, OBJ_ZOOM)

/* ---- Casts (caller checks the type first) ---- */
#define AS_STR(v) ((ObjStr *)(v).as.obj)
#define AS_LIST(v) ((ObjList *)(v).as.obj)
#define AS_TUPLE(v) ((ObjTuple *)(v).as.obj)
#define AS_DICT(v) ((ObjDict *)(v).as.obj)
#define AS_SET(v) ((ObjSet *)(v).as.obj)
#define AS_RANGE(v) ((ObjRange *)(v).as.obj)
#define AS_FUNCTION(v) ((ObjFunction *)(v).as.obj)
#define AS_NATIVE(v) ((ObjNative *)(v).as.obj)
#define AS_BOUND(v) ((ObjBound *)(v).as.obj)
#define AS_CLAN(v) ((ObjClan *)(v).as.obj)
#define AS_INSTANCE(v) ((ObjInstance *)(v).as.obj)
#define AS_FILE(v) ((ObjFile *)(v).as.obj)
#define AS_GENERATOR(v) ((ObjGenerator *)(v).as.obj)
#define AS_PROPERTY(v) ((ObjProperty *)(v).as.obj)
#define AS_BREED(v) ((ObjBreed *)(v).as.obj)
#define AS_VARIANT(v) ((ObjVariant *)(v).as.obj)
#define AS_MODULE(v) ((ObjModule *)(v).as.obj)
#define AS_HANDLE(v) ((ObjHandle *)(v).as.obj)
#define AS_ZOOM(v) ((ObjZoom *)(v).as.obj)

#endif
