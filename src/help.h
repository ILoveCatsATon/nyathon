/* help(): the C help tables, lookup, rendering and the example checker.
 * Content lives in the src/help folder; each content task only adds rows to its table. */
#ifndef NYA_HELP_H
#define NYA_HELP_H

#include <stdbool.h>
#include <stdio.h>

#include "buf.h"
#include "interp.h"
#include "value.h"

typedef struct HelpEntry {
    const char *key;  /* "len", "int", "str.upper", "math", "math.sqrt", "gui.Window",
                         "gui.Window.circle", "ValueError", "topic:for" */
    const char *sig;  /* "len(x)" or NULL for types, modules and topics */
    const char *text; /* plain text, lines <= 72 columns, examples as `nya> ` lines */
} HelpEntry;

/* Each table ends with {NULL, NULL, NULL}. */
extern const HelpEntry help_core[], help_methods[], help_topics[], help_mods1[], help_mods2[];

/* Linear scan over the five tables (no cost on ordinary calls). NULL when there is no entry. */
const HelpEntry *help_find(const char *key);

/* The `help` builtin (without `self`): prints to stdout (or the capture buffer) and returns void. */
bool help_native(Interp *I, int argc, Value *argv, ObjDict *kwargs, Value *out);

/* Dev flag --help-examples: runs every `nya> ` example of every entry, each entry in a fresh
 * Interp, through repl_eval; prints each failure and `N examples, F failed` to `report`.
 * Returns F. Must run on a big C stack (main.c runs it on the interpreter thread). */
int help_run_examples(FILE *report);
int help_run_examples_ex(FILE *report, bool gc_stress, bool use_vm);

/* Runs every `nya> ` example of `text` in ONE fresh Interp (shared state, same parsing and comparison rules as
 * the help examples). Failure lines read `FAIL <name>: nya> <first input line>`; adds the number checked to
 * *total and returns the number failed. Must run on a big C stack. Used by --help-examples and --repl-check. */
int help_check_repl_text(FILE *report, const char *name, const char *text, bool gc_stress, bool use_vm, int *total);

/* --help-json: {"keywords":[..],"modules":[..],"entries":[{"key","sig" or null,"text"},..]} + newline. */
void help_export_json(FILE *out);

/* --help-markdown: writes the library reference (index.md, builtins.md, types.md, errors.md, modules/NAME.md) into the
 * EXISTING folder `dir`; creates `dir/modules`; never deletes anything. 0 = ok, 2 = `dir` is not a folder, 1 = write error. */
int help_write_markdown(const char *dir);

/* One entry as Markdown (heading `level`, signature, prose with `\ * _ < >` and unpaired backticks escaped, then the
 * examples in one nya-repl block). Exposed for the unit test. */
void help_md_entry(Buf *o, const HelpEntry *e, int level);

#endif
