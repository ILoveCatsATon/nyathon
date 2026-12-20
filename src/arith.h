#ifndef NYA_ARITH_H
#define NYA_ARITH_H

/* Kept out of interp.h: token.h's TokenType clashes with <windows.h>, which some files include. */
#include "interp.h"
#include "token.h"

/* int OP int for + - * // % (a TokenType). The one home of the integer rules: overflow checks,
 * floor division and modulo signs, and their errors. Used by arith(), by the inline int path
 * in N_BINARY and by the VM, which keeps the error text and type the same. Both operands are plain ints, so
 * nothing here needs a GC root. */
static inline bool int_arith(Interp *I, int op, int64_t x, int64_t y, Value *out) {
    int64_t r;
    switch (op) {
    case TOK_PLUS:
        if (__builtin_add_overflow(x, y, &r)) return arith_overflow(I, op);
        *out = V_INT(r);
        return true;
    case TOK_MINUS:
        if (__builtin_sub_overflow(x, y, &r)) return arith_overflow(I, op);
        *out = V_INT(r);
        return true;
    case TOK_STAR:
        if (__builtin_mul_overflow(x, y, &r)) return arith_overflow(I, op);
        *out = V_INT(r);
        return true;
    case TOK_SLASH_SLASH:
        if (y == 0) return arith_zero_div(I);
        if (x == INT64_MIN && y == -1) return arith_overflow(I, op);
        r = x / y;
        if ((x % y != 0) && ((x < 0) != (y < 0))) r--;
        *out = V_INT(r);
        return true;
    default: /* TOK_PERCENT */
        if (y == 0) return arith_zero_div(I);
        r = y == -1 ? 0 : x % y;
        if (r != 0 && ((r < 0) != (y < 0))) r += y;
        *out = V_INT(r);
        return true;
    }
}

#endif
