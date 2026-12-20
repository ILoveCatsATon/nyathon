#define _POSIX_C_SOURCE 200809L /* open_memstream */
/* fuzz_run_source: one program through the NYA_FUZZ build (see fuzz_core.h and src/fuzz_sandbox.h). */
#ifndef NYA_FUZZ
#error "tools/fuzz/fuzz_core.c is only for the NYA_FUZZ build"
#endif

#include "fuzz_core.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "buf.h"
#include "diag.h"
#include "errors.h"
#include "fuzz_sandbox.h"
#include "interp.h"
#include "lexer.h"
#include "parser.h"
#include "platform.h"
#include "resolver.h"

typedef struct {
    const char *src; /* NUL-terminated copy, `len` bytes */
    size_t len;
    int mode;
    Buf *out;
    int code;
    int use_vm;
} FuzzJob;

static int check_job(const FuzzJob *j) {
    TokenList toks;
    Diag err;
    if (!lex_source(j->src, j->len, "fuzz.nya", &toks, &err)) return 2;
    Arena *arena = arena_new();
    DiagList list;
    diaglist_init(&list);
    Node *prog = parse_program_all(&toks, j->src, j->len, "fuzz.nya", arena, &list);
    tokens_free(&toks);
    int code = 0;
    if (list.count > 0 || !prog) code = 2;
    else if (j->mode == 1 && !resolve_program_all(prog, "fuzz.nya", arena, &list)) code = 2;
    diaglist_free(&list);
    arena_free(arena);
    return code;
}

static int job_run(void *p) {
    FuzzJob *j = p;
    if (j->mode != 2) return j->code = check_job(j);
    Interp I;
    interp_init(&I);
    I.use_vm = j->use_vm != 0;
    I.max_depth = 3000;
    char stack_marker;
    I.stack_base = PLAT_STACK_HERE(stack_marker);
    I.stack_limit = (size_t)56 * 1024 * 1024;
    I.capture = j->out;
    fuzz_setup(&I);
    int code = interp_run_source(&I, "fuzz.nya", j->src, j->len);
    if (I.fuzz_over) buf_append(j->out, "Fuzz budget used up.\n", 21);
    interp_free(&I);
    return j->code = code;
}

/* One long-lived worker thread with a 64 MB stack runs every input (created on first use, never joined).
 * A fresh pthread per input made ASan/LSan keep bookkeeping for every thread ever created: RSS grew about
 * 190 bytes per run until libFuzzer's -rss_limit_mb stopped the hunt. The caller hands a job over with a
 * mutex and two condition variables and waits for it; the fuzzer is single-threaded, so there is at most
 * one job at a time. */
#define FUZZ_STACK_BYTES ((size_t)64 * 1024 * 1024)

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_job_cv = PTHREAD_COND_INITIALIZER;
static pthread_cond_t g_done_cv = PTHREAD_COND_INITIALIZER;
static FuzzJob *g_job; /* pending job, NULL when none */
static int g_done;     /* set by the worker when the job has run */
static int g_started;  /* 0 = no worker yet, 1 = running, -1 = could not start */

static void *worker_main(void *unused) {
    (void)unused;
    pthread_mutex_lock(&g_mu);
    for (;;) {
        while (!g_job) pthread_cond_wait(&g_job_cv, &g_mu);
        FuzzJob *j = g_job;
        pthread_mutex_unlock(&g_mu);
        job_run(j);
        pthread_mutex_lock(&g_mu);
        g_job = NULL;
        g_done = 1;
        pthread_cond_signal(&g_done_cv);
    }
    return NULL;
}

static int start_worker(void) {
    pthread_attr_t attr;
    pthread_t th;
    if (pthread_attr_init(&attr) != 0) return -1;
    int rc = pthread_attr_setstacksize(&attr, FUZZ_STACK_BYTES);
    if (rc == 0) rc = pthread_create(&th, &attr, worker_main, NULL);
    pthread_attr_destroy(&attr);
    if (rc != 0) return -1;
    pthread_detach(th);
    return 1;
}

/* Runs `job` on the worker and returns its code, or -1 if the worker could not start. */
static int run_on_worker(FuzzJob *job) {
    pthread_mutex_lock(&g_mu);
    if (g_started == 0) g_started = start_worker();
    if (g_started < 0) {
        pthread_mutex_unlock(&g_mu);
        return -1;
    }
    g_done = 0;
    g_job = job;
    pthread_cond_signal(&g_job_cv);
    while (!g_done) pthread_cond_wait(&g_done_cv, &g_mu);
    pthread_mutex_unlock(&g_mu);
    return job->code;
}

/* Runs one program; its own output goes to `out`, stdout is discarded, and stderr is appended to `err` when
 * that is not NULL (else discarded). */
static int run_capture(const char *src, size_t len, int mode, Buf *out, Buf *err, int use_vm) {
    static FILE *sink;
    if (!sink) sink = fopen("/dev/null", "w");
    char *copy = malloc(len + 1);
    if (!copy) return -1;
    memcpy(copy, src, len);
    copy[len] = '\0';
    Buf scratch;
    buf_init(&scratch);
    FuzzJob job = {copy, len, mode, out ? out : &scratch, 0, use_vm};
    /* Swap the stdio streams, not the descriptors: a sanitizer or libFuzzer report still reaches fd 2. */
    FILE *old_out = stdout, *old_err = stderr;
    FILE *mem = NULL;
    char *mem_data = NULL;
    size_t mem_len = 0;
    if (err) mem = open_memstream(&mem_data, &mem_len);
    if (err && !mem) abort(); /* a silent empty stderr would make every comparison vacuous */
    fflush(stdout);
    fflush(stderr);
    if (sink) stdout = stderr = sink;
    if (mem) stderr = mem;
    int rc = run_on_worker(&job);
    if (sink) fflush(sink);
    if (mem) {
        fclose(mem);
        if (mem_data) buf_append(err, mem_data, mem_len);
        free(mem_data);
    }
    stdout = old_out;
    stderr = old_err;
    buf_free(&scratch);
    free(copy);
    return rc;
}

int fuzz_run_source_capture(const char *src, size_t len, int mode, Buf *out) {
    return run_capture(src, len, mode, out, NULL, 1);
}

int fuzz_run_source_engine(const char *src, size_t len, int use_vm, Buf *out, Buf *err) {
    return run_capture(src, len, 2, out, err, use_vm);
}

int fuzz_run_source(const char *src, size_t len, int mode) {
    return fuzz_run_source_capture(src, len, mode, NULL);
}
