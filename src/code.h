/* Code objects of the bytecode VM (vm.c runs them, compile.c builds them from the AST).
 *
 * Instruction format: a code object is an array of 32-bit words. An instruction is its first
 * word, `op | A << 8` (A: 24 bits, usually the destination register), followed by a fixed number
 * of operand words for that opcode (the second argument of NYA_OPCODES). An operand word is a
 * register number, a jump target (an absolute word index), a plain number, or an "RK" operand:
 * with VM_KBIT set it names constant k[w & ~VM_KBIT], otherwise register w.
 *
 * Registers: one window per frame. In a function whose env does not escape (func.env_escapes
 * false), local slot i is register i; temporaries follow at nlocals. Otherwise (and at module
 * level) there are no register locals: locals stay in the call's ObjEnv and every register is a
 * temporary. Above the nregs Value registers the window holds nslots scope slots, one per open
 * for loop and per catch/always handler being run (a slot is an Iter or a ParkedError; the GC does
 * not mark them: each roots what it holds itself).
 *
 * Positions: nodes[ip] is the AST node the instruction starting at word ip reports errors at
 * (the node the tree-walker has in I->cur_node at the same point), or NULL when it leaves
 * I->cur_node alone: either it cannot fail, or (UNPACK, REPPREP, ITEREND) the compiler made
 * I->cur_node exact before it (POS instructions, see tw_last in compile.c). Operand words have NULL. A code object never outlives its AST: a function's
 * code is owned by the function, which already points into the AST (decl), and module code lives
 * only while the module's top level runs. */
#ifndef NYA_CODE_H
#define NYA_CODE_H

#include "value.h"

#define VM_KBIT 0x80000000u /* RK operand: a constant, not a register */
#define VM_NONE 0xffffffffu /* "no register" / "no constant" operand */

/* X(name, words): every opcode with its total size in words. Operand order follows the name. */
#define NYA_OPCODES(X)                                                                              \
    X(HALT, 1)                                                                                      \
    X(MOVE, 2)      /* A = R[w1] */                                                                 \
    X(LOADK, 2)     /* A = k[w1] */                                                                 \
    X(CHKDEF, 1)    /* local register A must have a value (else the "no value yet" NameError) */    \
    X(GETENV, 3)    /* A = env at depth w1, slot w2 (checked for a value) */                        \
    X(SETENV, 4)    /* env at depth w2, slot w3 = RK w1 (no type to check) */                       \
    X(BINDNAME, 4)  /* bind RK w1 to the name node, bind mode w2, declared type k[w3] or none */    \
    X(TYPECHK, 3)   /* RK w1 must match the declared type k[w2] of the name node (A = 1: the type \
                       can read locals, so copy the register locals into the env first) */       \
    X(GETGLOBAL, 2) /* A = the global named by the node, through cache w1 */                       \
    X(SETGLOBAL, 5) /* global = RK w1 through cache w2, bind mode w3, declared type k[w4] or none */ \
    X(ADD, 3) X(SUB, 3) X(MUL, 3) X(IDIV, 3) X(MOD, 3) /* A = RK w1 op RK w2 */                     \
    X(BINOP, 4)     /* A = RK w1 op RK w2, op = w3 (a TokenType) */                                 \
    X(NEG, 2)       /* A = -RK w1 */                                                                \
    X(UNOP, 3)      /* A = op RK w1, op = w2 */                                                     \
    X(NOT, 2)       /* A = not RK w1 */                                                             \
    X(LT, 3) X(LE, 3) X(GT, 3) X(GE, 3) X(EQ, 3) X(NE, 3) /* A = RK w1 op RK w2 */                  \
    X(CMP, 4)       /* A = RK w1 op RK w2, op = w3 (in, not in, is, is not) */                      \
    X(JMP, 2)       /* go to w1 */                                                                  \
    X(JMPF, 2) X(JMPT, 2) /* go to w1 if R[A] is falsy / truthy */                                  \
    X(JMPV, 2) X(JMPNV, 2) /* go to w1 if R[A] is void / is not void */                             \
    X(TOSTR, 2)     /* A = text of RK w1 for the template part node */                              \
    X(CONCAT, 3)    /* A = R[w1] + ... + R[w1 + w2 - 1] (strings) */                                \
    X(RANGE, 5)     /* A = RK w1 .. RK w2 by RK w3, exclusive = w4 */                               \
    X(CALL, 3)      /* A = R[w1](R[w1 + 1], ..., R[w1 + w2]) */                                     \
    X(CALLX, 4)     /* A = R[w1](*list R[w2], **dict R[w3]); w2/w3 may be none */                   \
    X(LISTNEW, 2)   /* A = [] with room for w1 items */                                             \
    X(LISTADD, 2)   /* R[A].append(RK w1) */                                                        \
    X(SPREAD, 3)    /* every item of RK w1 into list (w2 = 0) or set (w2 = 1) R[A] */               \
    X(ARGSPREAD, 2) /* `*RK w1` call argument: its items appended to list R[A] */                   \
    X(TOTUPLE, 2)   /* A = tuple of list R[w1] */                                                   \
    X(TUPLE, 3)     /* A = (R[w1], ..., R[w1 + w2 - 1]) */                                          \
    X(SETNEW, 1)    /* A = empty set */                                                             \
    X(SETADD, 2)    /* add RK w1 to set R[A] */                                                     \
    X(DICTNEW, 1)   /* A = {} */                                                                    \
    X(DICTSET, 3)   /* R[A][RK w1] = RK w2 */                                                       \
    X(DICTMERGE, 2) /* `**RK w1` in a dict literal R[A] */                                          \
    X(KWADD, 3)     /* keyword argument k[w1] = RK w2 into dict R[A] */                             \
    X(KWMERGE, 2)   /* `**RK w1` call argument into dict R[A] */                                    \
    X(INDEX, 3)     /* A = RK w1[RK w2] */                                                          \
    X(SETINDEX, 4)  /* RK w1[RK w2] = RK w3 */                                                      \
    X(SLICE, 5)     /* A = RK w1[RK w2 : RK w3 : RK w4] (void = not given) */                       \
    X(SETSLICE, 6)  /* RK w1[RK w2 : RK w3 : RK w4] = RK w5 */                                      \
    X(GETATTR, 3)   /* A = RK w1 . node's name; errors at node k[w2] (none: keep I->cur_node) */   \
    X(GETATTRQ, 3)  /* the current value for `x.a OP= v`, at the node; w2 = 1 for `??=` */          \
    X(SETATTR, 3)   /* RK w1 . node's name = RK w2 */                                               \
    X(MKFUNC, 1)    /* A = new function of the N_FUNC/N_LAMBDA node, closing over the frame env */  \
    X(DEFGLOBAL, 2) /* module-level `think`: binds RK w1 to the node's name like `cat` */           \
    X(FORPREP, 2)   /* start iterating R[A] in for slot w1 */                                       \
    X(FORNEXT, 3)   /* A = next item of for slot w1; when done, close it and go to w2 */            \
    X(ITEREND, 2)   /* close for slot w1 early (scratch, leap or bring_back out of the loop) */      \
    X(POLL, 1)      /* loop safe point: Ctrl+C */                                                   \
    X(REPPREP, 1)   /* R[A] must be a repeat count */                                               \
    X(POS, 1)       /* I->cur_node = the node (only where the tree-walker's position is dynamic) */ \
    X(REPNEXT, 3)   /* if counter R[w1] reached count R[A] go to w2, else count it */               \
    X(RET, 2)       /* bring back RK w1 */                                                          \
    X(RETV, 1)      /* bring back void */                                                           \
    X(ADOPT, 1)     /* the N_ADOPT statement */                                                     \
    X(EXPRSTMT, 1)  /* R[A] is an expression statement's value */                                   \
    X(UNPACK, 5)    /* R[w2 ..] = the w3 values RK w1 unpacks into, *star target at w4 (or none) */ \
    X(SHOO, 2)      /* `shoo` the name node: register local w1, or (none) an env local or global */ \
    X(DELINDEX, 3)  /* shoo RK w1[RK w2] */                                                        \
    X(DELSLICE, 5)  /* shoo RK w1[RK w2 : RK w3 : RK w4] */                                        \
    X(DELATTR, 2)   /* shoo RK w1 . node's name */                                                  \
    X(DEFER, 1)     /* defer the node's expression (it runs when the call or module ends) */        \
    X(HISS, 2)      /* hiss RK w1 (none: a bare hiss, the error being handled) */                   \
    X(INSIST, 2)    /* the insist at the node failed: raise it, with message RK w1 (or none) */     \
    X(CATCHENTER, 2) /* park the pending error in slot A, or, for a signal (exit, close, interrupt:  \
                        no catch takes those), go to w1 with it still pending */                     \
    X(CATCHTEST, 4) /* does the error parked in slot w1 match catch type k[w2]? else go to w3 (A = 1: \
                       the type can read locals, so copy the register locals into the env first) */ \
    X(CATCHERR, 2)  /* A = the error parked in slot w1 */                                           \
    X(HANDLING, 1)  /* the catch body of slot A starts: a bare hiss re-raises its error */          \
    X(PARKEND, 1)   /* the catch body of slot A is over: forget its error, close the slot */        \
    X(CATCHNOMATCH, 1) /* no catch took the error: put it back (if parked) and carry on unwinding */ \
    X(PARK, 1)      /* an always block runs for an error: park it in slot A */                      \
    X(ALWAYSEND, 1) /* the always block of slot A finished: the parked error goes on */             \
    X(ALWAYSFAIL, 1) /* the always block of slot A raised an error: it replaces the parked one,      \
                        unless that is an interrupt (or an exit against a cancel or interrupt) */    \
    X(PARKEXIT, 1)  /* bring_back, scratch or leap out of the always block of slot A: ignored while \
                       an interrupt is parked (it goes on), else the parked error is forgotten */ \
    X(MATCH, 3)     /* A = does RK w1 match the pattern at the node? (binds the captures; w2 bit 0: copy the \
                       register locals into the env first, bit 1: copy them back after) */          \
    X(MATCHFAIL, 2) /* no case of the match expression at the node matched RK w1: MatchError */       \
    X(DECORATED, 1) /* the decorated function statement at the node */                                 \
    X(COMP, 3)      /* A = the comprehension code k[w2] run on the iterable in R[w1], in a new env under this one */ \
    X(CFORNEXT, 3)  /* FORNEXT that leaves I->cur_node alone (comprehensions) */ \
    X(DKEY, 3)      /* A = value of string key k[w2] of dict RK w1, for the name node (`cat {a} = d`) */ \
    X(CLAN, 1)      /* the clan statement at the node: defines it and binds its name */              \
    X(BREED, 1)     /* the breed statement at the node */                                          \
    X(ELDER, 3)     /* A = `elder.name` of the node, with myself = RK w1; the owner clan is that of the env w2 levels up */ \
    X(DROP, 2)      /* generator code: give RK w1 to the resumer and pause here (the node, if any, is where it reports) */ \
    X(GENEXP, 3)    /* A = a generator running the generator expression code k[w2] on the iterable in R[w1] */ \
    X(WITHENTER, 4) /* `with` item: R[A] is its value; leave() goes to R[w1], the enter() result to R[w2]; the item node is k[w3] (the node is where the lookups report) */ \
    X(WITHLEAVE, 1) /* normal way out of a `with` item: call leave R[A] with void, at the node (the item expression) */ \
    X(WITHFAIL, 1)  /* error way out of a `with` item: call leave R[A] with the pending error, which goes on (or is replaced); at the node */ \
    X(WAITFOR, 2)   /* A = wait_for RK w1, at the node */

enum {
#define X(n, w) OP_##n,
    NYA_OPCODES(X)
#undef X
    OP_COUNT
};

/* Bind modes (BINDNAME/SETGLOBAL w-operand): how a store treats the name, as BindCtx does. */
enum { BIND_CREATE = 1, BIND_DECL = 2, BIND_FIXED = 4 };

/* One try/catch/always region: an error raised by an instruction in [start, end) (or by the call it
 * waits for) closes the scope slots above `depth`, innermost first, and goes on at `target`. The
 * table lists inner regions before the ones around them: the first entry that fits wins. */
typedef struct HandlerEntry {
    int start, end, target, depth;
} HandlerEntry;

/* The per-site cache of one global name instruction: the eval.c N_NAME cache, moved off the AST.
 * A hit needs gtab to be the running module's globals at version gver, and, for a builtins hit,
 * the builtins at version bver. slotp is never a GC root (see table.h on versions). */
typedef struct GlobalCache {
    const char *name; /* AST string */
    size_t len;
    uint64_t hash;
    struct Table *gtab;
    Value *slotp;
    uint64_t gver, bver;
    bool in_builtins;
} GlobalCache;

typedef struct ObjCode {
    Obj obj;
    uint32_t *ins;
    int nins;
    Value *k;
    int nk;
    int nregs, nlocals, nslots;
    Node **nodes; /* one per instruction word (see above) */
    GlobalCache *gcache;
    int ngcache;
    HandlerEntry *handlers;
    int nhandlers;
    Node *decl;
} ObjCode;

#define IS_CODE(v) IS_OBJ_TYPE(v, OBJ_CODE)

/* Words of each opcode (an instruction is its first word and its operand words). */
extern const uint8_t code_op_words[OP_COUNT];

ObjCode *code_new(Interp *I, Node *decl);
/* Frees the arrays of a code object (the collector calls this when it sweeps one). */
void code_free_arrays(Interp *I, ObjCode *c);
void code_mark(Interp *I, ObjCode *c);

/* NULL only when the C stack ran out while compiling (the caller raises the RecursionError, nothing
 * else is raised); a node the compiler cannot handle is an internal error (it aborts). */
ObjCode *compile_function(Interp *I, Node *decl);
ObjCode *compile_module(Interp *I, Node *prog);
ObjCode *compile_expr(Interp *I, Node *e); /* one expression evaluated in the running env (no locals of its own) */
void code_position(const ObjCode *c, int ip, int *line, int *col);

#endif
