/* `match` at run time. Parsing is parse_match.c. */
#ifndef NYA_MATCH_H
#define NYA_MATCH_H

#include "ast.h"
#include "interp.h"

/* Tries `pat` (any N_PAT_* node) against v (rooted by the caller). *matched says whether it
 * matched; the captures are bound together, only when it did. false = error raised (a user
 * `==`, a hook, a bad class pattern, ...). */
bool match_pattern(Interp *I, Node *pat, Value v, bool *matched);

/* N_MATCH as a statement: the first case whose pattern matches and whose guard is truthy runs;
 * nothing runs when none does. scratch/leap/bring_back in a case body propagate. */
ExecStatus exec_match(Interp *I, Node *n, Value *ret, const char **label);

/* N_MATCH as an expression: the value of the chosen `=>` arm, or MatchError. *out unrooted. */
bool eval_match(Interp *I, Node *n, Value *out);


/* MatchError "No case matched <subject>." at the match expression n; always false. */
bool match_no_case(Interp *I, Node *n, Value subj);

#endif
