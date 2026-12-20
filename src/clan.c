/* User clans: definition, instantiation, fields.
 *
 * GC: every heap value held across an allocation or a call into Nyathon code
 * is rooted. Field and default expressions run with I->env = the env the clan
 * statement ran in (ClanField.env), restored on every path. */
#include "clan.h"

#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "buf.h"
#include "call.h"
#include "collections.h"
#include "common.h"
#include "diag.h"
#include "errors.h"
#include "gc.h"
#include "handle.h"
#include "modules.h"
#include "object.h"
#include "table.h"
#include "vm.h"

/* ---- lookup ---- */

static Value *find_in(const Table *t, const char *name) {
    size_t len = strlen(name);
    return table_get_str((Table *)t, name, len, str_hash_bytes(name, len));
}

Value *clan_find_method(const ObjClan *c, const char *name) {
    for (; c; c = c->parent) {
        Value *m = find_in(&c->methods, name);
        if (m) return m;
    }
    return NULL;
}

Value *clan_find(const ObjClan *c, const char *name, ObjClan **where) {
    for (; c; c = c->parent) {
        Value *m = find_in(&c->methods, name);
        if (!m) m = find_in(&c->attrs, name);
        if (m) {
            if (where) *where = (ObjClan *)c;
            return m;
        }
    }
    return NULL;
}

const ClanField *clan_field(const ObjClan *c, const char *name) {
    size_t len = strlen(name);
    for (int i = 0; i < c->nfields; i++) {
        const ObjStr *fn = c->fields[i].name;
        if (fn->len == len && memcmp(fn->chars, name, len) == 0) return &c->fields[i];
    }
    return NULL;
}

bool clan_is_fixed(const ObjClan *c, const char *name) {
    for (; c; c = c->parent)
        if (c->fixed.live > 0 && find_in(&c->fixed, name)) return true;
    return false;
}

/* ---- field type checks ---- */

/* After module_enter: the file and text of the clan statement itself (a REPL input is not the
 * module's display/code). */
static void field_source(Interp *I, const ClanField *f) {
    if (!f->file) return;
    I->cur_file = f->file;
    I->cur_src = f->src;
    I->cur_src_len = f->src_len;
}

/* Evaluates f's type against v with I->env = f->env. *match gets the verdict. */
static bool field_matches(Interp *I, const ClanField *f, Value v, bool *match) {
    ObjEnv *prev = I->env;
    ROOT(I, prev ? V_OBJ(prev) : V_VOID);
    ROOT(I, v);
    I->env = f->env;
    ModuleSwap sw; /* the type is read in the declaring module and file */
    module_enter(I, f->module, &sw);
    field_source(I, f);
    bool ok = type_matches(I, f->type, v, match);
    module_leave(I, &sw);
    I->env = prev;
    UNROOT(I, 2);
    return ok;
}

/* `'x' is declared float but got str "a".` at `at`. */
static bool declared_error(Interp *I, const ClanField *f, Value v, Node *at) {
    Buf tt, rr;
    buf_init(&tt);
    buf_init(&rr);
    type_text(f->type, &tt);
    if (!value_brief(I, v, &rr)) {
        buf_free(&tt);
        buf_free(&rr);
        return false;
    }
    I->cur_node = at;
    nya_raise(I, ERR_TYPE, "'%s' is declared %s but got %s.", f->name->chars,
              tt.data ? tt.data : "?", rr.data ? rr.data : "");
    buf_free(&tt);
    buf_free(&rr);
    return false;
}

static bool check_field(Interp *I, const ClanField *f, Value v, Node *at) {
    if (!f->type) return true;
    bool match;
    if (!field_matches(I, f, v, &match)) return false;
    return match || declared_error(I, f, v, at);
}

/* ---- decorators ---- */

/* Evaluates the decorator expressions of `ds` top to bottom, builds the decorated value with
 * `make`, then applies the decorators bottom-up. *out is the result, UNROOTED. */
bool decorate(Interp *I, NodeList *ds, DecoMake make, void *arg, Value *out) {
    Value *dv = malloc(size_mul((size_t)(ds->count ? ds->count : 1), sizeof(Value)));
    if (!dv) buf_oom();
    int nroot = 0;
    bool ok = true;
    for (int i = 0; i < ds->count && ok; i++) {
        ok = vm_eval(I, ds->items[i], &dv[i]);
        if (ok) {
            ROOT(I, dv[i]);
            nroot++;
        }
    }
    Value v = V_VOID;
    if (ok) {
        ok = make(I, arg, &v);
        if (ok) {
            ROOT(I, v);
            nroot++;
        }
    }
    for (int i = ds->count - 1; i >= 0 && ok; i--) {
        I->cur_node = ds->items[i];
        Value res;
        ok = call_value(I, dv[i], 1, &v, NULL, &res);
        if (ok) {
            v = res;
            ROOT(I, v);
            nroot++;
        }
    }
    if (ok) *out = v;
    UNROOT(I, nroot);
    free(dv);
    return ok;
}

/* ---- methods ---- */

static bool make_method(Interp *I, void *arg, Value *out) {
    Node *m = ((Node **)arg)[0];
    ObjFunction *fn = function_new(I, m, I->env);
    fn->owner = (ObjClan *)((Node **)arg)[1];
    *out = V_OBJ(fn);
    return true;
}

/* Defines method `m` (an N_FUNC, possibly wrapped by `deco`) on c: @property creates an
 * ObjProperty in attrs, @NAME.setter fills in its setter, other decorators transform the
 * function and the result becomes the member. */
static bool define_method(Interp *I, ObjClan *c, Node *m, Node *deco) {
    Value v;
    void *arg[2] = {m, c};
    if (deco) {
        if (!decorate(I, &deco->as.deco.decorators, make_method, arg, &v)) return false;
    } else {
        make_method(I, arg, &v);
    }
    ROOT(I, v);
    ObjStr *key = str_intern(I, m->as.func.name, strlen(m->as.func.name));
    bool ok = true;
    if (m->as.func.is_property) {
        ObjProperty *pr = property_new(I, key, v);
        Value pv = V_OBJ(pr);
        ROOT(I, pv);
        ok = table_set(I, &c->attrs, V_OBJ(key), pv);
        UNROOT(I, 1);
    } else if (m->as.func.is_setter) {
        Value *pv = find_in(&c->attrs, m->as.func.name);
        NYA_ASSERT(pv && IS_PROPERTY(*pv)); /* the parser required the property earlier */
        AS_PROPERTY(*pv)->setter = v;
    } else {
        ok = table_set(I, &c->methods, V_OBJ(key), v);
    }
    UNROOT(I, 1);
    return ok;
}

/* ---- definition ---- */

static bool is_field_decl(const Node *m) {
    return m->kind == N_DECL && !m->as.decl.fixed && m->as.decl.type;
}

/* Names can't change kind across inheritance: a parent FIELD can't be redeclared (as a field,
 * method, property or attribute) and a parent PROPERTY can't become a field (reads and writes
 * would silently split). false = TypeError raised at the clan statement. */
static bool parent_conflict(Interp *I, Node *n, const ObjClan *parent, const char *name,
                            bool as_field) {
    if (!parent) return true;
    if (clan_field(parent, name)) {
        const ObjClan *def = parent; /* the clan that declared it */
        while (def->parent && clan_field(def->parent, name)) def = def->parent;
        I->cur_node = n;
        return nya_raise(I, ERR_TYPE, "'%s' is already a field of parent clan %s.", name,
                         def->name->chars);
    }
    if (as_field) {
        ObjClan *where;
        Value *pm = clan_find(parent, name, &where);
        if (pm && IS_PROPERTY(*pm)) {
            I->cur_node = n;
            return nya_raise(I, ERR_TYPE, "'%s' is already a property of parent clan %s.", name,
                             where->name->chars);
        }
    }
    return true;
}

bool clan_define(Interp *I, Node *n, Value *out) {
    ObjClan *parent = NULL;
    int nroot = 0;
    if (n->as.clan.parent) { /* `clan Lion(Cat):` the parent is evaluated now */
        Value pv;
        if (!vm_eval(I, n->as.clan.parent, &pv)) return false;
        I->cur_node = n;
        if (!IS_CLAN(pv))
            return nya_raise(I, ERR_TYPE, "A clan can only inherit from another clan, got %s.",
                             value_type_name(pv));
        if (AS_CLAN(pv)->builtin_type >= 0 || AS_CLAN(pv)->handle_type || AS_CLAN(pv)->is_record)
            return nya_raise(I, ERR_TYPE, "A clan can't inherit from the built-in type '%s'.",
                             AS_CLAN(pv)->name->chars);
        parent = AS_CLAN(pv);
        ROOT(I, pv);
        nroot++;
    }
    ObjStr *cname = str_intern(I, n->as.clan.name, strlen(n->as.clan.name));
    ObjClan *c = clan_new(I, cname, parent);
    ROOT(I, V_OBJ(c));
    nroot++;
    c->decl = n;
    c->closure = I->env;
    NodeList *ms = &n->as.clan.members;
    int nf = 0;
    for (int i = 0; i < ms->count; i++)
        if (is_field_decl(ms->items[i])) nf++;
    int pf = parent ? parent->nfields : 0; /* inherited fields come first */
    if (pf + nf > 0) {
        c->fields = calloc((size_t)(pf + nf), sizeof(ClanField));
        if (!c->fields) buf_oom();
        for (int i = 0; i < pf; i++) c->fields[i] = parent->fields[i];
        c->nfields = pf + nf; /* zeroed slots are skipped by the GC until filled */
    }
    int fi = pf;
    bool ok = true;
    for (int i = 0; ok && i < ms->count; i++) {
        Node *m = ms->items[i];
        Node *deco = NULL;
        if (m->kind == N_DECORATED) {
            deco = m;
            m = m->as.deco.target;
        }
        if (m->kind == N_FUNC) {
            ok = parent_conflict(I, n, parent, m->as.func.name, false);
            if (ok) ok = define_method(I, c, m, deco);
            continue;
        }
        const char *name = m->as.decl.targets.items[0]->as.name.name;
        if (!is_field_decl(m) && !parent_conflict(I, n, parent, name, false)) {
            ok = false;
            break;
        }
        ObjStr *key = str_intern(I, name, strlen(name));
        if (is_field_decl(m)) {
            if (!parent_conflict(I, n, parent, name, true)) {
                ok = false;
                break;
            }
            ClanField *f = &c->fields[fi++];
            f->name = key;
            f->type = m->as.decl.type;
            f->def = m->as.decl.value;
            f->env = I->env;
            f->module = I->module;
            f->file = I->cur_file;
            f->src = I->cur_src;
            f->src_len = I->cur_src_len;
            continue;
        }
        Value v;
        ok = vm_eval(I, m->as.decl.value, &v);
        if (!ok) break;
        ROOT(I, v);
        if (m->as.decl.type) { /* `fixed X: T = v` */
            ClanField tf = { key, m->as.decl.type, NULL, I->env, I->module, I->cur_file, I->cur_src,
                             I->cur_src_len };
            ok = check_field(I, &tf, v, m);
        }
        if (ok) ok = table_set(I, &c->attrs, V_OBJ(key), v);
        if (ok && m->as.decl.fixed) ok = table_set(I, &c->fixed, V_OBJ(key), V_VOID);
        UNROOT(I, 1);
    }
    if (ok) c->is_data = c->nfields > 0 && !clan_find_method(c, "born");
    UNROOT(I, nroot);
    if (ok) *out = V_OBJ(c);
    return ok;
}

/* ---- instantiation ---- */

static bool store_field(Interp *I, ObjInstance *inst, const ClanField *f, Value v) {
    ROOT(I, v);
    bool ok = table_set(I, &inst->fields, V_OBJ(f->name), v);
    UNROOT(I, 1);
    return ok;
}

/* Evaluates f's default in its env, checks it and stores it on inst. */
static bool field_default(Interp *I, ObjInstance *inst, const ClanField *f, Node *site) {
    ObjEnv *prev = I->env;
    ROOT(I, prev ? V_OBJ(prev) : V_VOID);
    I->env = f->env;
    ModuleSwap sw; /* the default runs in the module (and file) of its clan statement */
    module_enter(I, f->module, &sw);
    field_source(I, f);
    Value v;
    call_frame_push(I, "<field default>", I->cur_file, site); /* the default shows as a frame */
    bool ok = vm_eval(I, f->def, &v);
    I->nframes--;
    module_leave(I, &sw);
    I->env = prev;
    UNROOT(I, 1);
    if (!ok) return false;
    ROOT(I, v);
    ok = check_field(I, f, v, site) && store_field(I, inst, f, v);
    UNROOT(I, 1);
    return ok;
}

static bool all_defaults(Interp *I, ObjInstance *inst, Node *site) {
    ObjClan *c = inst->clan;
    for (int i = 0; i < c->nfields; i++)
        if (c->fields[i].def && !field_default(I, inst, &c->fields[i], site)) return false;
    return true;
}

/* `Point(3, 4)`: the fields are the parameters, in order. Wording follows call.c. */
static bool auto_construct(Interp *I, ObjInstance *inst, int argc, Value *argv, ObjDict *kwargs,
                           Node *site) {
    ObjClan *c = inst->clan;
    const char *cn = c->name->chars;
    int nf = c->nfields, required = 0;
    for (int i = 0; i < nf; i++)
        if (!c->fields[i].def) required++;
    I->cur_node = site;
    if (argc > nf) {
        if (required == nf)
            return nya_raise(I, ERR_TYPE, "%s() takes %d argument%s but got %d.", cn, nf,
                             nf == 1 ? "" : "s", argc);
        return nya_raise(I, ERR_TYPE, "%s() takes %d to %d arguments but got %d.", cn, required, nf,
                         argc);
    }
    bool *given = calloc((size_t)nf + 1, sizeof(bool));
    if (!given) buf_oom();
    bool ok = true;
    for (int i = 0; i < argc && ok; i++) {
        given[i] = true;
        ok = store_field(I, inst, &c->fields[i], argv[i]);
    }
    if (ok && kwargs) {
        for (int j = 0; j < kwargs->t.count && ok; j++) {
            struct Entry *e = &kwargs->t.entries[j];
            if (e->deleted) continue;
            const char *key = AS_STR(e->key)->chars;
            int hit = -1;
            for (int i = 0; i < nf; i++)
                if (strcmp(c->fields[i].name->chars, key) == 0) hit = i;
            if (hit >= 0) {
                if (given[hit]) {
                    I->cur_node = site;
                    ok = nya_raise(I, ERR_TYPE, "%s() got multiple values for argument '%s'.", cn,
                                   key);
                } else {
                    given[hit] = true;
                    ok = store_field(I, inst, &c->fields[hit], e->value);
                }
                continue;
            }
            const char **cands = malloc(size_mul((size_t)nf + 1, sizeof(char *)));
            if (!cands) buf_oom();
            for (int i = 0; i < nf; i++) cands[i] = c->fields[i].name->chars;
            const char *best = closest_name(key, cands, nf);
            free(cands);
            I->cur_node = site;
            if (best)
                nya_raise(I, ERR_TYPE, "%s() got an unexpected argument '%s'. Did you mean '%s'?",
                          cn, key, best);
            else nya_raise(I, ERR_TYPE, "%s() got an unexpected argument '%s'.", cn, key);
            ok = false;
        }
    }
    for (int i = 0; ok && i < nf; i++) { /* missing: defaults, or an error */
        if (given[i]) continue;
        if (!c->fields[i].def) {
            I->cur_node = site;
            ok = nya_raise(I, ERR_TYPE, "%s() is missing argument '%s'.", cn,
                           c->fields[i].name->chars);
        } else {
            ok = field_default(I, inst, &c->fields[i], site);
        }
    }
    for (int i = 0; ok && i < nf; i++) { /* types of the given values */
        if (!given[i]) continue;
        const ClanField *f = &c->fields[i];
        Value *v = table_get_str(&inst->fields, f->name->chars, f->name->len, f->name->hash);
        bool match;
        ok = field_matches(I, f, *v, &match);
        if (!ok || match) continue;
        Buf tt, rr;
        buf_init(&tt);
        buf_init(&rr);
        type_text(f->type, &tt);
        if (value_brief(I, *v, &rr)) {
            I->cur_node = site;
            nya_raise(I, ERR_TYPE, "%s() argument '%s' should be %s but got %s.", cn,
                      f->name->chars, tt.data ? tt.data : "?", rr.data ? rr.data : "");
        }
        buf_free(&tt);
        buf_free(&rr);
        ok = false;
    }
    free(given);
    return ok;
}

bool clan_instantiate(Interp *I, ObjClan *c, int argc, Value *argv, ObjDict *kwargs, Value *out) {
    Node *site = I->cur_node;
    ROOT(I, V_OBJ(c));
    ObjInstance *inst;
    if (clan_is_error(I, c)) { /* message = "" and type = the clan name come first */
        inst = error_instance_new(I, c, str_intern(I, "", 0));
    } else {
        inst = instance_new(I, c);
    }
    ROOT(I, V_OBJ(inst));
    bool ok = true;
    Value *bm = clan_find_method(c, "born");
    int nkw = kwargs ? kwargs->t.live : 0;
    if (bm) {
        Value born = *bm;
        ROOT(I, born);
        ok = all_defaults(I, inst, site);
        if (ok) {
            I->cur_node = site;
            Value ret;
            ok = call_method(I, V_OBJ(inst), born, argc, argv, kwargs, &ret);
            if (ok && !IS_VOID(ret)) {
                I->cur_node = site;
                ok = nya_raise(I, ERR_TYPE, "born() should not bring back a value.");
            }
        }
        UNROOT(I, 1);
    } else if (c->is_data) {
        ok = auto_construct(I, inst, argc, argv, kwargs, site);
    } else if (argc > 0 || nkw > 0) {
        I->cur_node = site;
        ok = nya_raise(I, ERR_TYPE, "%s() takes 0 arguments but got %d.", c->name->chars,
                       argc + nkw);
    } else {
        ok = all_defaults(I, inst, site);
    }
    UNROOT(I, 2);
    if (!ok) return false;
    I->cur_node = site;
    *out = V_OBJ(inst);
    return true;
}

/* ---- attribute writes ---- */

static bool fixed_error(Interp *I, const char *name, Node *at) {
    I->cur_node = at;
    return nya_raise(I, ERR_TYPE, "'%s' is fixed and can't be changed.", name);
}

bool clan_instance_set(Interp *I, ObjInstance *inst, const char *name, Value v) {
    Node *at = I->cur_node;
    Value *pm = clan_find(inst->clan, name, NULL);
    if (pm && IS_PROPERTY(*pm)) { /* assignment runs the setter (its result is ignored) */
        Value setter = AS_PROPERTY(*pm)->setter;
        if (IS_VOID(setter)) {
            I->cur_node = at;
            return nya_raise(I, ERR_ATTRIBUTE, "'%s' is a read-only property of %s.", name,
                             inst->clan->name->chars);
        }
        Value ret;
        ROOT(I, V_OBJ(inst));
        ROOT(I, v);
        ROOT(I, setter);
        bool ok = call_method(I, V_OBJ(inst), setter, 1, &v, NULL, &ret);
        UNROOT(I, 3);
        I->cur_node = at;
        return ok;
    }
    if (clan_is_fixed(inst->clan, name)) return fixed_error(I, name, at);
    const ClanField *f = clan_field(inst->clan, name);
    if (f && !check_field(I, f, v, at)) return false;
    ROOT(I, v);
    ObjStr *key = str_intern(I, name, strlen(name));
    UNROOT(I, 1);
    return table_set(I, &inst->fields, V_OBJ(key), v);
}

bool clan_attr_set(Interp *I, ObjClan *c, const char *name, Value v) {
    if (clan_is_fixed(c, name)) return fixed_error(I, name, I->cur_node);
    ROOT(I, v);
    ObjStr *key = str_intern(I, name, strlen(name));
    UNROOT(I, 1);
    Table *t = find_in(&c->methods, name) ? &c->methods : &c->attrs;
    return table_set(I, t, V_OBJ(key), v);
}

/* ---- hooks ---- */

bool hook_lookup(Value v, const char *name, Value *method) {
    if (!IS_INSTANCE(v)) return false;
    Value *p = clan_find(AS_INSTANCE(v)->clan, name, NULL);
    if (!p || (!IS_FUNCTION(*p) && !IS_NATIVE(*p) && !IS_BOUND(*p))) return false;
    if (method) *method = *p;
    return true;
}

/* `type repr` for a hook's wrong result, without running user hooks (to_string bringing back
 * itself must not recurse). false = error raised. */
static bool plain_brief(Interp *I, Value v, Buf *b) {
    I->hooks_off++;
    bool ok = value_brief(I, v, b);
    I->hooks_off--;
    return ok;
}

/* Calls hook `name` of v with `argc` arguments. 1 = *out is the result (unrooted), -1 = error.
 * 0 = no such hook (or hooks are off). */
static int run_hook(Interp *I, Value v, const char *name, int argc, Value *argv, Value *out) {
    Value m;
    if (!hook_lookup(v, name, &m)) return 0;
    ROOT(I, v);
    ROOT(I, m);
    for (int i = 0; i < argc; i++) ROOT(I, argv[i]);
    bool ok = call_method(I, v, m, argc, argv, NULL, out);
    UNROOT(I, 2 + argc);
    return ok ? 1 : -1;
}

/* Raises `Cat.hook() <what> but brought back <type repr>.` style errors. */
static int hook_bad(Interp *I, enum ErrorKind kind, Value v, const char *hook, const char *what, Value r,
                    const char *sep, const char *tail) {
    Buf b;
    buf_init(&b);
    ROOT(I, r);
    bool ok = plain_brief(I, r, &b);
    UNROOT(I, 1);
    if (ok)
        nya_raise(I, kind, "%s.%s() %s%s%s%s", AS_INSTANCE(v)->clan->name->chars, hook, what, sep,
                  b.data ? b.data : "", tail);
    buf_free(&b);
    return -1;
}

int hook_to_string(Interp *I, Value v, Buf *out) {
    Value r;
    if (I->hooks_off) return 0;
    int h = run_hook(I, v, "to_string", 0, NULL, &r);
    if (h <= 0) return h;
    if (!IS_STR(r))
        return hook_bad(I, ERR_TYPE, v, "to_string", "should bring back str but brought back ", r, "", ".");
    buf_append(out, AS_STR(r)->chars, AS_STR(r)->len);
    return 1;
}

int hook_length(Interp *I, Value v, int64_t *n) {
    Value r;
    int h = run_hook(I, v, "length", 0, NULL, &r);
    if (h <= 0) return h;
    if (!IS_INT(r))
        return hook_bad(I, ERR_TYPE, v, "length", "should bring back int but brought back ", r, "", ".");
    if (r.as.i < 0) {
        nya_raise(I, ERR_VALUE, "%s.length() brought back %lld, but a length can't be negative.",
                  AS_INSTANCE(v)->clan->name->chars, (long long)r.as.i);
        return -1;
    }
    *n = r.as.i;
    return 1;
}

int hook_contains(Interp *I, Value container, Value item, bool *res) {
    Value r;
    int h = run_hook(I, container, "contains", 1, &item, &r);
    if (h <= 0) return h;
    if (!IS_BOOL(r))
        return hook_bad(I, ERR_TYPE, container, "contains", "should bring back awake or asleep, got ", r, "", ".");
    *res = r.as.b;
    return 1;
}

int hook_hash(Interp *I, Value v, uint64_t *h) {
    Value r;
    if (I->hooks_off) return 0;
    int k = run_hook(I, v, "hash", 0, NULL, &r);
    if (k <= 0) return k;
    if (!IS_INT(r))
        return hook_bad(I, ERR_TYPE, v, "hash", "should bring back int but brought back ", r, "", ".");
    *h = (uint64_t)r.as.i;
    return 1;
}

int hook_iterate(Interp *I, Value v, Value *iterable) {
    Value r;
    int h = run_hook(I, v, "iterate", 0, NULL, &r);
    if (h <= 0) return h;
    /* an instance result is its own iterator, so it must have `next` */
    if (!is_iterable(r) || (IS_INSTANCE(r) && !hook_lookup(r, "next", NULL)))
        return hook_bad(I, ERR_TYPE, v, "iterate", "should bring back something to loop over, got ", r, "", ".");
    *iterable = r;
    return 1;
}

int hook_next(Interp *I, Value v, Value *out) {
    int h = run_hook(I, v, "next", 0, NULL, out);
    if (h > 0) return 1;
    if (h == 0) {
        nya_raise(I, ERR_TYPE, "%s has no next() to step with.", value_type_name(v));
        return -1;
    }
    if (I->has_error && I->error_kind == ERR_STOP_ITERATION) { /* hiss StopIteration() ends the loop */
        ParkedError pk;
        error_park(I, &pk);
        error_drop(I, &pk);
        return 0;
    }
    return -1;
}
/* ---- operator overloading ---- */

const char *op_method_name(int op) {
    switch (op) {
    case TOK_PLUS: return "operator +";
    case TOK_MINUS: return "operator -";
    case TOK_STAR: return "operator *";
    case TOK_SLASH: return "operator /";
    case TOK_SLASH_SLASH: return "operator //";
    case TOK_PERCENT: return "operator %";
    case TOK_STAR_STAR: return "operator **";
    case TOK_EQUAL_EQUAL: return "operator ==";
    case TOK_LESS: return "operator <";
    default: return NULL;
    }
}

/* Runs operator method `name` of v. 1 = *out is the result (unrooted), 0 = v has none, -1 = error.
 * Unless allow_void, a void result is the TypeError that points at the missing bring_back. */
static int run_op(Interp *I, Value v, const char *name, int argc, Value *argv, Value *out, bool allow_void) {
    int h = run_hook(I, v, name, argc, argv, out);
    if (h <= 0) return h;
    if (!allow_void && IS_VOID(*out)) {
        nya_raise(I, ERR_TYPE, "%s's '%s' brought back void. Did you forget 'bring_back'?",
                  AS_INSTANCE(v)->clan->name->chars, name);
        return -1;
    }
    return 1;
}

/* operator ==/< must bring back a bool. */
static int bool_result(Interp *I, Value self, const char *name, Value r, bool *res) {
    if (IS_BOOL(r)) {
        *res = r.as.b;
        return 1;
    }
    Buf b;
    buf_init(&b);
    ROOT(I, r);
    bool ok = plain_brief(I, r, &b);
    UNROOT(I, 1);
    if (ok)
        nya_raise(I, ERR_TYPE, "%s's '%s' should bring back awake or asleep, got %s.",
                  AS_INSTANCE(self)->clan->name->chars, name, b.data ? b.data : "");
    buf_free(&b);
    return -1;
}

int op_binary(Interp *I, int op, Value a, Value b, Value *out) {
    const char *nm = op_method_name(op);
    if (!nm || !IS_INSTANCE(a)) return 0;
    return run_op(I, a, nm, 1, &b, out, false);
}

int hook_equal(Interp *I, Value a, Value b, bool *eq) {
    static const char *nm = "operator ==";
    if (I->hooks_off) return 0;
    Value self = a, other = b, r;
    if (!(IS_INSTANCE(a) && hook_lookup(a, nm, NULL))) { /* left first, then right */
        if (!(IS_INSTANCE(b) && hook_lookup(b, nm, NULL))) return 0;
        self = b;
        other = a;
    }
    int h = run_op(I, self, nm, 1, &other, &r, false);
    if (h <= 0) return h;
    return bool_result(I, self, nm, r, eq);
}

/* a < b through the left value's `operator <`. */
static int op_less(Interp *I, Value a, Value b, bool *lt) {
    Value r;
    int h = run_op(I, a, "operator <", 1, &b, &r, false);
    if (h <= 0) return h;
    return bool_result(I, a, "operator <", r, lt);
}

int op_compare(Interp *I, int op, Value a, Value b, bool *res) {
    if (!IS_INSTANCE(a) || !hook_lookup(a, "operator <", NULL)) return 0;
    bool lt;
    ROOT(I, a);
    ROOT(I, b);
    int h = op_less(I, a, b, &lt);
    int out = h;
    if (h > 0) {
        if (op == TOK_LESS) *res = lt;
        else if (op == TOK_GREATER_EQUAL) *res = !lt;
        else if (lt) *res = op == TOK_LESS_EQUAL; /* <= true, > false */
        else {
            bool eq;
            if (!value_equal(I, a, b, &eq)) out = -1;
            else *res = op == TOK_LESS_EQUAL ? eq : !eq;
        }
    }
    UNROOT(I, 2);
    return out;
}

int op_unary_minus(Interp *I, Value a, Value *out) {
    if (!IS_INSTANCE(a)) return 0;
    return run_op(I, a, "operator unary -", 0, NULL, out, false);
}

int op_index_get(Interp *I, Value obj, Value key, Value *out) {
    if (!IS_INSTANCE(obj)) return 0;
    return run_op(I, obj, "operator []", 1, &key, out, false);
}

int op_index_set(Interp *I, Value obj, Value key, Value v) {
    if (!IS_INSTANCE(obj)) return 0;
    Value args[2] = {key, v}, r;
    return run_op(I, obj, "operator []=", 2, args, &r, true);
}
