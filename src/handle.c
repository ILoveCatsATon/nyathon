/* Handles (native-backed objects) and read-only records. */
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "errors.h"
#include "gc.h"
#include "handle.h"
#include "object.h"
#include "table.h"

ObjClan *handle_clan_new(Interp *I, const HandleType *t) {
    ObjStr *name = str_intern(I, t->name, strlen(t->name));
    ObjClan *c = clan_new(I, name, NULL);
    c->handle_type = t;
    c->maker = t->maker;
    return c;
}

void handle_method_add(Interp *I, ObjClan *c, const char *name, NativeFn fn) {
    ROOT(I, V_OBJ(c));
    ObjNative *nat = native_new(I, name, fn, 0, -1); /* BIND validates the arguments */
    nat->is_method = true; /* read through the clan, the receiver is argv[0] */
    nat->self_type = -1;   /* not a TY_*: call_value skips its type check, the native uses handle_self */
    ROOT(I, V_OBJ(nat));
    ObjStr *key = str_intern(I, name, strlen(name));
    table_set(I, &c->methods, V_OBJ(key), V_OBJ(nat));
    UNROOT(I, 2);
}

bool handle_self(Interp *I, Value self, const HandleType *t, const char *fname, void **data) {
    if (!IS_HANDLE(self) || AS_HANDLE(self)->type != t)
        return nya_raise(I, ERR_TYPE, "%s() needs %s %s to work on.", fname, article(t->name),
                         t->name);
    *data = AS_HANDLE(self)->data;
    return true;
}

bool handle_new(Interp *I, ObjClan *c, void *data, Value *out) {
    NYA_ASSERT(c->handle_type);
    ROOT(I, V_OBJ(c));
    ObjHandle *h = (ObjHandle *)gc_alloc_obj(I, sizeof(ObjHandle), OBJ_HANDLE);
    UNROOT(I, 1);
    h->type = c->handle_type;
    h->clan = c;
    h->data = data;
    *out = V_OBJ(h);
    return true;
}

void handle_mark(Interp *I, ObjHandle *h) {
    gc_mark_obj(I, (Obj *)h->clan);
    if (h->type->mark && h->data) h->type->mark(I, h->data);
}

void handle_free(Interp *I, ObjHandle *h) {
    (void)I;
    if (h->type->free && h->data) h->type->free(h->data);
    h->data = NULL;
}

bool handle_repr(Interp *I, ObjHandle *h, Buf *out) {
    if (h->type->repr) return h->type->repr(I, V_OBJ(h), out);
    buf_appendf(out, "<%s>", h->clan->name->chars);
    return true;
}

bool handle_clan_call(Interp *I, ObjClan *c, int argc, Value *argv, ObjDict *kwargs, Value *out) {
    if (c->handle_type) {
        if (c->handle_type->construct)
            return c->handle_type->construct(I, c, argc, argv, kwargs, out);
        return nya_raise(I, ERR_TYPE, "Can't create %s %s directly; use %s.",
                         article(c->name->chars), c->name->chars, c->maker);
    }
    return nya_raise(I, ERR_TYPE, "%s records are made by %s; they can't be created directly.",
                     c->name->chars, c->maker);
}

ObjClan *record_clan_new(Interp *I, const char *name, const char *maker, const char *const *fields,
                         int n) {
    ObjStr *cname = str_intern(I, name, strlen(name));
    ObjClan *c = clan_new(I, cname, NULL);
    ROOT(I, V_OBJ(c));
    ClanField *fs = calloc((size_t)n, sizeof(ClanField));
    if (!fs) buf_oom();
    for (int i = 0; i < n; i++) fs[i].name = str_intern(I, fields[i], strlen(fields[i]));
    c->fields = fs; /* names are interned (immortal), so nothing above could free them */
    c->nfields = n;
    c->is_data = true;
    c->is_record = true;
    c->maker = maker;
    UNROOT(I, 1);
    return c;
}

bool record_new(Interp *I, ObjClan *c, const Value *vals, Value *out) {
    NYA_ASSERT(c->is_record);
    ObjInstance *inst = instance_new(I, c);
    ROOT(I, V_OBJ(inst));
    for (int i = 0; i < c->nfields; i++) {
        if (!table_set(I, &inst->fields, V_OBJ(c->fields[i].name), vals[i])) {
            UNROOT(I, 1);
            return false;
        }
    }
    UNROOT(I, 1);
    *out = V_OBJ(inst);
    return true;
}

bool native_clan_set(Interp *I, const char *key, ObjClan *c) {
    ROOT(I, V_OBJ(c)); /* interning the key can collect */
    ObjStr *k = str_intern(I, key, strlen(key));
    ROOT(I, V_OBJ(k));
    bool ok = table_set(I, &I->native_clans, V_OBJ(k), V_OBJ(c));
    UNROOT(I, 2);
    return ok;
}

ObjClan *native_clan_get(Interp *I, const char *key) {
    Value *v = table_get_str(&I->native_clans, key, strlen(key), str_hash_bytes(key, strlen(key)));
    return v ? AS_CLAN(*v) : NULL;
}
