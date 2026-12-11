#include "platform.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <shellapi.h>
#include <bcrypt.h>
#include <userenv.h>

static UINT g_old_out_cp, g_old_in_cp;
static bool g_cp_saved = false;

/* Puts the console code pages back (runs at exit, so every exit path). */
static void restore_console(void) {
    if (!g_cp_saved) return;
    g_cp_saved = false;
    SetConsoleOutputCP(g_old_out_cp);
    SetConsoleCP(g_old_in_cp);
}

void plat_init_console(void) {
    if (!g_cp_saved) {
        g_old_out_cp = GetConsoleOutputCP();
        g_old_in_cp = GetConsoleCP();
        g_cp_saved = g_old_out_cp != 0 || g_old_in_cp != 0; /* 0 = no console */
        if (g_cp_saved) atexit(restore_console);
    }
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
}

static char *wide_to_utf8(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    char *s = malloc((size_t)n);
    if (!s) return NULL;
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL) <= 0) {
        free(s);
        return NULL;
    }
    return s;
}

static wchar_t *utf8_to_wide(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = malloc((size_t)n * sizeof(wchar_t));
    if (!w) return NULL;
    if (MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n) <= 0) {
        free(w);
        return NULL;
    }
    return w;
}

char **plat_utf8_argv(int argc, char **argv, int *out_argc) {
    int wargc = 0;
    wchar_t **wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (!wargv) {
        *out_argc = argc;
        return argv;
    }
    char **out = malloc(((size_t)wargc + 1) * sizeof(char *));
    if (!out) {
        LocalFree(wargv);
        *out_argc = argc;
        return argv;
    }
    for (int i = 0; i < wargc; i++) {
        out[i] = wide_to_utf8(wargv[i]);
        if (!out[i]) out[i] = _strdup("");
    }
    out[wargc] = NULL;
    LocalFree(wargv);
    *out_argc = wargc;
    return out;
}

FILE *plat_fopen(const char *utf8_path, const char *mode) {
    wchar_t *wp = utf8_to_wide(utf8_path);
    wchar_t *wm = utf8_to_wide(mode);
    FILE *f = NULL;
    if (wp && wm) f = _wfopen(wp, wm);
    free(wp);
    free(wm);
    return f;
}

typedef struct {
    int (*fn)(void *);
    void *arg;
    int result;
} BigStackCall;

static DWORD WINAPI big_stack_entry(LPVOID p) {
    BigStackCall *c = p;
    c->result = c->fn(c->arg);
    return 0;
}

int plat_run_big_stack(int (*fn)(void *), void *arg, size_t stack_bytes) {
    BigStackCall c = {fn, arg, 1};
    HANDLE h = CreateThread(NULL, stack_bytes, big_stack_entry, &c,
                            STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!h) return PLAT_STACK_FAILED;
    WaitForSingleObject(h, INFINITE);
    CloseHandle(h);
    return c.result;
}

double plat_monotonic(void) {
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart / (double)freq.QuadPart;
}


int plat_remove(const char *utf8_path) {
    wchar_t *wp = utf8_to_wide(utf8_path);
    if (!wp) return -1;
    int r = _wremove(wp);
    free(wp);
    return r;
}

bool plat_stdin_interactive(void) {
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    return h != INVALID_HANDLE_VALUE && h != NULL && GetConsoleMode(h, &mode);
}

static BOOL WINAPI ctrl_handler(DWORD type) {
    if (type != CTRL_C_EVENT) return FALSE; /* Ctrl+Break, close, logoff: the default */
    g_nya_interrupt = 1;
    return TRUE;
}

void plat_interrupt_install(void) { SetConsoleCtrlHandler(ctrl_handler, TRUE); }
void plat_interrupt_remove(void) { SetConsoleCtrlHandler(ctrl_handler, FALSE); }

char *plat_read_line_ex(size_t *len, bool *eof, bool *interrupted) {
    *interrupted = false;
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    if (h == INVALID_HANDLE_VALUE || !GetConsoleMode(h, &mode)) return plat_read_line_stdio_ex(len, eof, interrupted);
    size_t cap = 512, n = 0;
    wchar_t *w = malloc(cap * sizeof(wchar_t));
    if (!w) abort();
    bool got_nl = false, cut = false;
    while (!got_nl) {
        if (n + 256 > cap) {
            cap *= 2;
            wchar_t *p = realloc(w, cap * sizeof(wchar_t));
            if (!p) abort();
            w = p;
        }
        DWORD read = 0;
        SetLastError(0);
        BOOL ok = ReadConsoleW(h, w + n, 256, &read, NULL);
        PlatReadClass rc = plat_console_read_class(ok != 0, (unsigned long)read, (unsigned long)GetLastError(),
                                                   g_nya_interrupt != 0);
        if (rc != PLAT_READ_DATA) {
            if (rc == PLAT_READ_INTERRUPTED) { /* the handler thread may set the flag a moment later: wait for it */
                for (int i = 0; i < 20 && !g_nya_interrupt; i++) Sleep(5);
                cut = true;
            }
            break;
        }
        for (DWORD i = 0; i < read; i++)
            if (w[n + i] == L'\n') got_nl = true;
        n += read;
    }
    if (cut) { /* a half-typed line is dropped */
        free(w);
        g_nya_interrupt = 0;
        *interrupted = true;
        *eof = false;
        return NULL;
    }
    if (n == 0 || w[0] == 0x1A) { /* nothing read, or Ctrl+Z: end of input */
        free(w);
        *eof = true;
        return NULL;
    }
    while (n > 0 && (w[n - 1] == L'\n' || w[n - 1] == L'\r')) n--;
    int bytes = n ? WideCharToMultiByte(CP_UTF8, 0, w, (int)n, NULL, 0, NULL, NULL) : 0;
    char *out = malloc((size_t)bytes + 1);
    if (!out) abort();
    if (bytes > 0) WideCharToMultiByte(CP_UTF8, 0, w, (int)n, out, bytes, NULL, NULL);
    out[bytes] = '\0';
    free(w);
    *len = (size_t)bytes;
    *eof = false;
    return out;
}

bool plat_owns_console(void) {
    DWORD pids[2];
    return GetConsoleProcessList(pids, 2) == 1;
}

char *plat_exe_dir(void) {
    /* heap buffer, not a 64 KB local: this can run on a generator's 1 MB stack (module imports) */
    DWORD cap = 1024;
    wchar_t *buf = NULL;
    for (;;) {
        wchar_t *nb = realloc(buf, (size_t)cap * sizeof(wchar_t));
        if (!nb) {
            free(buf);
            return NULL;
        }
        buf = nb;
        DWORD n = GetModuleFileNameW(NULL, buf, cap);
        if (n == 0 || (n >= cap && cap >= 32768)) {
            free(buf);
            return NULL;
        }
        if (n < cap) break;
        cap *= 2;
    }
    wchar_t *slash = NULL;
    for (wchar_t *c = buf; *c; c++)
        if (*c == L'\\' || *c == L'/') slash = c;
    if (!slash) {
        free(buf);
        return NULL;
    }
    *slash = 0;
    char *res = wide_to_utf8(buf);
    free(buf);
    return res;
}

char *plat_abs_path(const char *utf8_path) {
    wchar_t *wp = utf8_to_wide(utf8_path);
    if (!wp) return NULL;
    DWORD need = GetFullPathNameW(wp, 0, NULL, NULL);
    if (need == 0) {
        free(wp);
        return NULL;
    }
    wchar_t *out = malloc((size_t)need * sizeof(wchar_t));
    if (!out) {
        free(wp);
        return NULL;
    }
    DWORD n = GetFullPathNameW(wp, need, out, NULL);
    free(wp);
    char *res = (n > 0 && n < need) ? wide_to_utf8(out) : NULL;
    free(out);
    return res;
}

/* Windows keeps its text rule: no change. */
char *plat_real_parent_path(const char *utf8_path) { return plat_abs_path(utf8_path); }

char *plat_real_file_path(const char *utf8_path) {
    (void)utf8_path;
    return NULL;
}


int plat_path_kind(const char *utf8_path) {
    wchar_t *wp = utf8_to_wide(utf8_path);
    if (!wp) return 0;
    DWORD a = GetFileAttributesW(wp);
    free(wp);
    if (a == INVALID_FILE_ATTRIBUTES) return 0;
    return (a & FILE_ATTRIBUTE_DIRECTORY) ? 2 : 1;
}

char *plat_getenv(const char *name) {
    wchar_t *wn = utf8_to_wide(name);
    if (!wn) return NULL;
    const wchar_t *v = _wgetenv(wn); /* the CRT copy: also sees _putenv_s from the same process */
    free(wn);
    return v ? wide_to_utf8(v) : NULL;
}

bool plat_list_dir(const char *utf8_path, char ***names, int *count) {
    *names = NULL;
    *count = 0;
    size_t n = strlen(utf8_path);
    char *pat = malloc(n + 3);
    if (!pat) return false;
    memcpy(pat, utf8_path, n);
    /* a bare drive `C:` lists that drive's current folder; it never gets a separator */
    bool bare_drive = n == 2 && utf8_path[1] == ':';
    if (n > 0 && !bare_drive && utf8_path[n - 1] != '\\' && utf8_path[n - 1] != '/')
        pat[n++] = '\\';
    pat[n++] = '*';
    pat[n] = '\0';
    wchar_t *wp = utf8_to_wide(pat);
    free(pat);
    if (!wp) return false;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(wp, &fd);
    free(wp);
    if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    char **list = NULL;
    int cnt = 0, cap = 0;
    bool ok = true;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        char *u = wide_to_utf8(fd.cFileName);
        if (!u) { ok = false; break; }
        if (cnt == cap) {
            int ncap = cap ? cap * 2 : 16;
            char **nl = realloc(list, (size_t)ncap * sizeof(char *));
            if (!nl) { free(u); ok = false; break; }
            list = nl;
            cap = ncap;
        }
        list[cnt++] = u;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (!ok) {
        for (int i = 0; i < cnt; i++) free(list[i]);
        free(list);
        return false;
    }
    *names = list;
    *count = cnt;
    return true;
}

char *plat_path_key(const char *abs_path) {
    wchar_t *wp = utf8_to_wide(abs_path);
    if (!wp) return NULL;
    wchar_t *cur = wp;
    wchar_t *longp = NULL;
    DWORD need = GetLongPathNameW(wp, NULL, 0); /* 8.3 names -> long names (the file exists) */
    if (need > 0) {
        longp = malloc((size_t)need * sizeof(wchar_t));
        if (longp) {
            DWORD got = GetLongPathNameW(wp, longp, need);
            if (got > 0 && got < need) cur = longp;
        }
    }
    CharLowerBuffW(cur, (DWORD)wcslen(cur));
    char *res = wide_to_utf8(cur);
    free(longp);
    free(wp);
    return res;
}

/* ---- Coroutine stacks: Windows fibers ---- */
struct PlatCoro {
    void (*entry)(void *);
    void *arg;
    LPVOID fiber;
    LPVOID resumer;
    bool started, finished;
    uintptr_t base;
    size_t limit;
};

static int g_coro_live = 0;

static VOID CALLBACK coro_fiber_proc(PVOID param) {
    PlatCoro *c = (PlatCoro *)param;
    ULONG_PTR lo = 0, hi = 0;
    GetCurrentThreadStackLimits(&lo, &hi); /* this fiber's stack */
    size_t size = (size_t)(hi - lo);
    size_t margin = size / 8 > 32768 ? size / 8 : 32768;
    c->base = (uintptr_t)hi - 256; /* just under the top */
    c->limit = size > margin + 4096 ? size - margin : size / 2;
    c->started = true;
    c->entry(c->arg);
    c->finished = true;
    SwitchToFiber(c->resumer); /* a fiber procedure must never return */
}

PlatCoro *plat_coro_new(void (*entry)(void *arg), void *arg, size_t reserve_bytes) {
    /* Convert the interpreter thread here so resume can never silently no-op. */
    if (!IsThreadAFiber() && !ConvertThreadToFiberEx(NULL, FIBER_FLAG_FLOAT_SWITCH)) return NULL;
    PlatCoro *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->entry = entry;
    c->arg = arg;
    c->fiber = CreateFiberEx(16 * 1024, reserve_bytes, FIBER_FLAG_FLOAT_SWITCH,
                             coro_fiber_proc, c);
    if (!c->fiber) {
        free(c);
        return NULL;
    }
    g_coro_live++;
    return c;
}

void plat_coro_resume(PlatCoro *c) {
    if (c->finished) return;
    c->resumer = GetCurrentFiber();
    SwitchToFiber(c->fiber);
}

void plat_coro_yield(PlatCoro *c) { SwitchToFiber(c->resumer); }

bool plat_coro_finished(const PlatCoro *c) { return c->finished; }

void plat_coro_free(PlatCoro *c) {
    if (!c) return;
    if (IsThreadAFiber() && c->fiber == GetCurrentFiber()) {
        fprintf(stderr, "Internal error: freeing the running coroutine.\n");
        abort();
    }
    DeleteFiber(c->fiber);
    free(c);
    g_coro_live--;
}

int plat_coro_live(void) { return g_coro_live; }

bool plat_coro_stack_guard(const PlatCoro *c, uintptr_t *base, size_t *limit) {
    if (!c->started) return false;
    *base = c->base;
    *limit = c->limit;
    return true;
}

bool plat_entropy(void *buf, size_t n) {
    return BCryptGenRandom(NULL, (PUCHAR)buf, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0;
}

/* ---- time ---- */

double plat_now(void) {
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    /* 100 ns ticks since 1601-01-01 -> seconds since 1970-01-01 */
    return (double)((int64_t)u.QuadPart - 116444736000000000LL) / 1e7;
}

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

static void sleep_once(double seconds) {
    if (!(seconds > 0)) return;
    HANDLE t = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                      TIMER_ALL_ACCESS);
    if (t) {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)(seconds * 1e7); /* negative = relative, in 100 ns */
        if (due.QuadPart == 0) due.QuadPart = -1;
        if (SetWaitableTimer(t, &due, 0, NULL, NULL, FALSE)) {
            WaitForSingleObject(t, INFINITE);
            CloseHandle(t);
            return;
        }
        CloseHandle(t);
    }
    /* No high-resolution timer (older Windows): plain Sleep, in pieces below its DWORD limit. */
    double left = seconds * 1000.0;
    while (left > 0) {
        DWORD ms = left > 1e9 ? 1000000000u : (DWORD)left;
        if (ms == 0) ms = 1;
        Sleep(ms);
        left -= (double)ms;
    }
}

bool plat_local_parts(int64_t t, struct tm *out) {
    __time64_t tt = (__time64_t)t;
    return _localtime64_s(out, &tt) == 0;
}

bool plat_local_to_utc(const struct tm *tm, int64_t *out) {
    struct tm c = *tm;
    c.tm_isdst = -1;
    __time64_t r = _mktime64(&c);
    if (r == (__time64_t)-1) return false;
    *out = (int64_t)r;
    return true;
}

void plat_sleep(double seconds) { /* long sleeps in chunks of 1e6 s: no cap, no DWORD overflow */
    while (seconds > 0) {
        double chunk = seconds > 1e6 ? 1e6 : seconds;
        sleep_once(chunk);
        seconds -= chunk;
    }
}

bool plat_setenv(const char *name, const char *value) {
    wchar_t *wn = utf8_to_wide(name);
    wchar_t *wv = value ? utf8_to_wide(value) : NULL;
    bool ok = false;
    if (wn && (wv || !value)) ok = _wputenv_s(wn, wv ? wv : L"") == 0; /* empty value removes */
    free(wn);
    free(wv);
    return ok;
}

char **plat_environ(int *count) {
    *count = 0;
    (void)_wgetenv(L"NYATHON_ENV_INIT"); /* makes sure the wide environment exists */
    wchar_t **env = _wenviron;
    int n = 0;
    if (env)
        for (wchar_t **e = env; *e; e++) n++;
    char **out = malloc((size_t)(n + 1) * sizeof(char *));
    if (!out) return NULL;
    int k = 0;
    for (int i = 0; i < n; i++) {
        if (env[i][0] == L'=') continue; /* hidden per-drive entries like =C: */
        char *u = wide_to_utf8(env[i]);
        if (u) out[k++] = u;
    }
    *count = k;
    return out;
}

int plat_pid(void) {
    return (int)GetCurrentProcessId();
}

int plat_cpu_count(void) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return si.dwNumberOfProcessors > 0 ? (int)si.dwNumberOfProcessors : 1;
}

char *plat_hostname(void) {
    wchar_t buf[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD n = MAX_COMPUTERNAME_LENGTH + 1;
    if (!GetComputerNameW(buf, &n)) return NULL;
    return wide_to_utf8(buf);
}

char *plat_username(void) {
    wchar_t buf[257];
    DWORD n = 257;
    if (!GetUserNameW(buf, &n)) return NULL;
    return wide_to_utf8(buf);
}

char *plat_home(void) {
    char *h = plat_getenv("USERPROFILE");
    if (h && h[0]) return h;
    free(h);
    h = plat_getenv("HOME");
    if (h && h[0]) return h;
    free(h);
    return plat_profile_dir();
}

char *plat_temp_dir(void) {
    wchar_t buf[MAX_PATH + 2];
    DWORD n = GetTempPathW(MAX_PATH + 2, buf);
    if (n == 0 || n > MAX_PATH + 1) return NULL;
    if (n > 3 && (buf[n - 1] == L'\\' || buf[n - 1] == L'/')) buf[n - 1] = 0;
    return wide_to_utf8(buf);
}

char *plat_cwd(void) {
    DWORD need = GetCurrentDirectoryW(0, NULL);
    if (need == 0) return NULL;
    wchar_t *w = malloc((size_t)need * sizeof(wchar_t));
    if (!w) return NULL;
    DWORD n = GetCurrentDirectoryW(need, w);
    char *res = (n > 0 && n < need) ? wide_to_utf8(w) : NULL;
    free(w);
    return res;
}

/* ---- Filesystem ---- */

static int win_err(DWORD e) {
    switch (e) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_DRIVE: return PLAT_ENOENT;
    case ERROR_ALREADY_EXISTS:
    case ERROR_FILE_EXISTS: return PLAT_EEXIST;
    case ERROR_ACCESS_DENIED:
    case ERROR_WRITE_PROTECT: return PLAT_EACCES;
    case ERROR_DIRECTORY: return PLAT_ENOTDIR;
    case ERROR_NOT_SAME_DEVICE: return PLAT_EXDEV;
    case ERROR_DIR_NOT_EMPTY: return PLAT_ENOTEMPTY;
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION: return PLAT_EBUSY;
    default: return e ? (int)e : PLAT_EACCES;
    }
}

static double ft_to_unix(FILETIME ft) {
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return ((double)u.QuadPart - 116444736000000000.0) / 1e7;
}

int plat_stat(const char *p, PlatStat *out) {
    wchar_t *wp = utf8_to_wide(p);
    if (!wp) return PLAT_ENOENT;
    WIN32_FILE_ATTRIBUTE_DATA d;
    BOOL ok = GetFileAttributesExW(wp, GetFileExInfoStandard, &d);
    DWORD e = ok ? 0 : GetLastError();
    free(wp);
    if (!ok) return win_err(e);
    out->kind = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 2 : 1;
    out->size = out->kind == 2 ? 0 : (int64_t)(((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow);
    out->modified = ft_to_unix(d.ftLastWriteTime);
    out->created = ft_to_unix(d.ftCreationTime);
    return 0;
}

int plat_mkdir(const char *p) {
    wchar_t *wp = utf8_to_wide(p);
    if (!wp) return PLAT_ENOENT;
    BOOL ok = CreateDirectoryW(wp, NULL);
    DWORD e = ok ? 0 : GetLastError();
    free(wp);
    return ok ? 0 : win_err(e);
}

int plat_rmdir(const char *p) {
    wchar_t *wp = utf8_to_wide(p);
    if (!wp) return PLAT_ENOENT;
    BOOL ok = RemoveDirectoryW(wp);
    DWORD e = ok ? 0 : GetLastError();
    free(wp);
    return ok ? 0 : win_err(e);
}

int plat_rename(const char *a, const char *b) {
    wchar_t *wa = utf8_to_wide(a), *wb = utf8_to_wide(b);
    int r = PLAT_ENOENT;
    if (wa && wb) {
        BOOL ok = MoveFileExW(wa, wb, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
        r = ok ? 0 : win_err(GetLastError());
    }
    free(wa);
    free(wb);
    return r;
}

int plat_copy_file(const char *a, const char *b) {
    wchar_t *wa = utf8_to_wide(a), *wb = utf8_to_wide(b);
    int r = PLAT_ENOENT;
    if (wa && wb) {
        BOOL ok = CopyFileW(wa, wb, FALSE);
        r = ok ? 0 : win_err(GetLastError());
    }
    free(wa);
    free(wb);
    return r;
}

int plat_chdir(const char *p) {
    wchar_t *wp = utf8_to_wide(p);
    if (!wp) return PLAT_ENOENT;
    BOOL ok = SetCurrentDirectoryW(wp);
    DWORD e = ok ? 0 : GetLastError();
    free(wp);
    return ok ? 0 : win_err(e);
}

int plat_remove_file(const char *p) {
    wchar_t *wp = utf8_to_wide(p);
    if (!wp) return PLAT_ENOENT;
    BOOL ok = DeleteFileW(wp);
    DWORD e = ok ? 0 : GetLastError();
    free(wp);
    return ok ? 0 : win_err(e);
}


static HANDLE open_for_info(const wchar_t *wp) {
    return CreateFileW(wp, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                       OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
}


/* The final path with its `\?\` prefix (as the OS names it), malloc'd UTF-8. */
char *plat_final_path_raw(const char *p) {
    wchar_t *wp = utf8_to_wide(p);
    if (!wp) return NULL;
    HANDLE h = open_for_info(wp);
    free(wp);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    DWORD need = GetFinalPathNameByHandleW(h, NULL, 0, VOLUME_NAME_DOS | FILE_NAME_NORMALIZED);
    wchar_t *buf = need ? malloc(((size_t)need + 1) * sizeof(wchar_t)) : NULL;
    char *res = NULL;
    if (buf) {
        DWORD n = GetFinalPathNameByHandleW(h, buf, need + 1, VOLUME_NAME_DOS | FILE_NAME_NORMALIZED);
        if (n > 0 && n <= need) res = wide_to_utf8(buf);
    }
    free(buf);
    CloseHandle(h);
    return res;
}

/* The same without the prefix (`\?\UNC\s\x` becomes `\s\x`): for comparing only. */
char *plat_final_path(const char *p) {
    char *r = plat_final_path_raw(p);
    if (!r) return NULL;
    if (strncmp(r, "\\\\?\\UNC\\", 8) == 0) {
        memmove(r + 2, r + 8, strlen(r + 8) + 1);
    } else if (strncmp(r, "\\\\?\\", 4) == 0) {
        memmove(r, r + 4, strlen(r + 4) + 1);
    }
    return r;
}

int plat_open_error(const char *p) {
    wchar_t *wp = utf8_to_wide(p);
    if (!wp) return PLAT_ENOENT;
    HANDLE h = open_for_info(wp);
    DWORD e = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    free(wp);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    return e ? win_err(e) : 0;
}

/* A symbolic link or junction (any name-surrogate reparse point; cloud placeholders, dedup files
 * and other reparse points are ordinary files and folders here). Trailing separators are ignored
 * (`lnk\` is the link). Opens the entry itself (FILE_FLAG_OPEN_REPARSE_POINT). If the tag cannot be
 * read but the entry is some reparse point, it counts as a link (fail safe). */
bool plat_is_link(const char *p) {
    size_t n = strlen(p);
    while (n > 1 && (p[n - 1] == '\\' || p[n - 1] == '/') && p[n - 2] != ':') n--; /* roots keep theirs */
    char *q = malloc(n + 1);
    if (!q) return false;
    memcpy(q, p, n);
    q[n] = '\0';
    wchar_t *wp = utf8_to_wide(q);
    free(q);
    if (!wp) return false;
    bool link = false;
    HANDLE h = CreateFileW(wp, FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    bool tag_known = false;
    if (h != INVALID_HANDLE_VALUE) {
        FILE_ATTRIBUTE_TAG_INFO ti;
        if (GetFileInformationByHandleEx(h, FileAttributeTagInfo, &ti, sizeof ti)) {
            tag_known = true;
            link = (ti.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                   (ti.ReparseTag & 0x20000000u) != 0; /* IsReparseTagNameSurrogate */
        }
        CloseHandle(h);
    }
    if (!tag_known) {
        DWORD a = GetFileAttributesW(wp);
        link = a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    }
    free(wp);
    return link;
}

bool plat_same_file(const char *a, const char *b) {
    wchar_t *wa = utf8_to_wide(a), *wb = utf8_to_wide(b);
    bool same = false;
    if (wa && wb) {
        HANDLE ha = open_for_info(wa), hb = open_for_info(wb);
        if (ha != INVALID_HANDLE_VALUE && hb != INVALID_HANDLE_VALUE) {
            BY_HANDLE_FILE_INFORMATION ia, ib;
            if (GetFileInformationByHandle(ha, &ia) && GetFileInformationByHandle(hb, &ib))
                same = ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber &&
                       ia.nFileIndexHigh == ib.nFileIndexHigh && ia.nFileIndexLow == ib.nFileIndexLow;
        }
        if (ha != INVALID_HANDLE_VALUE) CloseHandle(ha);
        if (hb != INVALID_HANDLE_VALUE) CloseHandle(hb);
    }
    free(wa);
    free(wb);
    return same;
}

/* Opens p for inspection (no access rights needed beyond attributes); follow = false opens the
 * entry itself. INVALID_HANDLE_VALUE + *err on failure. */
static HANDLE open_entry(const wchar_t *wp, bool follow, DWORD *err) {
    DWORD flags = FILE_FLAG_BACKUP_SEMANTICS | (follow ? 0 : FILE_FLAG_OPEN_REPARSE_POINT);
    HANDLE h = CreateFileW(wp, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, flags, NULL);
    if (h == INVALID_HANDLE_VALUE)
        h = CreateFileW(wp, FILE_READ_ATTRIBUTES,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                        flags, NULL);
    *err = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    return h;
}

static int id_of_handle(HANDLE h, PlatFileId *out) {
    BY_HANDLE_FILE_INFORMATION bi;
    if (!GetFileInformationByHandle(h, &bi)) return win_err(GetLastError());
    out->vol = bi.dwVolumeSerialNumber; /* the 32-bit serial: the same over SMB and locally */
    out->hi = 0;
    out->lo = ((uint64_t)bi.nFileIndexHigh << 32) | bi.nFileIndexLow;
    out->idx = out->lo; /* kept even when FileIdInfo replaces lo/hi: both kinds are compared */
    FILE_ID_INFO fi;
    if (GetFileInformationByHandleEx(h, FileIdInfo, &fi, sizeof fi)) {
        uint64_t lo = 0, hi = 0;
        for (int i = 7; i >= 0; i--) lo = (lo << 8) | fi.FileId.Identifier[i];
        for (int i = 15; i >= 8; i--) hi = (hi << 8) | fi.FileId.Identifier[i];
        if (lo || hi) {
            out->lo = lo;
            out->hi = hi;
        }
    }
    return 0;
}

int plat_file_id(const char *p, bool follow, PlatFileId *out) {
    memset(out, 0, sizeof *out);
    size_t n = strlen(p);
    /* `lnk\` must name the link itself; a drive root (`C:\`, `\?\C:\`) keeps its separator */
    while (n > 1 && (p[n - 1] == '\\' || p[n - 1] == '/') && p[n - 2] != ':') n--;
    char *q = malloc(n + 1);
    if (!q) return PLAT_ENOENT;
    memcpy(q, p, n);
    q[n] = '\0';
    wchar_t *wq = utf8_to_wide(q);
    free(q);
    if (!wq) return PLAT_ENOENT;
    DWORD e;
    HANDLE h = open_entry(wq, follow, &e);
    free(wq);
    if (h == INVALID_HANDLE_VALUE && n < strlen(p)) { /* a share root may need its separator */
        wchar_t *wp = utf8_to_wide(p);
        if (wp) {
            DWORD e2;
            h = open_entry(wp, follow, &e2);
            free(wp);
        }
    }
    if (h == INVALID_HANDLE_VALUE) return win_err(e);
    int r = id_of_handle(h, out);
    CloseHandle(h);
    return r;
}

char *plat_volume_root(const char *p) {
    wchar_t *wp = utf8_to_wide(p);
    if (!wp) return NULL;
    size_t cap = wcslen(wp) + MAX_PATH + 8; /* a relative p can have a longer root */
    wchar_t *buf = malloc(cap * sizeof(wchar_t));
    char *res = NULL;
    if (buf && GetVolumePathNameW(wp, buf, (DWORD)cap)) res = wide_to_utf8(buf);
    free(buf);
    free(wp);
    return res;
}

char *plat_profile_dir(void) {
    HANDLE tok;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return NULL;
    DWORD n = 0;
    GetUserProfileDirectoryW(tok, NULL, &n);
    wchar_t *w = n ? malloc((size_t)n * sizeof(wchar_t)) : NULL;
    char *res = NULL;
    if (w && GetUserProfileDirectoryW(tok, w, &n)) res = wide_to_utf8(w);
    free(w);
    CloseHandle(tok);
    return res;
}
