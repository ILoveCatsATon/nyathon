/* Helpers shared by the test runner (runner.c: goldens) and its docs mode (runner_docs.c). */
#ifndef RUNNER_UTIL_H
#define RUNNER_UTIL_H

#include <stddef.h>
#include <stdio.h>
#ifdef _WIN32
#include <wchar.h>
#endif

/* What run_process reports. The three parts are independent, so no child exit code can be taken for a
 * timeout or a failed start. */
typedef struct {
    int started;   /* 0: the child could not be started (exit_code is meaningless) */
    int timed_out; /* 1: still running after the time limit; the whole process tree was killed */
    int exit_code; /* the child's exit code (POSIX: 128 + signal number when a signal ended it) */
} RunResult;

typedef struct {
    char **items;
    int count, cap;
} StrList;

extern int runner_quiet; /* suppress diff_hint output (pending goldens) */

void list_push(StrList *l, const char *s);
void list_free(StrList *l);
/* Lists entry names (not "." / "..") in dir, sorted. Returns 0 on failure. */
int list_dir(const char *dir, StrList *out);
int is_dir(const char *path);
int has_suffix(const char *s, const char *suffix);
/* Reads a whole file; returns malloc'd NUL-terminated text or NULL. */
char *read_file(const char *path);
int file_exists(const char *path);
/* Writes len bytes to path (created or truncated); 1 on success. */
int write_file(const char *path, const char *data, size_t len);
/* CRLF -> LF in place. */
void normalize(char *s);
/* Trims trailing whitespace/newlines in place. */
void rtrim(char *s);
/* 1 if a line of the source starts with "adopt gui" or "from gui adopt". */
int source_adopts_gui(const char *src);
/* Prints the first differing line of expected vs got (unless runner_quiet). */
void diff_hint(const char *what, const char *exp, const char *got);

#ifdef _WIN32
void remove_tree_w(const wchar_t *path);
#else
void remove_tree_p(const char *path);
#endif
/* Deletes the folder (or file) at path and everything in it; links are removed, never followed.
 * Only ever call it on a path this process created. */
void remove_tree(const char *path);

/* Creates a fresh, empty folder under the system temp dir (forward slashes, UTF-8) in out;
 * 1 on success. The caller removes it with remove_tree when done. */
int make_temp_dir(char *out, size_t cap);
/* Makes a path absolute when it names a folder entry (has a separator); a bare command name is kept. */
void abs_path(const char *path, char *out, size_t cap);

/* Runs exe with args (NULL-terminated, after argv[0]) in cwd, stdin/stdout/stderr redirected to the
 * given files, with no console window. The child runs in its own job object (Windows) or process group
 * (POSIX); on a timeout the whole tree is killed. */
RunResult run_process(const char *exe, const char *const *args, const char *cwd, const char *in_path,
                      const char *out_path, const char *err_path, int timeout_sec);

/* Which engines a run covers (--engines): bit 1 the tree-walker, bit 2 the VM (the default engine; the tree-walker runs with --tree). Default both. */
#define ENGINE_TREE 1
#define ENGINE_VM 2
extern int runner_engines;

/* Docs mode: runner EXE --docs DOCS_DIR [REFERENCE_DIR]. Returns the process exit code. */
int docs_main(const char *exe, const char *docs_dir, const char *reference_dir);

#endif
