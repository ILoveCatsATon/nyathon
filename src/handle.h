/* Native-backed objects (handles) and C-made read-only records.
 * A handle is an ObjHandle: a C `data` pointer owned by the object plus a clan whose
 * `handle_type` says how it behaves. A record is an ordinary instance of a data clan with
 * `is_record` set. Neither can be a parent clan. */
#ifndef NYA_HANDLE_H
#define NYA_HANDLE_H

#include "buf.h"
#include "interp.h"
#include "value.h"

struct HandleType {
    const char *name;  /* clan name: "Stopwatch" */
    const char *maker; /* "time.stopwatch()": shown when the clan is called */
    /* Called when the clan is called; NULL = not callable (TypeError naming `maker`). */
    bool (*construct)(Interp *I, ObjClan *c, int argc, Value *argv, ObjDict *kwargs, Value *out);
    void (*free)(void *data);              /* sweep and gc_free_all; runs no Nyathon code; may be NULL */
    void (*mark)(Interp *I, void *data);   /* gc_mark_value/obj the Values data holds; may be NULL */
    int (*get)(Interp *I, Value self, ObjStr *name, Value *out); /* 1 found / 0 none / -1 error */
    int (*set)(Interp *I, Value self, ObjStr *name, Value v);    /* 1 done / 0 not settable / -1 error */
    bool (*repr)(Interp *I, Value self, Buf *out); /* NULL = "<Stopwatch>"; print nested values with value_repr_nested */
    const char *const *attrs; /* NULL-terminated names of the attributes `get` serves (for dir()); may be NULL */
};

struct ObjHandle {
    Obj obj;
    const HandleType *type;
    ObjClan *clan;
    void *data;
};

/* New clan for `t` (ObjClan.handle_type = t, maker = t->maker). Unrooted result. */
ObjClan *handle_clan_new(Interp *I, const HandleType *t);
/* Registers native `fn` as method `name` (a STATIC string; BIND names in errors are the
 * native's own) of c; the receiver (self) is the handle. */
void handle_method_add(Interp *I, ObjClan *c, const char *name, NativeFn fn);
/* New handle of clan c owning `data`; *out unrooted. Always succeeds (allocation aborts on OOM). */
bool handle_new(Interp *I, ObjClan *c, void *data, Value *out);
/* Receiver check for a handle method: self must be a handle of type t, else TypeError
 * `Stopwatch.lap() needs a Stopwatch to work on.` (fname = the native's name). Call it first. */
bool handle_self(Interp *I, Value self, const HandleType *t, const char *fname, void **data);

/* New read-only record clan with untyped fields (is_data, is_record, decl NULL). Unrooted result;
 * `maker` is a static text ("time.local() and time.utc()"). */
ObjClan *record_clan_new(Interp *I, const char *name, const char *maker, const char *const *fields,
                         int n);
/* New record of c; vals in field order. The caller roots heap values in vals. *out unrooted. */
bool record_new(Interp *I, ObjClan *c, const Value *vals, Value *out);

/* Per-interpreter registry of the clans a module made (a GC root), so natives can find them
 * again: `key` is a static-ish name like "time.TimeParts". Get returns NULL when unset. */
bool native_clan_set(Interp *I, const char *key, ObjClan *c);
ObjClan *native_clan_get(Interp *I, const char *key);

/* Wiring used by the evaluator. */
void handle_mark(Interp *I, ObjHandle *h);
void handle_free(Interp *I, ObjHandle *h);
/* repr and call for handles and records (attr_get/attr_set are in collections.c). */
bool handle_repr(Interp *I, ObjHandle *h, Buf *out);
/* Calling clan c (a handle or record clan): always an error or the handle_type's construct. */
bool handle_clan_call(Interp *I, ObjClan *c, int argc, Value *argv, ObjDict *kwargs, Value *out);

#endif
