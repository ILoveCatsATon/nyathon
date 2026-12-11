/* OS abstraction: UTF-8 console/args/paths, big-stack thread, clock. */
#ifndef NYA_PLATFORM_H
#define NYA_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>

/* NYA_ASAN: 1 in an AddressSanitizer build (`make SAN=1`; gcc says __SANITIZE_ADDRESS__, clang
 * __has_feature(address_sanitizer)), else 0. Only the sanitizer build behaves differently. */
#if defined(__SANITIZE_ADDRESS__)
#define NYA_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define NYA_ASAN 1
#endif
#endif
#ifndef NYA_ASAN
#define NYA_ASAN 0
#endif

/* PLAT_STACK_HERE(local): the current C stack position, for the stack guards (Interp.stack_base and
 * stack_low): normally the address of a local of the calling function. Under ASan a local whose address
 * is taken may live on ASan's heap "fake stack" (stack-use-after-return detection, on by default), so the
 * sanitizer build uses the frame address instead. */
#if NYA_ASAN
#define PLAT_STACK_HERE(local) ((void)&(local), (uintptr_t)__builtin_frame_address(0))
#else
#define PLAT_STACK_HERE(local) ((uintptr_t)&(local))
#endif

void plat_init_console(void);
char **plat_utf8_argv(int argc, char **argv, int *out_argc);
/* malloc'd, NUL-terminated; NULL on failure. Caller frees. */
char *plat_read_file(const char *utf8_path, size_t *out_len);
FILE *plat_fopen(const char *utf8_path, const char *mode);
/* Deletes a file by UTF-8 path; 0 on success. */
int plat_remove(const char *utf8_path);
/* Runs fn(arg) on a new thread with the given stack size; returns its result,
 * or PLAT_STACK_FAILED if the thread could not be created (fn was not run). */
#define PLAT_STACK_FAILED (-1000)
int plat_run_big_stack(int (*fn)(void *), void *arg, size_t stack_bytes);
double plat_monotonic(void);
/* Wall clock: seconds since 1970-01-01 UTC (Windows: GetSystemTimePreciseAsFileTime). */
double plat_now(void);
/* Sleeps `seconds` (> 0; others return at once; long sleeps loop in chunks, no cap). Windows: a high-resolution waitable timer when
 * the OS has one, else Sleep; POSIX: nanosleep, resumed after a signal. */
void plat_sleep(double seconds);
/* Local-time broken-down form of unix time t (OS time zone and DST); false outside the OS range
 * (Windows has no negative times). */
bool plat_local_parts(int64_t t, struct tm *out);
/* Unix time of a local-time broken-down value (tm_isdst is ignored: the OS decides); false when
 * the OS cannot represent it. */
bool plat_local_to_utc(const struct tm *tm, int64_t *out);
/* Reads one line from stdin as UTF-8 (a Windows console is read as UTF-16 and
 * converted). Returns a malloc'd NUL-terminated string without its newline
 * (caller frees) and sets *len; NULL with *eof = true at end of input. */
char *plat_read_line(size_t *len, bool *eof);
/* The stdio version of plat_read_line (any length). */
char *plat_read_line_stdio(size_t *len, bool *eof);
/* Like plat_read_line, and also reports a Ctrl+C that ended the read (the REPL's handler is installed):
 * then NULL with *interrupted = true and *eof = false, any half-read line is dropped and
 * g_nya_interrupt is cleared (consumed). *interrupted is always written. */
char *plat_read_line_ex(size_t *len, bool *eof, bool *interrupted);
/* The stdio version of plat_read_line_ex (a POSIX read cut short by SIGINT, EINTR, is an interrupt). */
char *plat_read_line_stdio_ex(size_t *len, bool *eof, bool *interrupted);
#if !defined(_WIN32)
/* POSIX only: reads one line with a small line editor (raw-mode termios, arrows,
 * history in ~/.nyathon_history). The editor prints `prompt` itself. Same results as
 * plat_read_line_ex; when stdin/stdout is not a terminal it prints the prompt and falls back to it. */
char *plat_edit_line(const char *prompt, size_t *len, bool *eof, bool *interrupted);
/* Records one finished input (a whole multi-line block is one entry) in the editor's history and file;
 * blank and repeated-last entries are skipped. Failures are silent. */
void plat_history_add(const char *text, size_t n);
#endif
/* Classifies one Windows ReadConsoleW result (pure, so it is unit-tested everywhere). Ctrl+C usually
 * comes back as SUCCESS with 0 chars and last_error 995 (ERROR_OPERATION_ABORTED; the caller does
 * SetLastError(0) first), so that code means interrupted whether ok or not. Otherwise a failed or
 * empty read is an interrupt only if the flag is already set, else end of input. */
typedef enum { PLAT_READ_DATA, PLAT_READ_EOF, PLAT_READ_INTERRUPTED } PlatReadClass;
PlatReadClass plat_console_read_class(bool ok, unsigned long nread, unsigned long last_error, bool flag);

/* Ctrl+C. The handler only sets this flag; the interpreter polls it at its safe points
 * (NYA_POLL_INTERRUPT in interp.h). Defined in platform_common.c. */
extern volatile sig_atomic_t g_nya_interrupt;
/* Installs the Ctrl+C handler (repl_main only; file runs keep the default). Windows:
 * SetConsoleCtrlHandler for CTRL_C_EVENT only (returns TRUE = handled); POSIX: sigaction(SIGINT)
 * without SA_RESTART so a blocked read/sleep returns early. Remove puts the old behaviour back. */
void plat_interrupt_install(void);
void plat_interrupt_remove(void);
/* plat_sleep in slices of 50 ms or less; returns early (without clearing it) once g_nya_interrupt is set. */
void plat_sleep_interruptible(double seconds);
/* True when stdin is an interactive terminal (Windows: GetConsoleMode succeeds on the stdin
 * handle; POSIX: isatty(0)). False for pipes and redirected files. */
bool plat_stdin_interactive(void);

/* True when this process is the only one attached to its console (launched by
 * double-click, so the window closes when it exits). POSIX: always false. */
bool plat_owns_console(void);
/* Directory holding the running executable, malloc'd UTF-8 without a trailing
 * separator; NULL on failure. Caller frees. */
char *plat_exe_dir(void);
/* Absolute form of a UTF-8 path (the file need not exist), malloc'd; NULL on failure. Text only on
 * every platform, never following links: Windows GetFullPathNameW, POSIX plat_lexical_abs against
 * the cwd (so a symlink argument stays the link, as on Windows; `..` folds by text). */
char *plat_abs_path(const char *utf8_path);
/* Absolute form with the PARENT resolved through links, the last component left alone (a symlink
 * argument stays the link). POSIX: realpath(parent) + "/" + last, from the raw text so
 * `dirlink/../x` is the x beside dirlink's real parent (what the kernel opens); NULL when the
 * parent does not exist (callers fall back to plat_abs_path). Windows: plat_abs_path, unchanged.
 * malloc'd. */
char *plat_real_parent_path(const char *utf8_path);
/* The fully resolved path of an existing file (POSIX realpath, so a script run through a symlink
 * searches its target's folder); NULL on failure and always NULL on Windows. malloc'd. */
char *plat_real_file_path(const char *utf8_path);
/* The POSIX rule of plat_abs_path as pure text (platform_common.c; unit-tested everywhere). */
char *plat_lexical_abs(const char *cwd, const char *p);
/* 0 = missing, 1 = file (or anything not a folder), 2 = folder. Wide APIs on Windows. */
int plat_path_kind(const char *utf8_path);
/* Value of an environment variable as malloc'd UTF-8, or NULL when unset. */
char *plat_getenv(const char *name);
/* Sets (value NULL: removes) an environment variable in this process only; plat_getenv sees it at
 * once. Windows: _wputenv_s (the CRT copy; an empty value also removes the variable). */
bool plat_setenv(const char *name, const char *value);
/* The environment as malloc'd `NAME=value` UTF-8 strings in the OS's order (*count entries); the
 * caller frees each and the array. NULL on failure. */
char **plat_environ(int *count);
int plat_pid(void);
int plat_cpu_count(void); /* at least 1 */
/* malloc'd UTF-8, NULL on failure; the caller frees. */
char *plat_hostname(void);
char *plat_username(void);
char *plat_home(void);     /* USERPROFILE / HOME, then the password database */
char *plat_temp_dir(void); /* no trailing separator (unless it is a root) */
char *plat_cwd(void);
/* Fills buf with n bytes from the OS entropy source; false on failure. */
bool plat_entropy(void *buf, size_t n);
/* Names (UTF-8, no "." or "..", unsorted) of a folder's entries: *names is a malloc'd array of
 * malloc'd strings; the caller frees each and the array. false = cannot read the folder. */
bool plat_list_dir(const char *utf8_path, char ***names, int *count);
/* Identity key of an absolute path for the module cache: on Windows the long (not 8.3) form
 * with its case folded, elsewhere the path itself. malloc'd; NULL on failure. */
char *plat_path_key(const char *abs_path);

/* ---- Filesystem. Paths are UTF-8; wide APIs on Windows. ---- */
/* Error codes: a PLAT_E* value, or a positive OS code (GetLastError / errno). 0 = ok. */
#define PLAT_ENOENT (-1)
#define PLAT_EEXIST (-2)
#define PLAT_EACCES (-3)
#define PLAT_ENOTDIR (-4)
#define PLAT_EISDIR (-5)
#define PLAT_ENOTEMPTY (-6)
#define PLAT_EBUSY (-7)
#define PLAT_EXDEV (-8) /* a folder move across drives */
typedef struct PlatStat {
    int kind; /* 0 = missing, 1 = file (or anything not a folder), 2 = folder */
    int64_t size;
    double modified, created; /* unix seconds (POSIX: created = status change time) */
} PlatStat;
int plat_stat(const char *p, PlatStat *out);
int plat_mkdir(const char *p);
int plat_rmdir(const char *p);
int plat_rename(const char *a, const char *b);    /* replaces an existing file */
int plat_copy_file(const char *a, const char *b); /* replaces an existing file */
int plat_chdir(const char *p);
int plat_remove_file(const char *p);
/* True for a symbolic link or junction (never followed by a recursive delete). */
bool plat_is_link(const char *p);
/* The canonical absolute form of an EXISTING path: symbolic links, junctions and 8.3 names
 * resolved (Windows: GetFinalPathNameByHandleW without the \?\ prefix, `\?\UNC\s\x` as `\s\x`;
 * POSIX: realpath). malloc'd; NULL when the path does not exist or cannot be opened. */
char *plat_final_path(const char *p);
/* Like plat_final_path but keeps the `\?\` prefix (`\?\UNC\s\x` for shares): the form that
 * Win32 does NOT normalise (trailing dots/spaces, MAX_PATH survive). Walk with this one. POSIX:
 * same as plat_final_path. */
char *plat_final_path_raw(const char *p);
/* 0 when p can be opened for inspection, else the PLAT_E* / OS code of the failure. */
int plat_open_error(const char *p);
/* True when a and b are the same existing file (same volume and file index / st_dev + st_ino). */
bool plat_same_file(const char *a, const char *b);
/* The identity of an existing entry: volume serial + 128-bit file id (Windows: dwVolumeSerialNumber
 * from GetFileInformationByHandle, id from FileIdInfo or else the 64-bit file index; POSIX: st_dev +
 * st_ino). Any spelling of the same entry (8.3 name, `\?\`, a junction, a loopback share such as
 * `\localhost\C$\...`) gives the same identity. follow = false: the entry itself (a link's own
 * identity, FILE_FLAG_OPEN_REPARSE_POINT / lstat). Trailing separators are ignored. Returns 0, or
 * the PLAT_E* / OS code of the failure (PLAT_ENOENT when missing). */
typedef struct PlatFileId {
    uint64_t vol, hi, lo; /* volume serial; the 128-bit id (Windows FileIdInfo, else the file index) */
    uint64_t idx;         /* the 64-bit file index (nFileIndex; POSIX st_ino too), compared as well */
} PlatFileId;
int plat_file_id(const char *p, bool follow, PlatFileId *out);
/* The root of the volume (mount) that holds the existing path p (GetVolumePathNameW; POSIX: the
 * topmost ancestor on the same st_dev). malloc'd; NULL on failure. */
char *plat_volume_root(const char *p);
/* The account's profile folder as the OS knows it (not the environment): GetUserProfileDirectoryW /
 * getpwuid. malloc'd; NULL on failure. plat_home falls back to it. */
char *plat_profile_dir(void);
/* Nyathon's words for a code: "not found", "already exists", "permission denied", "not a folder",
 * "is a folder", "not empty", "in use", or "OS error N". Returns buf. */
const char *plat_err_text(int code, char buf[32]);

/* ---- Coroutine stacks (generators). Single interpreter thread. ----
 * Each coroutine owns a C stack: PLAT_CORO_RESERVE bytes of address space,
 * committed on demand (Windows fiber / POSIX mmap + ucontext). */
typedef struct PlatCoro PlatCoro;
#define PLAT_CORO_RESERVE ((size_t)1024 * 1024) /* reserved, committed on demand */
/* NULL: no memory/address space, or no coroutine support. */
PlatCoro *plat_coro_new(void (*entry)(void *arg), void *arg, size_t reserve_bytes);
/* Runs c until it yields or entry returns; c must not be running. Records the
 * caller as c's resumer, so coroutines may resume other coroutines. */
void plat_coro_resume(PlatCoro *c);
/* Only on c's own stack: switches back to whoever resumed c. */
void plat_coro_yield(PlatCoro *c);
bool plat_coro_finished(const PlatCoro *c);
/* c not started, suspended or finished; never the running one; NULL ok. */
void plat_coro_free(PlatCoro *c);
/* Stacks currently allocated (leak checks). */
int plat_coro_live(void);
/* C-stack guard values for c, in the form Interp.stack_base/stack_limit expect:
 * *base = an address near the top of c's stack, *limit = bytes the interpreter
 * may use (stack size minus a margin of max(size/8, 32 KB)). Returns false
 * until c has started (first resume); the bounds are fixed from the moment
 * `entry` is called, so `entry` may call this first thing. Swapping the guard
 * on every resume/yield is the caller's job. */
bool plat_coro_stack_guard(const PlatCoro *c, uintptr_t *base, size_t *limit);

#endif
