#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE /* MAP_ANONYMOUS, ucontext */
#include "platform.h"
#include "line_edit.h"

#include <dirent.h>
#include <limits.h>
#include <pwd.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <termios.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#if defined(__linux__)
#include <sys/random.h>
#endif

void plat_init_console(void) {}

char **plat_utf8_argv(int argc, char **argv, int *out_argc) {
    *out_argc = argc;
    return argv;
}

FILE *plat_fopen(const char *utf8_path, const char *mode) {
    return fopen(utf8_path, mode);
}

typedef struct {
    int (*fn)(void *);
    void *arg;
    int result;
} BigStackCall;

static void *big_stack_entry(void *p) {
    BigStackCall *c = p;
    c->result = c->fn(c->arg);
    return NULL;
}

int plat_run_big_stack(int (*fn)(void *), void *arg, size_t stack_bytes) {
    BigStackCall c = {fn, arg, 1};
    pthread_attr_t attr;
    pthread_t th;
    if (pthread_attr_init(&attr) != 0) return PLAT_STACK_FAILED;
    if (pthread_attr_setstacksize(&attr, stack_bytes) != 0 ||
        pthread_create(&th, &attr, big_stack_entry, &c) != 0) {
        pthread_attr_destroy(&attr);
        return PLAT_STACK_FAILED;
    }
    pthread_attr_destroy(&attr);
    pthread_join(th, NULL);
    return c.result;
}

double plat_monotonic(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}


int plat_remove(const char *utf8_path) {
    return remove(utf8_path);
}

static void on_sigint(int sig) {
    (void)sig;
    g_nya_interrupt = 1;
}

static struct sigaction g_old_sigint;
static bool g_sigint_installed = false;

void plat_interrupt_install(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sigint;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; /* no SA_RESTART: a blocked read or sleep returns early with EINTR */
    if (sigaction(SIGINT, &sa, &g_old_sigint) == 0) g_sigint_installed = true;
}

void plat_interrupt_remove(void) {
    if (!g_sigint_installed) return;
    sigaction(SIGINT, &g_old_sigint, NULL);
    g_sigint_installed = false;
}

char *plat_read_line_ex(size_t *len, bool *eof, bool *interrupted) {
    return plat_read_line_stdio_ex(len, eof, interrupted);
}

/* ---- Interactive line editor. The editing logic is line_edit.c; this is
 * the raw-mode terminal glue and the history file. Never compiled against real termios here. ---- */

#define HIST_MAX 1000

static char **g_hist = NULL;
static int g_hist_count = 0;
static bool g_hist_loaded = false;
static unsigned char g_in[4096]; /* typed-ahead bytes kept between calls */
static size_t g_in_have = 0;

/* "~/.nyathon_history" from $HOME; NULL when HOME is unset or empty. */
static char *history_path(void) {
    const char *home = getenv("HOME");
    if (!home || !home[0]) return NULL;
    size_t n = strlen(home) + 20;
    char *p = malloc(n);
    if (!p) return NULL;
    snprintf(p, n, "%s/.nyathon_history", home);
    return p;
}

/* The history file is never a symbolic link we follow (it could be pointed at another of the
 * user's files and overwritten): open() with O_NOFOLLOW fails with ELOOP, and we say so once per
 * file on stderr and go on without history. O_CLOEXEC keeps the descriptor out of child processes. */
static char *g_hist_warned = NULL;

static void hist_refused(const char *path) {
    if (g_hist_warned && strcmp(g_hist_warned, path) == 0) return;
    free(g_hist_warned);
    g_hist_warned = strdup(path);
    fprintf(stderr,
            "nyathon: not using the history file %s: it is a symbolic link. Remove the link "
            "to get history back.\n",
            path);
}

static void hist_drop_oldest(void) {
    free(g_hist[0]);
    memmove(g_hist, g_hist + 1, (size_t)(g_hist_count - 1) * sizeof(char *));
    g_hist_count--;
}

/* Appends a copy of s (nothing on allocation failure). */
static void hist_push(const char *s, size_t n) {
    if (g_hist_count >= HIST_MAX) hist_drop_oldest();
    char **grown = realloc(g_hist, (size_t)(g_hist_count + 1) * sizeof(char *));
    if (!grown) return;
    g_hist = grown;
    char *copy = malloc(n + 1);
    if (!copy) return;
    memcpy(copy, s, n);
    copy[n] = 0;
    g_hist[g_hist_count++] = copy;
}

/* One file line to one entry (backslash-n becomes a newline again). */
static void hist_load_line(const char *s, size_t n) {
    size_t m;
    char *tmp = le_hist_unescape(s, n, &m);
    hist_push(tmp, m);
    free(tmp);
}

static void hist_load(void) {
    g_hist_loaded = true;
    char *path = history_path();
    if (!path) return;
    int rfd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (rfd < 0) {
        if (errno == ELOOP) hist_refused(path);
        free(path);
        return;
    }
    free(path);
    FILE *f = fdopen(rfd, "rb");
    if (!f) {
        close(rfd);
        return;
    }
    char *line = NULL;
    size_t cap = 0, n = 0;
    int c;
    while ((c = fgetc(f)) != EOF) {
        if (c == '\n') {
            if (n > 0) hist_load_line(line, n);
            n = 0;
            continue;
        }
        if (n + 1 >= cap) {
            size_t ncap = cap ? cap * 2 : 128;
            char *p = realloc(line, ncap);
            if (!p) break;
            line = p;
            cap = ncap;
        }
        line[n++] = (char)c;
    }
    if (n > 0 && line) hist_load_line(line, n);
    free(line);
    fclose(f);
}

/* Rewrites the whole file (at most HIST_MAX entries). Every failure is silent. */
static void hist_save(void) {
    char *path = history_path();
    if (!path) return;
    /* Private file: created 0600, and an older looser file is tightened (history can hold secrets). */
    int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        if (errno == ELOOP) hist_refused(path);
        free(path);
        return;
    }
    free(path);
    (void)fchmod(fd, 0600);
    FILE *f = fdopen(fd, "wb");
    if (!f) {
        close(fd);
        return;
    }
    for (int i = 0; i < g_hist_count; i++) {
        size_t en;
        char *esc = le_hist_escape(g_hist[i], strlen(g_hist[i]), &en);
        fwrite(esc, 1, en, f);
        free(esc);
        fputc('\n', f);
    }
    fclose(f);
}

/* Prompt width in code points (the prompt is plain ASCII). */
static size_t cp_count(const char *s, size_t n) {
    size_t c = 0;
    for (size_t i = 0; i < n; i++)
        if (((unsigned char)s[i] & 0xC0) != 0x80) c++;
    return c;
}

/* Repaints the prompt and the line on one terminal row and puts the cursor back. A newline inside an
 * entry (loaded from the file) shows as a space. Lines longer than the terminal width are not
 * re-wrapped (the row scrolls in the terminal's own way). */
static void edit_redraw(const char *prompt, const LineEdit *e) {
    fputs("\r", stdout);
    fputs(prompt, stdout);
    size_t tabs = 0; /* a Tab is drawn as 4 spaces so the cursor column stays right */
    for (size_t i = 0; i < e->len; i++) {
        if (e->buf[i] == '\t') {
            fputs("    ", stdout);
            if (i < e->cursor) tabs++;
        } else {
            fputc(e->buf[i] == '\n' ? ' ' : e->buf[i], stdout);
        }
    }
    fputs("\x1b[K", stdout);
    size_t col = strlen(prompt) + cp_count(e->buf, e->cursor) + 3 * tabs;
    fputs("\r", stdout);
    if (col > 0) fprintf(stdout, "\x1b[%zuC", col);
    fflush(stdout);
}

char *plat_edit_line(const char *prompt, size_t *len, bool *eof, bool *interrupted) {
    struct termios orig, raw;
    if (!isatty(0) || !isatty(1) || tcgetattr(0, &orig) != 0) {
        fputs(prompt, stdout);
        fflush(stdout);
        return plat_read_line_ex(len, eof, interrupted);
    }
    *interrupted = false;
    *eof = false;
    if (!g_hist_loaded) hist_load();
    raw = orig;
    raw.c_iflag &= (tcflag_t) ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    raw.c_cflag |= CS8;
    raw.c_lflag &= (tcflag_t) ~(ECHO | ICANON | IEXTEN | ISIG); /* ^C arrives as a key, not a signal */
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(0, TCSADRAIN, &raw) != 0) {
        fputs(prompt, stdout);
        fflush(stdout);
        return plat_read_line_ex(len, eof, interrupted);
    }

    LineEdit e;
    le_init(&e, g_hist, g_hist_count);
    LeResult res = LE_CONTINUE;
    char *out = NULL;
    edit_redraw(prompt, &e);
    for (;;) {
        /* bytes left over from the last call (a pasted block) are used first */
        size_t used = le_feed_bytes(&e, g_in, g_in_have, &res);
        memmove(g_in, g_in + used, g_in_have - used);
        g_in_have -= used;
        if (res != LE_CONTINUE) {
            if (res == LE_DONE) edit_redraw(prompt, &e); /* a line finished from typeahead is echoed too */
            break;
        }
        edit_redraw(prompt, &e);
        if (g_in_have == sizeof g_in) g_in_have = 0; /* garbage that never forms a key */
        ssize_t r = read(0, g_in + g_in_have, sizeof g_in - g_in_have);
        if (r < 0) {
            if (errno == EINTR) {
                if (!g_nya_interrupt) continue;
                res = LE_CANCELLED; /* SIGINT reached us (ISIG is off, so this is an outside signal) */
            } else {
                res = LE_END_OF_INPUT; /* EIO and friends: the terminal is gone, end the session */
            }
            break;
        }
        if (r == 0) { /* end of the terminal's input */
            res = LE_END_OF_INPUT;
            break;
        }
        g_in_have += (size_t)r;
    }
    tcsetattr(0, TCSADRAIN, &orig); /* the one exit: raw mode is always restored */

    if (res == LE_DONE) {
        fputs("\n", stdout);
        fflush(stdout);
        out = malloc(e.len + 1);
        if (!out) abort();
        memcpy(out, e.buf, e.len + 1);
        *len = e.len;
    } else if (res == LE_CANCELLED) {
        g_nya_interrupt = 0;
        g_in_have = 0; /* the rest of a cancelled paste must not run */
        *interrupted = true;
    } else {
        *eof = true;
    }
    le_free(&e);
    return out;
}

/* One finished REPL input (a whole block counts as one entry; it comes back with its newlines). */
void plat_history_add(const char *text, size_t n) {
    while (n > 0 && (text[n - 1] == '\n' || text[n - 1] == '\r')) n--;
    size_t i = 0;
    while (i < n && (text[i] == ' ' || text[i] == '\t')) i++;
    if (i == n) return; /* blank */
    if (!g_hist_loaded) hist_load();
    if (g_hist_count > 0 && strlen(g_hist[g_hist_count - 1]) == n && memcmp(g_hist[g_hist_count - 1], text, n) == 0)
        return;
    hist_push(text, n);
    hist_save();
}

bool plat_stdin_interactive(void) { return isatty(0) != 0; }

bool plat_owns_console(void) { return false; }

char *plat_exe_dir(void) {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return NULL;
    buf[n] = 0;
    char *slash = strrchr(buf, '/');
    if (!slash) return NULL;
    if (slash == buf) slash++; /* executable directly under / */
    *slash = 0;
    return strdup(buf);
}

/* Lexical, like GetFullPathNameW: never realpath, so a symlink argument stays the link itself
 * (filesystem's judgment and remove_dir/move act on the link, not its target) and `..` folds for
 * missing paths too. plat_final_path is the resolving form; plat_real_parent_path resolves all but
 * the last component (remove_dir/move targets), plat_real_file_path the whole path (module folders). */
char *plat_abs_path(const char *utf8_path) {
    if (utf8_path[0] == '/') return plat_lexical_abs("/", utf8_path);
    char cwd[4096];
    if (!getcwd(cwd, sizeof cwd)) return NULL;
    return plat_lexical_abs(cwd, utf8_path);
}

/* realpath of the parent + "/" + the last component (itself never resolved), so `dirlink/../x` is
 * the x next to dirlink's REAL parent, as the kernel reads it (a lexical fold would be wrong). The
 * raw text is split, not plat_abs_path's folded form. A last component of `.` or `..` is resolved
 * whole. NULL when the parent does not exist. */
char *plat_real_parent_path(const char *utf8_path) {
    size_t n = strlen(utf8_path);
    while (n > 1 && utf8_path[n - 1] == '/') n--;
    if (n == 0) return NULL;
    size_t cut = n;
    while (cut > 0 && utf8_path[cut - 1] != '/') cut--;
    const char *base = utf8_path + cut;
    size_t bl = n - cut;
    if (bl == 0) return strdup("/"); /* the root itself */
    char resolved[PATH_MAX];
    if ((bl == 1 && base[0] == '.') || (bl == 2 && base[0] == '.' && base[1] == '.')) {
        char *whole = malloc(n + 1);
        if (!whole) return NULL;
        memcpy(whole, utf8_path, n);
        whole[n] = 0;
        char *r = realpath(whole, resolved) ? strdup(resolved) : NULL;
        free(whole);
        return r;
    }
    char *parent;
    if (cut == 0) {
        parent = strdup(".");
    } else {
        size_t pl = cut;
        while (pl > 1 && utf8_path[pl - 1] == '/') pl--;
        parent = malloc(pl + 1);
        if (parent) {
            memcpy(parent, utf8_path, pl);
            parent[pl] = 0;
        }
    }
    if (!parent) return NULL;
    char *ok = realpath(parent, resolved);
    free(parent);
    if (!ok) return NULL;
    size_t rl = strlen(resolved);
    char *out = malloc(rl + bl + 2);
    if (!out) return NULL;
    memcpy(out, resolved, rl);
    size_t k = rl;
    if (!(rl == 1 && resolved[0] == '/')) out[k++] = '/';
    memcpy(out + k, base, bl);
    out[k + bl] = 0;
    return out;
}

char *plat_real_file_path(const char *utf8_path) {
    char resolved[PATH_MAX];
    return realpath(utf8_path, resolved) ? strdup(resolved) : NULL;
}

int plat_path_kind(const char *utf8_path) {
    struct stat st;
    if (stat(utf8_path, &st) != 0) return 0;
    return S_ISDIR(st.st_mode) ? 2 : 1;
}

char *plat_getenv(const char *name) {
    const char *v = getenv(name);
    return v ? strdup(v) : NULL;
}

bool plat_list_dir(const char *utf8_path, char ***names, int *count) {
    *names = NULL;
    *count = 0;
    DIR *d = opendir(utf8_path);
    if (!d) return false;
    char **list = NULL;
    int cnt = 0, cap = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        if (cnt == cap) {
            int ncap = cap ? cap * 2 : 16;
            char **nl = realloc(list, (size_t)ncap * sizeof(char *));
            if (!nl) {
                for (int i = 0; i < cnt; i++) free(list[i]);
                free(list);
                closedir(d);
                return false;
            }
            list = nl;
            cap = ncap;
        }
        list[cnt] = strdup(e->d_name);
        if (!list[cnt]) {
            for (int i = 0; i < cnt; i++) free(list[i]);
            free(list);
            closedir(d);
            return false;
        }
        cnt++;
    }
    closedir(d);
    *names = list;
    *count = cnt;
    return true;
}

char *plat_path_key(const char *abs_path) {
    char *r = realpath(abs_path, NULL); /* resolves symlinks and .. */
    return r ? r : strdup(abs_path);
}

/* ---- Coroutine stacks: ucontext (UNTESTED on this machine) ---- */
#ifdef __GLIBC__
#include <sys/mman.h>
#include <ucontext.h>

struct PlatCoro {
    void (*entry)(void *);
    void *arg;
    ucontext_t ctx, resumer;
    void *mem;
    size_t map_len, page, size;
    bool started, finished, running;
    const void *rs_bottom; /* ASan build: the resumer's stack (learned on every entry into c) */
    size_t rs_size;
};

static int g_coro_live = 0;

/* AddressSanitizer fiber annotations (make SAN=1 only; empty otherwise). Every swapcontext is
 * bracketed: fiber_start(&save, bottom, size) names the stack being entered, fiber_finish(save, ...)
 * runs first thing on the stack that was entered and reports the stack that was left. Without them
 * ASan mixes up the stacks (false stack-buffer reports, wrong fake stacks). fiber_start(NULL, ...)
 * = the stack being left is never entered again (its fake stack is freed). */
#if NYA_ASAN
#include <sanitizer/asan_interface.h>
#include <sanitizer/common_interface_defs.h>
#endif
static inline void fiber_start(void **save, const void *bottom, size_t size) {
#if NYA_ASAN
    __sanitizer_start_switch_fiber(save, bottom, size);
#else
    (void)save; (void)bottom; (void)size;
#endif
}
static inline void fiber_finish(void *save, const void **bottom_old, size_t *size_old) {
#if NYA_ASAN
    __sanitizer_finish_switch_fiber(save, bottom_old, size_old);
#else
    (void)save; (void)bottom_old; (void)size_old;
#endif
}
/* A freed coroutine stack may still carry ASan poison (the redzones of the frames that were on it
 * when it paused or finished); a later mmap at the same address must not inherit it. */
static inline void fiber_forget(PlatCoro *c) {
#if NYA_ASAN
    __asan_unpoison_memory_region((char *)c->mem + c->page, c->size);
#else
    (void)c;
#endif
}

static void coro_tramp(unsigned hi, unsigned lo) {
    PlatCoro *c = (PlatCoro *)(uintptr_t)(((uint64_t)hi << 32) | (uint64_t)lo);
    fiber_finish(NULL, &c->rs_bottom, &c->rs_size);
    c->started = true;
    c->entry(c->arg);
    c->finished = true;
    c->running = false;
    fiber_start(NULL, c->rs_bottom, c->rs_size); /* this stack is never entered again */
    swapcontext(&c->ctx, &c->resumer);
}

PlatCoro *plat_coro_new(void (*entry)(void *arg), void *arg, size_t reserve_bytes) {
    /* volatile: getcontext() "returns twice" as far as gcc knows, and -Wclobbered (an error under
     * -Werror) fires for a plain local. The context is only a template for makecontext. */
    PlatCoro *volatile c = calloc(1, sizeof *c);
    if (!c) return NULL;
    long pg = sysconf(_SC_PAGESIZE);
    c->page = pg > 0 ? (size_t)pg : 4096;
    c->size = (reserve_bytes + c->page - 1) / c->page * c->page;
    c->map_len = c->size + c->page;
    c->mem = mmap(NULL, c->map_len, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (c->mem == MAP_FAILED) {
        free(c);
        return NULL;
    }
    if (mprotect(c->mem, c->page, PROT_NONE) != 0) { /* guard page at the low end */
        munmap(c->mem, c->map_len);
        free(c);
        return NULL;
    }
    c->entry = entry;
    c->arg = arg;
    if (getcontext(&c->ctx) != 0) {
        munmap(c->mem, c->map_len);
        free(c);
        return NULL;
    }
    c->ctx.uc_stack.ss_sp = (char *)c->mem + c->page;
    c->ctx.uc_stack.ss_size = c->size;
    c->ctx.uc_link = NULL;
    uint64_t p = (uint64_t)(uintptr_t)c;
    makecontext(&c->ctx, (void (*)(void))coro_tramp, 2,
                (unsigned)(p >> 32), (unsigned)(p & 0xffffffffu));
    g_coro_live++;
    return c;
}

void plat_coro_resume(PlatCoro *c) {
    if (c->finished) return;
    c->running = true;
    void *save = NULL;
    fiber_start(&save, (char *)c->mem + c->page, c->size);
    swapcontext(&c->resumer, &c->ctx);
    fiber_finish(save, NULL, NULL);
}

void plat_coro_yield(PlatCoro *c) {
    c->running = false;
    void *save = NULL;
    fiber_start(&save, c->rs_bottom, c->rs_size);
    swapcontext(&c->ctx, &c->resumer);
    fiber_finish(save, &c->rs_bottom, &c->rs_size); /* the next resumer may be another stack */
    c->running = true;
}

bool plat_coro_finished(const PlatCoro *c) { return c->finished; }

void plat_coro_free(PlatCoro *c) {
    if (!c) return;
    if (c->running) {
        fprintf(stderr, "Internal error: freeing the running coroutine.\n");
        abort();
    }
    fiber_forget(c);
    munmap(c->mem, c->map_len);
    free(c);
    g_coro_live--;
}

int plat_coro_live(void) { return g_coro_live; }

bool plat_coro_stack_guard(const PlatCoro *c, uintptr_t *base, size_t *limit) {
    uintptr_t top = (uintptr_t)c->mem + c->map_len;
    size_t margin = c->size / 8 > 32768 ? c->size / 8 : 32768;
    *base = top - 256;
    *limit = c->size > margin + 4096 ? c->size - margin : c->size / 2;
    return c->started;
}
#else
PlatCoro *plat_coro_new(void (*entry)(void *arg), void *arg, size_t reserve_bytes) {
    (void)entry; (void)arg; (void)reserve_bytes;
    return NULL;
}
void plat_coro_resume(PlatCoro *c) { (void)c; }
void plat_coro_yield(PlatCoro *c) { (void)c; }
bool plat_coro_finished(const PlatCoro *c) { (void)c; return true; }
void plat_coro_free(PlatCoro *c) { (void)c; }
int plat_coro_live(void) { return 0; }
bool plat_coro_stack_guard(const PlatCoro *c, uintptr_t *base, size_t *limit) {
    (void)c; (void)base; (void)limit;
    return false;
}
#endif

bool plat_entropy(void *buf, size_t n) {
    unsigned char *p = buf;
    size_t got = 0;
#if defined(__linux__)
    while (got < n) {
        ssize_t k = getrandom(p + got, n - got, 0);
        if (k <= 0) break;
        got += (size_t)k;
    }
    if (got == n) return true;
#endif
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return false;
    got = fread(p, 1, n, f);
    fclose(f);
    return got == n;
}

/* ---- time ---- */

double plat_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void sleep_once(double seconds) {
    if (!(seconds > 0)) return;
    struct timespec req, rem;
    req.tv_sec = (time_t)seconds;
    req.tv_nsec = (long)((seconds - (double)req.tv_sec) * 1e9);
    while (nanosleep(&req, &rem) != 0) {
        if (errno != EINTR) return; /* only a signal is retried */
        req = rem;
    }
}

bool plat_local_parts(int64_t t, struct tm *out) {
    time_t tt = (time_t)t;
    return localtime_r(&tt, out) != NULL;
}

bool plat_local_to_utc(const struct tm *tm, int64_t *out) {
    struct tm c = *tm;
    c.tm_isdst = -1;
    time_t r = mktime(&c);
    if (r == (time_t)-1) return false;
    *out = (int64_t)r;
    return true;
}

void plat_sleep(double seconds) { /* long sleeps in chunks of 1e6 s: no cap */
    while (seconds > 0) {
        double chunk = seconds > 1e6 ? 1e6 : seconds;
        sleep_once(chunk);
        seconds -= chunk;
    }
}

extern char **environ;

bool plat_setenv(const char *name, const char *value) {
    return value ? setenv(name, value, 1) == 0 : unsetenv(name) == 0;
}

char **plat_environ(int *count) {
    *count = 0;
    int n = 0;
    if (environ)
        for (char **e = environ; *e; e++) n++;
    char **out = malloc((size_t)(n + 1) * sizeof(char *));
    if (!out) return NULL;
    int k = 0;
    for (int i = 0; i < n; i++) {
        char *d = strdup(environ[i]);
        if (d) out[k++] = d;
    }
    *count = k;
    return out;
}

int plat_pid(void) {
    return (int)getpid();
}

int plat_cpu_count(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 1;
}

char *plat_hostname(void) {
    char buf[256];
    if (gethostname(buf, sizeof buf) != 0) return NULL;
    buf[sizeof buf - 1] = 0;
    return strdup(buf);
}

char *plat_username(void) {
    struct passwd *pw = getpwuid(getuid());
    if (pw && pw->pw_name) return strdup(pw->pw_name);
    return plat_getenv("USER");
}

char *plat_home(void) {
    char *h = plat_getenv("HOME");
    if (h && h[0]) return h;
    free(h);
    struct passwd *pw = getpwuid(getuid());
    return pw && pw->pw_dir ? strdup(pw->pw_dir) : NULL;
}

char *plat_temp_dir(void) {
    char *t = plat_getenv("TMPDIR");
    if (!t || !t[0]) {
        free(t);
        return strdup("/tmp");
    }
    size_t n = strlen(t);
    while (n > 1 && t[n - 1] == '/') t[--n] = 0;
    return t;
}

char *plat_cwd(void) {
    char buf[4096];
    return getcwd(buf, sizeof buf) ? strdup(buf) : NULL;
}

/* ---- Filesystem (written, not compiled on the Windows dev machine) ---- */

static int posix_err(int e) {
    switch (e) {
    case ENOENT: return PLAT_ENOENT;
    case EEXIST: return PLAT_EEXIST;
    case EACCES:
    case EPERM:
    case EROFS: return PLAT_EACCES;
    case ENOTDIR: return PLAT_ENOTDIR;
    case EISDIR: return PLAT_EISDIR;
    case ENOTEMPTY: return PLAT_ENOTEMPTY;
    case EBUSY: return PLAT_EBUSY;
    default: return e ? e : PLAT_EACCES;
    }
}

int plat_stat(const char *p, PlatStat *out) {
    struct stat st;
    if (stat(p, &st) != 0) return posix_err(errno);
    out->kind = S_ISDIR(st.st_mode) ? 2 : 1;
    out->size = out->kind == 2 ? 0 : (int64_t)st.st_size;
    out->modified = (double)st.st_mtime;
    out->created = (double)st.st_ctime;
    return 0;
}

int plat_mkdir(const char *p) { return mkdir(p, 0777) == 0 ? 0 : posix_err(errno); }
int plat_rmdir(const char *p) { return rmdir(p) == 0 ? 0 : posix_err(errno); }
int plat_rename(const char *a, const char *b) {
    if (rename(a, b) == 0) return 0;
    if (errno != EXDEV) return posix_err(errno);
    struct stat st;
    if (stat(a, &st) != 0 || S_ISDIR(st.st_mode)) return PLAT_EXDEV;
    int r = plat_copy_file(a, b);
    if (r == 0 && unlink(a) != 0) r = posix_err(errno);
    return r;
}
int plat_copy_file(const char *a, const char *b) {
    FILE *in = fopen(a, "rb");
    if (!in) return posix_err(errno);
    if (plat_same_file(a, b)) { /* never truncate the source by copying it onto itself */
        fclose(in);
        return PLAT_EBUSY;
    }
    FILE *o = fopen(b, "wb");
    if (!o) {
        int e = posix_err(errno);
        fclose(in);
        return e;
    }
    char buf[65536];
    size_t n;
    int r = 0;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, n, o) != n) {
            r = posix_err(errno);
            break;
        }
    if (ferror(in) && r == 0) r = posix_err(errno);
    fclose(in);
    if (fclose(o) != 0 && r == 0) r = posix_err(errno);
    return r;
}
int plat_chdir(const char *p) { return chdir(p) == 0 ? 0 : posix_err(errno); }
int plat_remove_file(const char *p) { return unlink(p) == 0 ? 0 : posix_err(errno); }
bool plat_is_link(const char *p) {
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') n--; /* `lnk/` names the link, not its target */
    char *q = malloc(n + 1);
    if (!q) return false;
    memcpy(q, p, n);
    q[n] = 0;
    struct stat st;
    bool link = lstat(q, &st) == 0 && S_ISLNK(st.st_mode);
    free(q);
    return link;
}

char *plat_final_path(const char *p) {
    char *r = realpath(p, NULL);
    return r;
}

bool plat_same_file(const char *a, const char *b) {
    struct stat sa, sb;
    return stat(a, &sa) == 0 && stat(b, &sb) == 0 && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
}

char *plat_profile_dir(void) {
    struct passwd *pw = getpwuid(getuid());
    return pw && pw->pw_dir ? strdup(pw->pw_dir) : NULL;
}

char *plat_final_path_raw(const char *p) { return plat_final_path(p); }

int plat_file_id(const char *p, bool follow, PlatFileId *out) {
    memset(out, 0, sizeof *out);
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') n--; /* `lnk/` names the link itself */
    char *q = malloc(n + 1);
    if (!q) return PLAT_ENOENT;
    memcpy(q, p, n);
    q[n] = 0;
    struct stat st;
    int rc = follow ? stat(q, &st) : lstat(q, &st);
    int e = errno;
    free(q);
    if (rc != 0) return posix_err(e);
    out->vol = (uint64_t)st.st_dev;
    out->hi = 0;
    out->lo = (uint64_t)st.st_ino;
    out->idx = (uint64_t)st.st_ino;
    return 0;
}

char *plat_volume_root(const char *p) {
    char *cur = realpath(p, NULL);
    if (!cur) return NULL;
    struct stat st;
    if (stat(cur, &st) != 0) {
        free(cur);
        return NULL;
    }
    for (;;) { /* climb while the parent is on the same device */
        char *slash = strrchr(cur, '/');
        if (!slash || slash == cur) {
            if (strcmp(cur, "/") != 0) {
                struct stat rs;
                if (stat("/", &rs) == 0 && rs.st_dev == st.st_dev) {
                    free(cur);
                    return strdup("/");
                }
            }
            return cur;
        }
        size_t len = (size_t)(slash - cur);
        char *parent = malloc(len + 1);
        if (!parent) return cur;
        memcpy(parent, cur, len);
        parent[len] = 0;
        struct stat ps;
        if (stat(parent, &ps) != 0 || ps.st_dev != st.st_dev) {
            free(parent);
            return cur;
        }
        free(cur);
        cur = parent;
    }
}

int plat_open_error(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 ? 0 : posix_err(errno);
}
