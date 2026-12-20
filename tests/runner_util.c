/* Helpers shared by the test runner and its docs mode (see runner_util.h). */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE /* realpath */
#endif

#include "runner_util.h"

int runner_engines = ENGINE_TREE | ENGINE_VM;

#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <errno.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

int runner_quiet = 0;
#define say(...) do { if (!runner_quiet) printf(__VA_ARGS__); } while (0)

void list_push(StrList *l, const char *s) {
    if (l->count == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 16;
        l->items = realloc(l->items, (size_t)l->cap * sizeof(char *));
        if (!l->items) { fprintf(stderr, "runner: out of memory\n"); exit(2); }
    }
    size_t n = strlen(s) + 1;
    l->items[l->count] = malloc(n);
    if (!l->items[l->count]) { fprintf(stderr, "runner: out of memory\n"); exit(2); }
    memcpy(l->items[l->count++], s, n);
}

void list_free(StrList *l) {
    for (int i = 0; i < l->count; i++) free(l->items[i]);
    free(l->items);
    l->items = NULL;
    l->count = l->cap = 0;
}

#ifdef _WIN32
/* UTF-8 -> wide, malloc'd (NULL on failure). */
static wchar_t *u8w(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = malloc((size_t)n * sizeof(wchar_t));
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

/* Wide -> UTF-8 into out; 1 on success. */
static int w2u8(const wchar_t *w, char *out, size_t cap) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL);
    return n > 0;
}
#endif

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

int list_dir(const char *dir, StrList *out) {
#ifdef _WIN32
    char pattern[2400];
    WIN32_FIND_DATAW fd;
    snprintf(pattern, sizeof pattern, "%s/*", dir);
    wchar_t *wp = u8w(pattern);
    if (!wp) return 0;
    HANDLE h = FindFirstFileW(wp, &fd);
    free(wp);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        char name[1024];
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if (w2u8(fd.cFileName, name, sizeof name)) list_push(out, name);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL)
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
            list_push(out, e->d_name);
    closedir(d);
#endif
    if (out->count > 1) qsort(out->items, (size_t)out->count, sizeof(char *), cmp_str);
    return 1;
}

int is_dir(const char *path) {
#ifdef _WIN32
    wchar_t *w = u8w(path);
    if (!w) return 0;
    DWORD a = GetFileAttributesW(w);
    free(w);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

int has_suffix(const char *s, const char *suffix) {
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && strcmp(s + a - b, suffix) == 0;
}

static FILE *fopen_u8(const char *path, const char *mode) {
#ifdef _WIN32
    wchar_t *w = u8w(path);
    wchar_t m[8];
    size_t i = 0;
    for (; mode[i] && i < 7; i++) m[i] = (wchar_t)mode[i];
    m[i] = 0;
    if (!w) return NULL;
    FILE *f = _wfopen(w, m);
    free(w);
    return f;
#else
    return fopen(path, mode);
#endif
}

char *read_file(const char *path) {
    FILE *f = fopen_u8(path, "rb");
    if (!f) return NULL;
    size_t cap = 4096, len = 0;
    char *buf = malloc(cap);
    if (!buf) { fclose(f); return NULL; }
    size_t n;
    while ((n = fread(buf + len, 1, cap - len - 1, f)) > 0) {
        len += n;
        if (len + 1 >= cap) {
            cap *= 2;
            char *nb = realloc(buf, cap);
            if (!nb) { free(buf); fclose(f); return NULL; }
            buf = nb;
        }
    }
    fclose(f);
    buf[len] = '\0';
    return buf;
}

int file_exists(const char *path) {
    FILE *f = fopen_u8(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

int write_file(const char *path, const char *data, size_t len) {
    FILE *f = fopen_u8(path, "wb");
    if (!f) return 0;
    size_t n = len ? fwrite(data, 1, len, f) : 0;
    int ok = fclose(f) == 0 && n == len;
    return ok;
}

void normalize(char *s) {
    char *w = s;
    for (char *r = s; *r; r++) {
        if (r[0] == '\r' && r[1] == '\n') continue;
        *w++ = *r;
    }
    *w = '\0';
}

void rtrim(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
}

int source_adopts_gui(const char *src) {
    const char *p = src;
    while (p) {
        const char *q = p;
        while (*q == ' ' || *q == '\t') q++;
        if ((strncmp(q, "adopt gui", 9) == 0 &&
             (q[9] == '\n' || q[9] == '\r' || q[9] == '\0' || q[9] == ' ')) ||
            strncmp(q, "from gui adopt", 14) == 0)
            return 1;
        p = strchr(p, '\n');
        if (p) p++;
    }
    return 0;
}

void diff_hint(const char *what, const char *exp, const char *got) {
    int line = 1;
    const char *e = exp, *g = got;
    for (;;) {
        const char *ee = strchr(e, '\n'), *ge = strchr(g, '\n');
        size_t el = ee ? (size_t)(ee - e) : strlen(e);
        size_t gl = ge ? (size_t)(ge - g) : strlen(g);
        if (el != gl || memcmp(e, g, el) != 0) {
            say("    %s differs at line %d\n      expected: %.*s\n      got:      %.*s\n",
                   what, line, (int)el, e, (int)gl, g);
            return;
        }
        if (!ee || !ge) break;
        e = ee + 1;
        g = ge + 1;
        line++;
    }
    say("    %s differs\n", what);
}

#ifdef _WIN32
/* Deletes the folder at `path` and everything in it (links are removed, never followed). */
void remove_tree_w(const wchar_t *path) {
    wchar_t pat[2048];
    if (swprintf(pat, 2048, L"%ls/*", path) < 0) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            wchar_t full[2048];
            if (swprintf(full, 2048, L"%ls/%ls", path, fd.cFileName) < 0) continue;
            bool dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            bool link = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            if (dir && link) RemoveDirectoryW(full);
            else if (dir) remove_tree_w(full);
            else {
                SetFileAttributesW(full, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(full);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(path);
}

void remove_tree(const char *path) {
    wchar_t *w = u8w(path);
    if (!w) return;
    DWORD a = GetFileAttributesW(w);
    if (a != INVALID_FILE_ATTRIBUTES) {
        if ((a & FILE_ATTRIBUTE_DIRECTORY) && (a & FILE_ATTRIBUTE_REPARSE_POINT)) RemoveDirectoryW(w);
        else if (a & FILE_ATTRIBUTE_DIRECTORY) remove_tree_w(w);
        else {
            SetFileAttributesW(w, FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(w);
        }
    }
    free(w);
}
#else
void remove_tree_p(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                char full[2048];
                snprintf(full, sizeof full, "%s/%s", path, e->d_name);
                remove_tree_p(full);
            }
            closedir(d);
        }
        rmdir(path);
    } else {
        unlink(path);
    }
}

void remove_tree(const char *path) { remove_tree_p(path); }
#endif

int make_temp_dir(char *out, size_t cap) {
    static int counter = 0;
    char base[1024];
#ifdef _WIN32
    wchar_t tw[MAX_PATH + 2];
    DWORD n = GetTempPathW(MAX_PATH + 1, tw);
    if (n == 0 || n > MAX_PATH) return 0;
    if (!w2u8(tw, base, sizeof base)) return 0;
    for (char *p = base; *p; p++) if (*p == '\\') *p = '/';
#else
    const char *t = getenv("TMPDIR");
    if (t && t[0] == '/') {
        snprintf(base, sizeof base, "%s", t);
    } else if (t && t[0]) { /* a relative TMPDIR would break after the child's chdir: make it absolute */
        char cwd[900];
        if (!getcwd(cwd, sizeof cwd)) return 0;
        snprintf(base, sizeof base, "%s/%s", cwd, t);
    } else {
        snprintf(base, sizeof base, "/tmp");
    }
#endif
    size_t bl = strlen(base);
    while (bl > 1 && base[bl - 1] == '/') base[--bl] = '\0';
    for (int tries = 0; tries < 1000; tries++) {
#ifdef _WIN32
        unsigned long pid = (unsigned long)GetCurrentProcessId();
#else
        unsigned long pid = (unsigned long)getpid();
#endif
        int n2 = snprintf(out, cap, "%s/nya_docs_%lu_%d", base, pid, ++counter);
        if (n2 < 0 || (size_t)n2 >= cap) return 0;
#ifdef _WIN32
        wchar_t *w = u8w(out);
        if (!w) return 0;
        BOOL ok = CreateDirectoryW(w, NULL);
        DWORD err = GetLastError();
        free(w);
        if (ok) return 1;
        if (err != ERROR_ALREADY_EXISTS) return 0;
#else
        if (mkdir(out, 0700) == 0) return 1;
        if (errno == EEXIST) continue;
        return 0;
#endif
    }
    return 0;
}

void abs_path(const char *path, char *out, size_t cap) {
    if (!strchr(path, '/') && !strchr(path, '\\')) {
        snprintf(out, cap, "%s", path);
        return;
    }
#ifdef _WIN32
    wchar_t *w = u8w(path);
    wchar_t full[MAX_PATH * 2];
    if (w) {
        DWORD n = GetFullPathNameW(w, MAX_PATH * 2, full, NULL);
        free(w);
        if (n > 0 && n < MAX_PATH * 2 && w2u8(full, out, cap)) return;
    }
#else
    char buf[4096];
    if (realpath(path, buf)) {
        snprintf(out, cap, "%s", buf);
        return;
    }
#endif
    snprintf(out, cap, "%s", path);
}

#ifdef _WIN32
static HANDLE open_redirect(const char *path, int writing) {
    wchar_t *w = u8w(path);
    if (!w) return INVALID_HANDLE_VALUE;
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE h = CreateFileW(w, writing ? GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           &sa, writing ? CREATE_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    free(w);
    return h;
}

RunResult run_process(const char *exe, const char *const *args, const char *cwd, const char *in_path,
                      const char *out_path, const char *err_path, int timeout_sec) {
    RunResult res = {0, 0, 0};
    size_t need = strlen(exe) + 8;
    for (int i = 0; args[i]; i++) need += strlen(args[i]) + 3;
    char *line = malloc(need);
    if (!line) return res;
    size_t at = (size_t)snprintf(line, need, "\"%s\"", exe);
    for (int i = 0; args[i]; i++) at += (size_t)snprintf(line + at, need - at, " \"%s\"", args[i]);
    wchar_t *wline = u8w(line);
    free(line);
    wchar_t *wcwd = cwd ? u8w(cwd) : NULL;
    HANDLE hin = open_redirect(in_path, 0), hout = open_redirect(out_path, 1), herr = open_redirect(err_path, 1);
    if (wline && (!cwd || wcwd) && hin != INVALID_HANDLE_VALUE && hout != INVALID_HANDLE_VALUE &&
        herr != INVALID_HANDLE_VALUE) {
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = hin;
        si.hStdOutput = hout;
        si.hStdError = herr;
        /* The child starts suspended so it joins the job before it can start children of its own. The job
         * kills everything still in it when it is closed (KILL_ON_JOB_CLOSE) or on a timeout. */
        HANDLE job = CreateJobObjectW(NULL, NULL);
        if (job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION li;
            memset(&li, 0, sizeof li);
            li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li)) {
                CloseHandle(job);
                job = NULL;
            }
        }
        if (CreateProcessW(NULL, wline, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, wcwd, &si, &pi)) {
            res.started = 1;
            if (job && !AssignProcessToJobObject(job, pi.hProcess)) {
                CloseHandle(job);
                job = NULL;
            }
            ResumeThread(pi.hThread);
            if (WaitForSingleObject(pi.hProcess, (DWORD)timeout_sec * 1000u) == WAIT_TIMEOUT) {
                if (job) TerminateJobObject(job, 1);
                else TerminateProcess(pi.hProcess, 1);
                WaitForSingleObject(pi.hProcess, 5000);
                res.timed_out = 1;
            } else {
                DWORD ec = 0;
                GetExitCodeProcess(pi.hProcess, &ec);
                res.exit_code = (int)ec;
            }
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        if (job) CloseHandle(job); /* kills any child the program left running */
    }
    if (hin != INVALID_HANDLE_VALUE) CloseHandle(hin);
    if (hout != INVALID_HANDLE_VALUE) CloseHandle(hout);
    if (herr != INVALID_HANDLE_VALUE) CloseHandle(herr);
    free(wline);
    free(wcwd);
    return res;
}
#else
RunResult run_process(const char *exe, const char *const *args, const char *cwd, const char *in_path,
                      const char *out_path, const char *err_path, int timeout_sec) {
    RunResult res = {0, 0, 0};
    char *argv[32];
    int n = 0;
    argv[n++] = (char *)exe;
    for (int i = 0; args[i] && n < 30; i++) argv[n++] = (char *)args[i];
    argv[n] = NULL;
    /* A close-on-exec pipe tells the parent when the child could not set up or exec. */
    int ep[2];
    if (pipe(ep) != 0) return res;
    fcntl(ep[1], F_SETFD, FD_CLOEXEC);
    pid_t pid = fork();
    if (pid < 0) {
        close(ep[0]);
        close(ep[1]);
        return res;
    }
    if (pid == 0) {
        char fail = 1;
        close(ep[0]);
        setpgid(0, 0); /* its own process group, so a timeout can kill the whole tree */
        if (cwd && chdir(cwd) != 0) goto child_fail;
        int fi = open(in_path, O_RDONLY);
        int fo = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        int fe = open(err_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fi < 0 || fo < 0 || fe < 0) goto child_fail;
        dup2(fi, 0);
        dup2(fo, 1);
        dup2(fe, 2);
        close(fi);
        close(fo);
        close(fe);
        execvp(exe, argv);
    child_fail:
        if (write(ep[1], &fail, 1) < 0) { /* nothing more to do */ }
        _exit(127);
    }
    close(ep[1]);
    setpgid(pid, pid); /* also from the parent, in case it wins the race */
    char fail_byte;
    ssize_t got;
    do got = read(ep[0], &fail_byte, 1); while (got < 0 && errno == EINTR);
    close(ep[0]);
    int status = 0;
    if (got > 0) { /* the child never ran the program */
        waitpid(pid, &status, 0);
        return res;
    }
    res.started = 1;
    long ticks = (long)timeout_sec * 100; /* 10 ms each */
    for (;;) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) break;
        if (r < 0) { res.started = 0; return res; }
        if (ticks-- <= 0) {
            kill(-pid, SIGKILL); /* the group (the child and what it started) */
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            res.timed_out = 1;
            return res;
        }
        struct timespec ts = { 0, 10 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    if (WIFEXITED(status)) res.exit_code = WEXITSTATUS(status);
    else res.exit_code = 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    return res;
}
#endif
