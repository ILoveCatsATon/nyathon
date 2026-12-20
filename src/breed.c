/* Breeds: definition, constructors, attribute access (src/breed.h). */
#include "breed.h"

#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "call.h"
#include "common.h"
#include "diag.h"
#include "errors.h"
#include "gc.h"
#include "object.h"
#include "table.h"
#include "vm.h"

static const BreedVariant *bv_of(const ObjVariant *v) { return &v->breed->variants[v->index]; }

void variant_qualified_name(const ObjVariant *v, Buf *out) {
    buf_appendf(out, "%s.%s", v->breed->name->chars, bv_of(v)->name->chars);
}

bool breed_define(Interp *I, Node *n, Value *out) {
    int nv = n->as.breed.variants.count;
    ObjStr *bname = str_new(I, n->as.breed.name, strlen(n->as.breed.name));
    ROOT(I, V_OBJ(bname));
    ObjBreed *b = (ObjBreed *)gc_alloc_obj(I, sizeof(ObjBreed), OBJ_BREED);
    UNROOT(I, 1);
    b->name = bname;
    table_init(&b->by_name);
    b->variants = calloc((size_t)nv, sizeof(BreedVariant));
    if (!b->variants) buf_oom();
    b->count = nv; /* every entry is zeroed, so the sweep and the marker can already walk it */
    ROOT(I, V_OBJ(b));
    bool have_int = false; /* numbering: an unvalued variant is the last int value seen + 1 */
    int64_t last_int = 0;
    for (int i = 0; i < nv; i++) {
        const Node *vn = n->as.breed.variants.items[i];
        BreedVariant *bv = &b->variants[i];
        bv->name = str_new(I, vn->as.variant.name, strlen(vn->as.variant.name));
        int nf = vn->as.variant.nfields;
        if (nf > 0) {
            bv->field_names = calloc((size_t)nf, sizeof(ObjStr *));
            if (!bv->field_names) buf_oom();
            bv->nfields = nf; /* the entries are NULL until filled: the marker skips NULL */
            for (int k = 0; k < nf; k++)
                bv->field_names[k] = str_new(I, vn->as.variant.fields[k], strlen(vn->as.variant.fields[k]));
        }
        if (vn->as.variant.value) {
            Value v;
            if (!vm_eval(I, vn->as.variant.value, &v)) {
                UNROOT(I, 1);
                return false;
            }
            bv->value = v;
            if (IS_INT(v)) {
                last_int = v.as.i;
                have_int = true;
            }
        } else {
            if (have_int && last_int == INT64_MAX) {
                UNROOT(I, 1);
                return nya_raise(I, ERR_OVERFLOW, "A breed value is too big to count up from.");
            }
            last_int = have_int ? last_int + 1 : i; /* no int seen yet: the position */
            have_int = true;
            bv->value = V_INT(last_int);
        }
    }
    for (int i = 0; i < nv; i++) {
        BreedVariant *bv = &b->variants[i];
        ObjVariant *u = (ObjVariant *)gc_alloc_obj(I, sizeof(ObjVariant), OBJ_VARIANT);
        u->breed = b;
        u->index = i;
        u->is_ctor = bv->nfields > 0;
        u->nfields = 0;
        bv->unit_or_ctor = u;
        if (!table_set(I, &b->by_name, V_OBJ(bv->name), V_INT(i))) {
            UNROOT(I, 1);
            return false;
        }
    }
    UNROOT(I, 1);
    *out = V_OBJ(b);
    return true;
}

bool variant_construct(Interp *I, ObjVariant *ctor, int argc, Value *argv, ObjDict *kwargs, Value *out) {
    Node *site = I->cur_node;
    const BreedVariant *bv = bv_of(ctor);
    int nf = bv->nfields;
    Buf qn;
    buf_init(&qn);
    variant_qualified_name(ctor, &qn);
    bool ok = true;
    Value *vals = calloc((size_t)nf + 1, sizeof(Value));
    bool *given = calloc((size_t)nf + 1, sizeof(bool));
    if (!vals || !given) buf_oom();
    if (argc > nf) {
        ok = nya_raise(I, ERR_TYPE, "%s() takes %d argument%s but got %d.", qn.data, nf,
                       nf == 1 ? "" : "s", argc);
    }
    for (int i = 0; ok && i < argc; i++) {
        vals[i] = argv[i];
        given[i] = true;
    }
    if (ok && kwargs) {
        for (int j = 0; j < kwargs->t.count && ok; j++) {
            const struct Entry *e = &kwargs->t.entries[j];
            if (e->deleted) continue;
            const char *key = AS_STR(e->key)->chars;
            int hit = -1;
            for (int k = 0; k < nf; k++)
                if (strcmp(bv->field_names[k]->chars, key) == 0) hit = k;
            if (hit >= 0) {
                if (given[hit]) {
                    ok = nya_raise(I, ERR_TYPE, "%s() got multiple values for argument '%s'.", qn.data, key);
                } else {
                    given[hit] = true;
                    vals[hit] = e->value;
                }
                continue;
            }
            const char **cands = malloc(size_mul((size_t)nf + 1, sizeof(char *)));
            if (!cands) buf_oom();
            for (int k = 0; k < nf; k++) cands[k] = bv->field_names[k]->chars;
            const char *best = closest_name(key, cands, nf);
            free(cands);
            if (best)
                nya_raise(I, ERR_TYPE, "%s() got an unexpected argument '%s'. Did you mean '%s'?", qn.data, key, best);
            else nya_raise(I, ERR_TYPE, "%s() got an unexpected argument '%s'.", qn.data, key);
            ok = false;
        }
    }
    for (int k = 0; ok && k < nf; k++)
        if (!given[k])
            ok = nya_raise(I, ERR_TYPE, "%s() is missing argument '%s'.", qn.data, bv->field_names[k]->chars);
    if (ok) {
        ROOT(I, V_OBJ(ctor));
        ObjVariant *v = (ObjVariant *)gc_alloc_obj(I, sizeof(ObjVariant) + (size_t)nf * sizeof(Value), OBJ_VARIANT);
        UNROOT(I, 1);
        v->breed = ctor->breed;
        v->index = ctor->index;
        v->is_ctor = false;
        for (int k = 0; k < nf; k++) v->fields[k] = vals[k];
        v->nfields = nf;
        I->cur_node = site;
        *out = V_OBJ(v);
    }
    buf_free(&qn);
    free(vals);
    free(given);
    return ok;
}

bool breed_attr_get(Interp *I, ObjBreed *b, const char *name, Value *out) {
    size_t len = strlen(name);
    Value *idx = table_get_str(&b->by_name, name, len, str_hash_bytes(name, len));
    if (idx) {
        *out = V_OBJ(b->variants[idx->as.i].unit_or_ctor);
        return true;
    }
    const char **cands = malloc(size_mul((size_t)b->count + 1, sizeof(char *)));
    if (!cands) buf_oom();
    for (int i = 0; i < b->count; i++) cands[i] = b->variants[i].name->chars;
    const char *best = closest_name(name, cands, b->count);
    free(cands);
    if (best)
        return nya_raise(I, ERR_ATTRIBUTE, "%s has no variant '%s'. Did you mean '%s'?", b->name->chars, name, best);
    return nya_raise(I, ERR_ATTRIBUTE, "%s has no variant '%s'.", b->name->chars, name);
}

bool variant_attr_get(Interp *I, ObjVariant *v, const char *name, Value *out) {
    const BreedVariant *bv = bv_of(v);
    if (strcmp(name, "name") == 0) {
        *out = V_OBJ(bv->name);
        return true;
    }
    if (strcmp(name, "value") == 0) {
        *out = bv->value;
        return true;
    }
    if (!v->is_ctor)
        for (int k = 0; k < v->nfields; k++)
            if (strcmp(bv->field_names[k]->chars, name) == 0) {
                *out = v->fields[k];
                return true;
            }
    const char **cands = malloc(size_mul((size_t)v->nfields + 3, sizeof(char *)));
    if (!cands) buf_oom();
    int n = 0;
    cands[n++] = "name";
    cands[n++] = "value";
    for (int k = 0; k < v->nfields; k++) cands[n++] = bv->field_names[k]->chars;
    const char *best = closest_name(name, cands, n);
    Buf qn;
    buf_init(&qn);
    variant_qualified_name(v, &qn);
    if (best)
        nya_raise(I, ERR_ATTRIBUTE, "%s has no attribute '%s'. Did you mean '%s'?", qn.data, name, best);
    else nya_raise(I, ERR_ATTRIBUTE, "%s has no attribute '%s'.", qn.data, name);
    buf_free(&qn);
    free(cands);
    return false;
}

bool breed_attr_set(Interp *I) {
    return nya_raise(I, ERR_ATTRIBUTE, "Breed values can't be changed.");
}

bool breed_units(Interp *I, ObjBreed *b, Value *out) {
    for (int i = 0; i < b->count; i++)
        if (b->variants[i].nfields > 0)
            return nya_raise(I, ERR_TYPE, "Can't loop over breed %s: some of its variants carry values.",
                             b->name->chars);
    ROOT(I, V_OBJ(b));
    ObjTuple *t = tuple_new(I, b->count);
    UNROOT(I, 1);
    for (int i = 0; i < b->count; i++) t->items[i] = V_OBJ(b->variants[i].unit_or_ctor);
    *out = V_OBJ(t);
    return true;
}

bool breed_matches(const ObjBreed *b, Value v) {
    return IS_VARIANT(v) && !AS_VARIANT(v)->is_ctor && AS_VARIANT(v)->breed == b;
}
