/* Module objects: per-module globals, the module swap rule (function calls, generators,
 * clan field defaults), module attribute errors, GC safety. Each case runs normal and
 * under gc_stress. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* before every include (mkdir, setenv) */
#endif
#include "unit.h"

#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "interp.h"
#include "modules.h"
#include "object.h"
#include "platform.h"
#include "table.h"

static Interp *g_I;

static ObjModule *make_module(Interp *I, const char *name) {
    ObjStr *n = str_intern(I, name, strlen(name));
    ObjModule *m = module_new(I, n, NULL);
    ROOT(I, V_OBJ(m));
    return m;
}

static bool exec(Interp *I, ObjModule *m, const char *src) {
    size_t len = strlen(src);
    char *copy = malloc(len + 1);
    memcpy(copy, src, len + 1);
    return module_exec_source(I, m, copy, len, false);
}

static void inject(Interp *I, ObjModule *into, const char *name, ObjModule *what) {
    ObjStr *k = str_intern(I, name, strlen(name));
    CHECK(table_set(I, &into->globals, V_OBJ(k), V_OBJ(what)));
}

static Value *get(ObjModule *m, const char *name) {
    return table_get_str(&m->globals, name, strlen(name), str_hash_bytes(name, strlen(name)));
}

static int64_t get_int(ObjModule *m, const char *name) {
    Value *v = get(m, name);
    return v && IS_INT(*v) ? v->as.i : -999;
}

static void repr_of(Interp *I, ObjModule *m, const char *name, char *out, size_t n) {
    Value *v = get(m, name);
    out[0] = '\0';
    if (!v) return;
    Buf b;
    buf_init(&b);
    if (value_repr(I, *v, &b) && b.data) snprintf(out, n, "%s", b.data);
    buf_free(&b);
}

static void clear_error(Interp *I) {
    I->has_error = false;
    I->error = V_VOID;
}

static void test_isolation(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    ObjModule *a = make_module(&I, "a");
    ObjModule *b = make_module(&I, "b");
    CHECK(exec(&I, a, "cat x = 1\nthink getx() => x\nthink setx(v):\n    pride x\n    x = v\n"));
    inject(&I, b, "a", a);
    CHECK(exec(&I, b, "cat x = 2\ncat r1 = a.getx()\na.setx(5)\ncat r2 = a.getx()\n"));
    CHECK_INT(get_int(b, "x"), 2);
    CHECK_INT(get_int(b, "r1"), 1);
    CHECK_INT(get_int(b, "r2"), 5);
    CHECK_INT(get_int(a, "x"), 5);
    CHECK(I.module == NULL); /* everything swapped was restored */
    CHECK(a->state == MOD_READY && b->state == MOD_READY);
    UNROOT(&I, 2);
    interp_free(&I);
}

static void test_generator_across(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    ObjModule *a = make_module(&I, "a");
    ObjModule *b = make_module(&I, "b");
    CHECK(exec(&I, a, "cat STEP = 10\nthink gen():\n    drop STEP\n    drop STEP + 1\n"));
    inject(&I, b, "a", a);
    CHECK(exec(&I, b, "cat STEP = 99\ncat xs = list(a.gen())\n"));
    char text[64];
    repr_of(&I, b, "xs", text, sizeof text);
    CHECK_STR(text, "[10, 11]");
    UNROOT(&I, 2);
    interp_free(&I);
}

static void test_clan_default_across(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    ObjModule *a = make_module(&I, "a");
    ObjModule *b = make_module(&I, "b");
    CHECK(exec(&I, a, "cat D = 7\nclan Box:\n    cat v: int = D\n"));
    inject(&I, b, "a", a);
    CHECK(exec(&I, b, "cat D = 1\ncat b = a.Box()\ncat v = b.v\n"));
    CHECK_INT(get_int(b, "v"), 7);
    UNROOT(&I, 2);
    interp_free(&I);
}

static void test_attr_errors(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    ObjModule *a = make_module(&I, "helper");
    CHECK(exec(&I, a, "cat x = 1\nthink greet() => 1\n"));
    ObjModule *b = make_module(&I, "b");
    inject(&I, b, "a", a);
    CHECK(!exec(&I, b, "cat r = a.gret\n"));
    CHECK_STR(nya_error_message(&I),
              "Module helper has no attribute 'gret'. Did you mean 'greet'?");
    CHECK_INT(I.error_kind, ERR_ATTRIBUTE);
    clear_error(&I);

    ObjModule *c = make_module(&I, "c");
    inject(&I, c, "a", a);
    CHECK(!exec(&I, c, "a.x = 3\n"));
    CHECK_STR(nya_error_message(&I), "Can't change 'x' of module helper from outside it.");
    CHECK_INT(I.error_kind, ERR_TYPE);
    CHECK_INT(get_int(a, "x"), 1);
    clear_error(&I);

    ObjModule *d = make_module(&I, "d");
    inject(&I, d, "a", a);
    CHECK(!exec(&I, d, "shoo a.x\n"));
    CHECK_STR(nya_error_message(&I), "Can't change 'x' of module helper from outside it.");
    clear_error(&I);
    UNROOT(&I, 4);
    interp_free(&I);
}

/* A function that runs a deferred call, a static error in a module, and the module frame. */
static void test_misc(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    ObjModule *a = make_module(&I, "a");
    /* the module's own top-level defer runs when it finishes loading */
    CHECK(exec(&I, a, "cat log = []\ndefer log.append(1)\nlog.append(0)\n"));
    char text[64];
    repr_of(&I, a, "log", text, sizeof text);
    CHECK_STR(text, "[0, 1]");

    ObjModule *bad = make_module(&I, "bad");
    CHECK(!exec(&I, bad, "cat = = 3\n"));
    CHECK_INT(I.error_kind, ERR_SYNTAX); /* static errors become runtime errors */
    CHECK(I.module == NULL);
    clear_error(&I);

    /* an error raised in a function of another module keeps that module's file and source,
     * and the traceback shows the module frame */
    ObjModule *boom = make_module(&I, "boom");
    CHECK(exec(&I, boom, "think blow():\n    bring_back 1 / 0\n"));
    ObjModule *user = make_module(&I, "user");
    inject(&I, user, "boom", boom);
    CHECK(!exec(&I, user, "cat r = boom.blow()\n"));
    CHECK_INT(I.error_kind, ERR_ZERO_DIV);
    CHECK(I.err_src == boom->code && I.err_src_len == boom->code_len);
    CHECK(I.err_file == boom->display);
    CHECK(I.err_line == 2);
    CHECK(I.module == NULL && I.nframes == 0 && I.cur_file == NULL);
    clear_error(&I);
    UNROOT(&I, 2);

    ObjModule *dirs = make_module(&I, "dirs");
    inject(&I, dirs, "a", a);
    CHECK(exec(&I, dirs, "cat names = dir(a)\ncat t = str(type(a))\ncat s = str(a)\n"));
    repr_of(&I, dirs, "names", text, sizeof text);
    CHECK_STR(text, "[\"log\"]");
    repr_of(&I, dirs, "t", text, sizeof text);
    CHECK_STR(text, "\"<type module>\"");
    repr_of(&I, dirs, "s", text, sizeof text);
    CHECK_STR(text, "\"<module a>\"");
    UNROOT(&I, 3);
    interp_free(&I);
}

/* Run `src_b` as module b with module a (source src_a) injected as `a`; b's globals checked
 * by the caller through the returned module. */
static ObjModule *pair(Interp *I, const char *src_a, const char *src_b, bool *b_ok) {
    ObjModule *a = make_module(I, "a");
    CHECK(exec(I, a, src_a));
    ObjModule *b = make_module(I, "b");
    inject(I, b, "a", a);
    *b_ok = exec(I, b, src_b);
    return b;
}

static void test_cross(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    char text[64];
    bool ok;
    ObjModule *b = pair(&I, "cat D = 5\nthink f(a = D) => a\n", "cat D = 1\ncat r = a.f()\n", &ok);
    CHECK(ok);
    CHECK_INT(get_int(b, "r"), 5); /* default evaluated in a's module */
    UNROOT(&I, 2);

    b = pair(&I, "cat log = []\nthink f():\n    defer log.append(1)\n    log.append(0)\n",
             "a.f()\ncat r = a.log\n", &ok);
    CHECK(ok);
    repr_of(&I, b, "r", text, sizeof text);
    CHECK_STR(text, "[0, 1]");
    UNROOT(&I, 2);

    b = pair(&I, "cat y = 3\nthink mkc():\n    cat z = 4\n    think inner() => y + z\n    bring_back inner\n",
             "cat y = 100\ncat c = a.mkc()\ncat r = c()\n", &ok);
    CHECK(ok);
    CHECK_INT(get_int(b, "r"), 7);
    UNROOT(&I, 2);

    b = pair(&I, "think twice(f):\n    think w(n) => f(n) * 2\n    bring_back w\n",
             "@a.twice\nthink g(n) => n + 1\ncat r = g(4)\n", &ok);
    CHECK(ok);
    CHECK_INT(get_int(b, "r"), 10);
    UNROOT(&I, 2);

    /* an undefined name inside a's function must not use b's "defined later" table */
    b = pair(&I, "think f() => nope\n", "cat r = a.f()\nthink nope():\n    nap\n", &ok);
    CHECK(!ok);
    CHECK(strstr(nya_error_message(&I), "Undefined variable 'nope'") != NULL);
    clear_error(&I);
    UNROOT(&I, 2);

    /* default argument errors show the callee frame; annotation errors stay at the call site */
    b = pair(&I, "think f(a = 1 / 0) => a\n", "cat r = a.f()\n", &ok);
    CHECK(!ok);
    CHECK(I.err_ntb >= 2 && strcmp(I.err_tb[I.err_ntb - 1].name, "f()") == 0);
    clear_error(&I);
    UNROOT(&I, 2);
    interp_free(&I);
}

/* The main module is only reachable through the interpreter while another module's code
 * runs; the test never roots it. */
static void test_main_unrooted(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    ObjModule *a = make_module(&I, "a");
    CHECK(exec(&I, a, "cat x = 1\nthink mk() => [x]\n"));
    ObjModule *m = interp_main_module(&I);
    inject(&I, m, "a", a);
    UNROOT(&I, 1); /* a is reachable through main's globals only */
    const char *src = "cat r = a.mk()\ncat s = a.mk()\n";
    CHECK_INT(interp_run_source(&I, "main.nya", src, strlen(src)), 0);
    m = interp_main_module(&I);
    CHECK(m == I.main_module);
    char text[64];
    repr_of(&I, m, "r", text, sizeof text);
    CHECK_STR(text, "[1]");
    interp_free(&I);
}


/* ---- adopt: search order ---- */

static void mk_dir(const char *p) {
#if NYA_WINDOWS
    _mkdir(p);
#else
    mkdir(p, 0777);
#endif
}

static void rm_dir(const char *p) {
#if NYA_WINDOWS
    _rmdir(p);
#else
    rmdir(p);
#endif
}

static void put_file(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

static void set_env(const char *name, const char *value) {
#if NYA_WINDOWS
    _putenv_s(name, value); /* an empty value removes the variable */
#else
    if (value[0]) setenv(name, value, 1);
    else unsetenv(name);
#endif
}

/* A fresh interpreter (empty module cache) runs a module whose display folder is
 * nya_test_tmp_mods/main_dir and adopts nya_test_tmp_m; returns its `where` text. */
static void adopt_where(bool stress, char *text, size_t n) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    ObjStr *nm = str_intern(&I, "main", 4);
    ObjStr *path = str_intern(&I, "nya_test_tmp_mods/main_dir/main.nya", 34);
    ObjModule *m = module_new(&I, nm, path);
    ROOT(&I, V_OBJ(m));
    bool ok = exec(&I, m, "adopt nya_test_tmp_m\ncat w = nya_test_tmp_m.where\n");
    CHECK(ok);
    text[0] = '\0';
    if (ok) repr_of(&I, m, "w", text, n);
    UNROOT(&I, 1);
    interp_free(&I);
}

static void test_search_order(bool stress) {
    char *exe = plat_exe_dir();
    CHECK(exe != NULL);
    if (!exe) return;
    size_t el = strlen(exe);
    char *libdir = malloc(el + 32);
    char *libfile = malloc(el + 96);
#if NYA_WINDOWS
    sprintf(libdir, "%s/lib", exe); /* <exe dir>/lib */
#else
    char *upper = malloc(el + 32); /* <exe dir>/../lib/nyathon, two folders to make */
    sprintf(upper, "%s/../lib", exe);
    sprintf(libdir, "%s/nyathon", upper);
#endif
    sprintf(libfile, "%s/nya_test_tmp_m.nya", libdir);
    const char *root = "nya_test_tmp_mods";
    const char *d1 = "nya_test_tmp_mods/dir1";
    const char *md = "nya_test_tmp_mods/main_dir";
    const char *f1 = "nya_test_tmp_mods/dir1/nya_test_tmp_m.nya";
    const char *fm = "nya_test_tmp_mods/main_dir/nya_test_tmp_m.nya";
    bool made_lib = plat_path_kind(libdir) == 0;
#if !NYA_WINDOWS
    bool made_upper = plat_path_kind(upper) == 0;
    if (made_upper) mk_dir(upper);
#endif
    mk_dir(root);
    mk_dir(d1);
    mk_dir(md);
    if (made_lib) mk_dir(libdir);
    put_file(f1, "cat where = \"path\"\n");
    put_file(libfile, "cat where = \"lib\"\n");
    put_file(fm, "cat where = \"here\"\n");
    set_env("NYATHON_PATH", d1);

    char text[64];
    adopt_where(stress, text, sizeof text);
    CHECK_STR(text, "\"here\""); /* the importing file's folder comes first */
    plat_remove(fm);
    adopt_where(stress, text, sizeof text);
    CHECK_STR(text, "\"path\""); /* then NYATHON_PATH */
    set_env("NYATHON_PATH", "");
    adopt_where(stress, text, sizeof text);
    CHECK_STR(text, "\"lib\"");  /* then <exe dir>/lib */

    plat_remove(fm);
    plat_remove(f1);
    plat_remove(libfile);
    rm_dir(md);
    rm_dir(d1);
    rm_dir(root);
    if (made_lib) rm_dir(libdir);
#if !NYA_WINDOWS
    if (made_upper) rm_dir(upper);
    free(upper);
#endif
    free(libfile);
    free(libdir);
    free(exe);
}


/* Run from inside its folder, a script `main.nya` in games/ shows `adopt games.bad` errors with
 * the short name of the file (`bad.nya`, next to the display `main.nya`), not an absolute path. */
static void test_adopt_from_inside_package(bool stress) {
    const char *root = "nya_test_tmp_inside";
    const char *gd = "nya_test_tmp_inside/games";
    mk_dir(root);
    mk_dir(gd);
    put_file("nya_test_tmp_inside/games/_index.nya", "cat title = \"G\"\n");
    put_file("nya_test_tmp_inside/games/bad.nya", "cat = 3\n");
    char *abs = plat_abs_path("nya_test_tmp_inside/games/main.nya");
    CHECK(abs != NULL);
    if (abs) {
        Interp I;
        interp_init(&I);
        I.gc_stress = stress;
        interp_ensure_init(&I);
        ObjModule *m = module_new(&I, str_intern(&I, "main", 4), str_intern(&I, abs, strlen(abs)));
        ROOT(&I, V_OBJ(m));
        free(m->display);
        m->display = malloc(9);
        strcpy(m->display, "main.nya"); /* what `nyathon main.nya` run inside games/ shows */
        CHECK(!exec(&I, m, "adopt games.bad\n"));
        CHECK_INT(I.error_kind, ERR_SYNTAX);
        CHECK(I.err_file != NULL);
        if (I.err_file) CHECK_STR(I.err_file, "bad.nya");
        clear_error(&I);
        UNROOT(&I, 1);
        interp_free(&I);
        free(abs);
    }
    plat_remove("nya_test_tmp_inside/games/bad.nya");
    plat_remove("nya_test_tmp_inside/games/_index.nya");
    rm_dir(gd);
    rm_dir(root);
}


#if NYA_WINDOWS
/* Windows paths are case-insensitive: two spellings of one file are one cached module. */
static void test_case_fold(bool stress) {
    const char *root = "nya_test_tmp_mods";
    const char *d1 = "nya_test_tmp_mods/dir1";
    const char *f1 = "nya_test_tmp_mods/dir1/nya_test_tmp_m.nya";
    mk_dir(root);
    mk_dir(d1);
    put_file(f1, "cat where = \"path\"\n");
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    ObjModule *a = module_new(&I, str_intern(&I, "a", 1),
                              str_intern(&I, "nya_test_tmp_mods/dir1/a.nya", 28));
    ROOT(&I, V_OBJ(a));
    CHECK(exec(&I, a, "adopt nya_test_tmp_m\n"));
    ObjModule *b = module_new(&I, str_intern(&I, "b", 1),
                              str_intern(&I, "NYA_TEST_TMP_MODS/DIR1/b.nya", 28));
    ROOT(&I, V_OBJ(b));
    inject(&I, b, "first", (ObjModule *)AS_MODULE(*get(a, "nya_test_tmp_m")));
    CHECK(exec(&I, b, "adopt nya_test_tmp_m\ncat same = first is nya_test_tmp_m\n"));
    Value *same = get(b, "same");
    CHECK(same && IS_BOOL(*same) && same->as.b);
    UNROOT(&I, 2);
    interp_free(&I);
    plat_remove(f1);
    rm_dir(d1);
    rm_dir(root);
}
#endif

/* ---- the "no module named" message (format and the 499-byte cut) ---- */

static bool valid_utf8(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int n = *p < 0x80 ? 0 : (*p >> 5) == 6 ? 1 : (*p >> 4) == 14 ? 2 : (*p >> 3) == 30 ? 3 : -1;
        if (n < 0) return false;
        p++;
        for (int i = 0; i < n; i++, p++)
            if ((*p & 0xC0) != 0x80) return false;
    }
    return true;
}

static void test_missing_message(bool stress) {
    Buf b;
    const char *dirs[] = { "d1", "d2" };
    buf_init(&b);
    import_missing_message(&b, "a.b", "a.c", false, dirs, 2);
    CHECK_STR(b.data, "no module named 'a.b'. Did you mean 'a.c'? Searched: d1, d2");
    buf_free(&b);
    buf_init(&b);
    import_missing_message(&b, "x", NULL, true, dirs, 1);
    CHECK_STR(b.data, "no module named 'x'. Searched: built-in modules, d1");
    buf_free(&b);
    buf_init(&b);
    import_missing_message(&b, "pets", "pets", false, dirs, 1); /* never the typed name */
    CHECK_STR(b.data, "no module named 'pets'. Searched: d1");
    buf_free(&b);

    /* too long: cut to 499 bytes with "...", never inside a UTF-8 character (e-acute = 2 bytes;
     * the raw cut at byte 496 falls on the second byte of one) */
    char name[700];
    size_t k = 0;
    for (int i = 0; i < 300; i++) {
        name[k++] = (char)0xC3;
        name[k++] = (char)0xA9;
    }
    name[k] = '\0';
    buf_init(&b);
    import_missing_message(&b, name, NULL, true, dirs, 2);
    size_t n = strlen(b.data);
    CHECK(n <= 499);
    CHECK(n >= 490);
    CHECK(strcmp(b.data + n - 3, "...") == 0);
    CHECK(valid_utf8(b.data));
    CHECK(strncmp(b.data, "no module named '", 17) == 0);
    buf_free(&b);
    memset(name, 'x', 600);
    name[600] = '\0';
    buf_init(&b);
    import_missing_message(&b, name, NULL, true, dirs, 2);
    CHECK_INT((int)strlen(b.data), 499);
    CHECK(strcmp(b.data + 496, "...") == 0);
    buf_free(&b);

    /* the real error: Searched lists built-in modules, the importer's folder (".": no file),
     * NYATHON_PATH entries, then <exe dir>/lib */
    set_env("NYATHON_PATH", "");
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    ObjModule *m = make_module(&I, "main");
    CHECK(!exec(&I, m, "adopt nya_test_tmp_zzz_nothing\n"));
    const char *msg = nya_error_message(&I);
    const char *want = "no module named 'nya_test_tmp_zzz_nothing'. Searched: built-in modules, ., ";
    CHECK(strncmp(msg, want, strlen(want)) == 0);
    CHECK(strstr(msg, "lib") != NULL);
    clear_error(&I);
    CHECK(!exec(&I, make_module(&I, "m2"), "adopt nya_test_tmp_zzz_nothing.x\n"));
    CHECK(strstr(nya_error_message(&I), "built-in") == NULL); /* dotted: no built-ins listed */
    CHECK(strstr(nya_error_message(&I), "Searched: ") != NULL);
    clear_error(&I);
    UNROOT(&I, 1);
    UNROOT(&I, 1);
    interp_free(&I);
}

/* os.exit(3) runs always blocks and defers, is not caught, prints nothing on stderr (no HISS
 * block, no traceback) and interp_run_source returns the code. */
static void test_exit_quiet(bool stress) {
    const char *src =
        "adopt os\n"
        "think f():\n"
        "    defer purr(\"defer ran\")\n"
        "    investigate:\n"
        "        os.exit(3)\n"
        "    catch:\n"
        "        purr(\"WRONG caught\")\n"
        "    always:\n"
        "        purr(\"always ran\")\n"
        "f()\n"
        "purr(\"WRONG after\")\n";
    const char *tmp = "nya_test_tmp_exit_err.txt";
    fflush(stderr);
    fflush(stdout);
    int saved_err = dup(fileno(stderr));
    int saved_out = dup(fileno(stdout));
    CHECK(saved_err >= 0 && saved_out >= 0);
    CHECK(freopen(tmp, "w", stderr) != NULL);
    CHECK(freopen("nya_test_tmp_exit_out.txt", "w", stdout) != NULL);
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    int code = interp_run_source(&I, "t.nya", src, strlen(src));
    interp_free(&I);
    fflush(stderr);
    fflush(stdout);
    dup2(saved_err, fileno(stderr));
    dup2(saved_out, fileno(stdout));
    close(saved_err);
    close(saved_out);
    clearerr(stderr);
    clearerr(stdout);
    CHECK_INT(code, 3);
    size_t n = 99;
    char *err = plat_read_file(tmp, &n);
    CHECK(err != NULL && n == 0); /* stderr stayed empty */
    free(err);
    size_t m = 0;
    char *outp = plat_read_file("nya_test_tmp_exit_out.txt", &m);
    CHECK(outp != NULL && strstr(outp, "always ran") && strstr(outp, "defer ran") &&
          !strstr(outp, "WRONG"));
    free(outp);
    remove(tmp);
    remove("nya_test_tmp_exit_out.txt");
}

/* filesystem_is_protected: roots, home and its ancestors are protected; a folder inside home is
 * not. Pure text work (no disk). */
static void test_refuse_roots(bool stress) {
    (void)stress;
#if NYA_WINDOWS
    const char *home = "C:\\Users\\me";
    CHECK(filesystem_is_protected("C:\\", home));
    CHECK(filesystem_is_protected("c:/", home));
    CHECK(filesystem_is_protected("D:\\", home));
    CHECK(filesystem_is_protected("C:\\Users", home));
    CHECK(filesystem_is_protected("C:\\Users\\", home));
    CHECK(filesystem_is_protected("C:\\Users\\me", home));
    CHECK(filesystem_is_protected("c:\\users\\ME\\", home));
    CHECK(filesystem_is_protected("C:/Users/me", home));
    CHECK(filesystem_is_protected("\\\\?\\C:\\Users\\me", home));
    CHECK(filesystem_is_protected("\\\\server\\share", home));
    CHECK(filesystem_is_protected("\\\\server\\share\\", home));
    CHECK(filesystem_is_protected("\\\\server", home));
    CHECK(!filesystem_is_protected("\\\\server\\share\\folder", home));
    CHECK(!filesystem_is_protected("C:\\Users\\me\\nya_test_tmp_x", home));
    CHECK(!filesystem_is_protected("C:\\Users\\me\\nya_test_tmp_x\\", home));
    CHECK(!filesystem_is_protected("C:\\Users\\me2", home));
    CHECK(!filesystem_is_protected("C:\\Users\\other", home));
    CHECK(!filesystem_is_protected("C:\\Users\\me", NULL)); /* unknown home: roots only */
#else
    const char *home = "/home/me";
    CHECK(filesystem_is_protected("/", home));
    CHECK(filesystem_is_protected("/home", home));
    CHECK(filesystem_is_protected("/home/me", home));
    CHECK(filesystem_is_protected("/home/me/", home));
    CHECK(!filesystem_is_protected("/home/me/nya_test_tmp_x", home));
    CHECK(!filesystem_is_protected("/home/me2", home));
    CHECK(!filesystem_is_protected("/home/other", home));
    CHECK(!filesystem_is_protected("/home/me", NULL));
#endif
    CHECK(filesystem_is_protected(NULL, home));
    CHECK(filesystem_is_protected("", home));
}

#if NYA_WINDOWS
#include <windows.h>
#endif

static char *join_path(const char *a, const char *b) {
    size_t n = strlen(a) + strlen(b) + 2;
    char *r = malloc(n);
    snprintf(r, n, "%s%c%s", a, NYA_WINDOWS ? '\\' : '/', b);
    return r;
}

/* The path a recursive remove_dir would walk is exactly the one that was checked, and every
 * spelling of the protected folders is refused. All folders are made fresh under the system temp
 * dir; the "home" is a fake one in there, never the real one. */
static void test_remove_target(bool stress) {
    (void)stress;
    char *tmp = plat_temp_dir();
    CHECK(tmp != NULL);
    if (!tmp) return;
    char name[64];
    snprintf(name, sizeof name, "nya_test_tmp_rt_%d", plat_pid());
    char *base = join_path(tmp, name);
    char *home = join_path(base, "FakeHomeFolderLong");
    char *proj = join_path(home, "proj");
    char *sub = join_path(proj, "sub");
    char *other = join_path(base, "other");
    CHECK(plat_mkdir(base) == 0 || (plat_path_kind(base) == 2));
    CHECK(plat_mkdir(home) == 0);
    CHECK(plat_mkdir(proj) == 0);
    CHECK(plat_mkdir(sub) == 0);
    CHECK(plat_mkdir(other) == 0);
    const char *homes[] = {home, NULL};
    char *walk = NULL;

    CHECK_INT(filesystem_remove_target(home, homes, NULL, &walk), RT_HOME);
    CHECK_INT(filesystem_remove_target(base, homes, NULL, &walk), RT_CONTAINS_HOME);
    CHECK_INT(filesystem_remove_target(other, homes, NULL, &walk), RT_OK);
    char *fin = plat_final_path_raw(other);
    CHECK(walk != NULL && fin != NULL && strcmp(walk, fin) == 0);
    free(walk);
    free(fin);
    walk = NULL;
    char *dotted = join_path(other, ".");
    CHECK_INT(filesystem_remove_target(dotted, homes, NULL, &walk), RT_OK);
    fin = plat_final_path_raw(other);
    CHECK(walk != NULL && fin != NULL && strcmp(walk, fin) == 0); /* walked = checked, canonical */
    free(walk);
    free(fin);
    free(dotted);
    walk = NULL;
    CHECK_INT(filesystem_remove_target("nya_test_tmp_nothing_here", homes, NULL, &walk), RT_MISSING);

    /* the working folder and its ancestors */
    CHECK_INT(filesystem_remove_target(proj, homes, proj, &walk), RT_CWD);
    CHECK_INT(filesystem_remove_target(sub, homes, proj, &walk), RT_OK);
    free(walk);
    walk = NULL;
    CHECK_INT(filesystem_remove_target(other, homes, sub, &walk), RT_OK);
    free(walk);
    walk = NULL;

#if NYA_WINDOWS
    CHECK(filesystem_is_bare_drive("C:"));
    CHECK(filesystem_is_bare_drive("z:"));
    CHECK(!filesystem_is_bare_drive("C:\\"));
    CHECK(!filesystem_is_bare_drive("C:x"));
    CHECK(!filesystem_is_bare_drive("nya"));
    /* 8.3 name of the home folder */
    char shortp[MAX_PATH];
    DWORD sn = GetShortPathNameA(home, shortp, MAX_PATH);
    CHECK(sn > 0 && sn < MAX_PATH);
    if (sn > 0 && sn < MAX_PATH) {
        CHECK_INT(filesystem_remove_target(shortp, homes, NULL, &walk), RT_HOME);
        CHECK(strcmp(shortp, home) != 0);
    }
    /* \\?\ and \\.\ spellings */
    char *pre = malloc(strlen(home) + 8);
    snprintf(pre, strlen(home) + 8, "\\\\?\\%s", home);
    CHECK_INT(filesystem_remove_target(pre, homes, NULL, &walk), RT_HOME);
    snprintf(pre, strlen(home) + 8, "\\\\.\\%s", home);
    CHECK_INT(filesystem_remove_target(pre, homes, NULL, &walk), RT_HOME);
    free(pre);
    CHECK(filesystem_is_protected("\\\\?\\UNC\\server\\share", NULL));
    CHECK(filesystem_is_protected("\\\\?\\UNC\\server\\share\\", NULL));
    CHECK(!filesystem_is_protected("\\\\?\\UNC\\server\\share\\dir", NULL));
    CHECK(filesystem_is_protected("\\\\.\\C:\\", NULL));
    CHECK(filesystem_is_protected("\\\\?\\C:\\", NULL));
    CHECK(filesystem_is_protected("\\\\.\\C:\\Users\\me", "C:\\Users\\me"));
    /* junctions: a path through one is judged by where it ends up; a link that leads to a
     * protected folder (here one containing the home) is refused itself (fix round 4) */
    char *jn = join_path(base, "jn_base");
    char cmd[1024];
    snprintf(cmd, sizeof cmd, "cmd /c mklink /J \"%s\" \"%s\" > nul 2>&1", jn, base);
    int mk = system(cmd);
    CHECK_INT(mk, 0);
    if (mk == 0) {
        CHECK_INT(filesystem_remove_target(jn, homes, NULL, &walk), RT_CONTAINS_HOME);
        CHECK(walk == NULL);
        char *through = join_path(jn, "FakeHomeFolderLong");
        CHECK_INT(filesystem_remove_target(through, homes, NULL, &walk), RT_HOME);
        free(through);
        char *through2 = join_path(jn, "other");
        CHECK_INT(filesystem_remove_target(through2, homes, NULL, &walk), RT_OK);
        free(walk);
        walk = NULL;
        free(through2);
        CHECK_INT(plat_rmdir(jn), 0); /* removes the link only */
        CHECK((plat_path_kind(home) == 2));
    }
    free(jn);
#else
    CHECK(!filesystem_is_bare_drive("C:"));
#endif
    plat_rmdir(sub);
    plat_rmdir(proj);
    plat_rmdir(home);
    plat_rmdir(other);
    plat_rmdir(base);
    free(base);
    free(home);
    free(proj);
    free(sub);
    free(other);
    free(tmp);
}

#if NYA_WINDOWS
/* A folder literally named `a.` next to the fake home `a`: Win32 normalisation would turn `a.` into
 * `a`, so the walk must use the \\?\ form that keeps the dot, and the round trip must hold. */
static void test_trailing_dot(bool stress) {
    (void)stress;
    char *tmp = plat_temp_dir();
    if (!tmp) return;
    char name[64];
    snprintf(name, sizeof name, "nya_test_tmp_td_%d", plat_pid());
    char *base = join_path(tmp, name);
    char *home = join_path(base, "a");
    char *dotted_plain = join_path(base, "a.");
    char *dotted = malloc(strlen(dotted_plain) + 8);
    snprintf(dotted, strlen(dotted_plain) + 8, "\\\\?\\%s", dotted_plain);
    char *dotted_file = join_path(dotted, "inner.txt");
    CHECK(plat_mkdir(base) == 0 || plat_path_kind(base) == 2);
    CHECK(plat_mkdir(home) == 0);
    CHECK(plat_mkdir(dotted) == 0);
    const char *homes[] = {home, NULL};
    char *walk = NULL;
    /* `a.` next to the home `a`: the text form drops the dot, so it is refused (safe side) */
    CHECK_INT(filesystem_remove_target(dotted, homes, NULL, &walk), RT_HOME);
    CHECK(walk == NULL);
    /* `b.` is a legitimate target: the \?\ form is walked, it names itself, and its children are
     * reached through it (a plain `b.\*` would list `b`) */
    char *bplain = join_path(base, "b.");
    char *bdot = malloc(strlen(bplain) + 8);
    snprintf(bdot, strlen(bplain) + 8, "\\\\?\\%s", bplain);
    char *bplain2 = join_path(base, "b");
    CHECK(plat_mkdir(bdot) == 0);
    CHECK(plat_mkdir(bplain2) == 0); /* a different folder, `b`, with a child that must not be seen */
    char *bchild = join_path(bplain2, "other_child");
    CHECK(plat_mkdir(bchild) == 0);
    CHECK_INT(filesystem_remove_target(bdot, homes, NULL, &walk), RT_OK);
    CHECK(walk != NULL && strncmp(walk, "\\\\?\\", 4) == 0); /* the prefixed form is walked */
    CHECK(walk != NULL && strcmp(walk + strlen(walk) - 2, "b.") == 0);
    if (walk) {
        char *again = plat_final_path_raw(walk);
        CHECK(again != NULL && strcmp(again, walk) == 0); /* round trip */
        free(again);
        char **names;
        int count;
        CHECK(plat_list_dir(walk, &names, &count));
        CHECK_INT(count, 0); /* `b.` is empty; listing `b.\*` unprefixed would show `b`'s child */
        for (int i = 0; i < count; i++) free(names[i]);
        free(names);
    }
    free(walk);
    walk = NULL;
    plat_rmdir(bchild);
    plat_rmdir(bplain2);
    plat_rmdir(bdot);
    free(bplain);
    free(bdot);
    free(bplain2);
    free(bchild);
    /* the plain spelling is the fake home itself */
    CHECK_INT(filesystem_remove_target(dotted_plain, homes, NULL, &walk), RT_HOME);
    free(walk);
    (void)dotted_file;
    plat_rmdir(dotted);
    plat_rmdir(home);
    plat_rmdir(base);
    free(base);
    free(home);
    free(dotted_plain);
    free(dotted);
    free(dotted_file);
    free(tmp);
}
#endif

static void set_str(Interp *I, ObjModule *m, const char *name, const char *v) {
    ObjStr *k = str_intern(I, name, strlen(name));
    ROOT(I, V_OBJ(k));
    ObjStr *s = str_new(I, v, strlen(v));
    ROOT(I, V_OBJ(s));
    CHECK(table_set(I, &m->globals, V_OBJ(k), V_OBJ(s)));
    UNROOT(I, 2);
}

#if NYA_WINDOWS
/* A junction named with a trailing separator is still a link: only the link may go. */
static void test_link_trailing_sep(bool stress) {
    (void)stress;
    char *tmp = plat_temp_dir();
    if (!tmp) return;
    char name[64];
    snprintf(name, sizeof name, "nya_test_tmp_ls_%d", plat_pid());
    char *base = join_path(tmp, name);
    char *home = join_path(base, "home");
    char *tgt = join_path(base, "tgt");
    char *tfile = join_path(tgt, "precious.txt");
    char *jn = join_path(base, "jn");
    CHECK(plat_mkdir(base) == 0 || plat_path_kind(base) == 2);
    CHECK(plat_mkdir(home) == 0);
    CHECK(plat_mkdir(tgt) == 0);
    FILE *f = plat_fopen(tfile, "wb");
    CHECK(f != NULL);
    if (f) fclose(f);
    char cmd[1024];
    snprintf(cmd, sizeof cmd, "cmd /c mklink /J \"%s\" \"%s\" > nul 2>&1", jn, tgt);
    int mk = system(cmd);
    CHECK_INT(mk, 0);
    const char *homes[] = {home, NULL};
    if (mk == 0) {
        const char *tails[] = {"\\", "/", "\\\\", ""};
        for (int i = 0; i < 4; i++) {
            size_t n = strlen(jn) + 4;
            char *spelled = malloc(n);
            snprintf(spelled, n, "%s%s", jn, tails[i]);
            char *walk = NULL;
            CHECK(plat_is_link(spelled));
            CHECK_INT(filesystem_remove_target(spelled, homes, NULL, &walk), RT_LINK);
            free(walk);
            free(spelled);
        }
        CHECK(plat_path_kind(tfile) == 1); /* nothing was touched */
        CHECK_INT(plat_rmdir(jn), 0);
    }
    CHECK(plat_path_kind(tfile) == 1);
    CHECK(filesystem_is_device_path("\\\\.\\PhysicalDrive0"));
    CHECK(filesystem_is_device_path("//./C:/x"));
    CHECK(filesystem_is_device_path("\\\\?\\GLOBALROOT\\Device\\x"));
    CHECK(filesystem_is_device_path("\\\\?\\Volume{1234}\\x"));
    CHECK(!filesystem_is_device_path("\\\\?\\C:\\x"));
    CHECK(!filesystem_is_device_path("\\\\?\\UNC\\server\\share\\x"));
    CHECK(!filesystem_is_device_path("C:\\x"));
    CHECK(!filesystem_is_device_path("rel\\x"));
    plat_remove_file(tfile);
    plat_rmdir(tgt);
    plat_rmdir(home);
    plat_rmdir(base);
    free(base);
    free(home);
    free(tgt);
    free(tfile);
    free(jn);
    free(tmp);
}

/* ---- fix round 4: identity-based protection, links, normalised link-ness, device paths ---- */

static char *cat3(const char *a, const char *b, const char *c) {
    size_t n = strlen(a) + strlen(b) + strlen(c) + 1;
    char *r = malloc(n);
    snprintf(r, n, "%s%s%s", a, b, c);
    return r;
}

static bool make_junction(const char *link, const char *target) {
    char cmd[2048];
    snprintf(cmd, sizeof cmd, "cmd /c mklink /J \"%s\" \"%s\" > nul 2>&1", link, target);
    return system(cmd) == 0;
}

static bool same_id(const char *a, bool fa, const char *b, bool fb) {
    PlatFileId x, y;
    return plat_file_id(a, fa, &x) == 0 && plat_file_id(b, fb, &y) == 0 && x.vol == y.vol &&
           x.hi == y.hi && x.lo == y.lo;
}

/* `prefix` + `C$` + the rest of the drive path `C:\rest`: `\\localhost\C$\rest`. */
static char *loopback(const char *prefix, const char *abs) {
    size_t n = strlen(prefix) + strlen(abs) + 4;
    char *r = malloc(n);
    snprintf(r, n, "%s%c$%s", prefix, abs[0], abs + 2);
    return r;
}

static const char *get_cstr(ObjModule *m, const char *name) {
    Value *v = get(m, name);
    return v && IS_OBJ(*v) && v->as.obj->type == OBJ_STR ? ((ObjStr *)v->as.obj)->chars : "";
}

/* Runs remove_dir (plain and recursive) and move on P in a fresh interpreter with the home
 * (USERPROFILE and HOME) pointed at `fake_home`; every one of them must be refused (FileError
 * starting with `refused_prefix` for remove_dir, "filesystem.move() won't move" for move). */
static void check_refused_calls(const char *p, const char *fake_home, const char *move_dst,
                                bool stress) {
    char *old_up = plat_getenv("USERPROFILE"), *old_h = plat_getenv("HOME");
    CHECK(plat_setenv("USERPROFILE", fake_home));
    CHECK(plat_setenv("HOME", fake_home));
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    ObjModule *m = make_module(&I, "fsid");
    set_str(&I, m, "P", p);
    set_str(&I, m, "DST", move_dst);
    CHECK(exec(&I, m,
               "adopt filesystem\n"
               "cat r1 = \"none\"\ncat r2 = \"none\"\ncat r3 = \"none\"\n"
               "investigate:\n    filesystem.remove_dir(P)\ncatch FileError as e:\n    r1 = e.message\n"
               "investigate:\n    filesystem.remove_dir(P, recursive=awake)\n"
               "catch FileError as e:\n    r2 = e.message\n"
               "investigate:\n    filesystem.move(P, DST)\ncatch FileError as e:\n    r3 = e.message\n"));
    if (I.has_error) clear_error(&I);
    CHECK(strncmp(get_cstr(m, "r1"), "Refusing to delete", 18) == 0);
    CHECK(strncmp(get_cstr(m, "r2"), "Refusing to delete", 18) == 0);
    CHECK(strncmp(get_cstr(m, "r3"), "filesystem.move() won't move", 28) == 0);
    if (strncmp(get_cstr(m, "r1"), "Refusing", 8) != 0 ||
        strncmp(get_cstr(m, "r2"), "Refusing", 8) != 0 ||
        strncmp(get_cstr(m, "r3"), "filesystem.move()", 17) != 0)
        printf("  for %s: r1=%s | r2=%s | r3=%s\n", p, get_cstr(m, "r1"), get_cstr(m, "r2"),
               get_cstr(m, "r3"));
    UNROOT(&I, 1);
    interp_free(&I);
    CHECK(plat_setenv("USERPROFILE", old_up));
    CHECK(plat_setenv("HOME", old_h));
    free(old_up);
    free(old_h);
}

/* Identity (volume serial + file id) protection. Everything lives in a fresh folder under the
 * system temp dir; the home and cwd are fake ones in there. */
static void test_identity(bool stress) {
    char *tmp = plat_temp_dir();
    CHECK(tmp != NULL && tmp[1] == ':');
    if (!tmp || tmp[1] != ':') return;
    char name[64];
    snprintf(name, sizeof name, "nya_test_tmp_id_%d", plat_pid());
    char *base = join_path(tmp, name);
    char *home = join_path(base, "FakeHomeFolderLong");
    char *proj = join_path(home, "proj");
    char *cwd_a = join_path(base, "CwdOuterFolder");
    char *cwd_b = join_path(cwd_a, "inner");
    char *other = join_path(base, "other");
    char *jh = join_path(base, "jh_to_home");
    char *jb = join_path(base, "jb_to_base_parent");
    CHECK(plat_mkdir(base) == 0 || plat_path_kind(base) == 2);
    CHECK(plat_mkdir(home) == 0);
    CHECK(plat_mkdir(proj) == 0);
    CHECK(plat_mkdir(cwd_a) == 0);
    CHECK(plat_mkdir(cwd_b) == 0);
    CHECK(plat_mkdir(other) == 0);
    const char *homes[] = {home, NULL};
    char *walk = NULL;

    /* the identity function: different spellings of one folder agree, other folders differ */
    char shortp[MAX_PATH];
    DWORD sn = GetShortPathNameA(home, shortp, MAX_PATH);
    CHECK(sn > 0 && sn < MAX_PATH && strcmp(shortp, home) != 0);
    CHECK(same_id(home, true, shortp, true));
    char *pre = cat3("\\\\?\\", home, "");
    CHECK(same_id(home, true, pre, true));
    CHECK(same_id(home, false, pre, false));
    char *home_sep = cat3(home, "\\", "");
    CHECK(same_id(home, true, home_sep, true));
    CHECK(!same_id(home, true, base, true));
    CHECK(!same_id(home, true, other, true));
    char *missing = join_path(base, "missing");
    PlatFileId fid;
    CHECK_INT(plat_file_id(missing, true, &fid), PLAT_ENOENT);
    char *vr = plat_volume_root(home);
    char drive_root[4] = {home[0], ':', '\\', 0};
    CHECK(vr != NULL && same_id(vr, true, drive_root, true));
    free(vr);

    bool jok = make_junction(jh, home);
    CHECK(jok);
    if (jok) {
        CHECK(same_id(jh, true, home, true));   /* through the junction: the home */
        CHECK(!same_id(jh, false, home, false)); /* the junction itself is another entry */
        char *jh_sep = cat3(jh, "\\", "");
        CHECK(same_id(jh_sep, false, jh, false)); /* `jh\` names the link itself */
        free(jh_sep);
        /* a link that leads to the home is refused too (B2) */
        CHECK_INT(filesystem_remove_target(jh, homes, NULL, &walk), RT_HOME);
        CHECK(walk == NULL);
        CHECK_INT(plat_rmdir(jh), 0);
    }
    if (make_junction(jb, base)) { /* a link to a folder that contains the home */
        CHECK_INT(filesystem_remove_target(jb, homes, NULL, &walk), RT_CONTAINS_HOME);
        CHECK_INT(plat_rmdir(jb), 0);
    }

    /* loopback shares reach the same folders under a UNC spelling (B1) */
    const char *pfx[] = {"\\\\localhost\\", "\\\\127.0.0.1\\", "\\\\?\\UNC\\localhost\\"};
    int reached = 0;
    for (int i = 0; i < 3; i++) {
        char *lh = loopback(pfx[i], home);
        if (plat_file_id(lh, true, &fid) == 0) {
            reached++;
            char *lb = loopback(pfx[i], base);
            char *la = loopback(pfx[i], cwd_a);
            char *lbb = loopback(pfx[i], cwd_b);
            char *lo = loopback(pfx[i], other);
            CHECK(same_id(lh, true, home, true));
            CHECK_INT(filesystem_remove_target(lh, homes, NULL, &walk), RT_HOME);
            CHECK_INT(filesystem_remove_target(lb, homes, NULL, &walk), RT_CONTAINS_HOME);
            CHECK_INT(filesystem_remove_target(la, homes, cwd_b, &walk), RT_CWD);
            CHECK_INT(filesystem_remove_target(lbb, homes, cwd_b, &walk), RT_CWD);
            CHECK_INT(filesystem_remove_target(lo, homes, cwd_b, &walk), RT_OK);
            free(walk);
            walk = NULL;
            if (i == 0) {
                char *dst = join_path(base, "moved");
                check_refused_calls(lh, home, dst, stress);
                CHECK(plat_path_kind(proj) == 2);
                CHECK(plat_path_kind(dst) == 0);
                free(dst);
            }
            free(lb);
            free(la);
            free(lbb);
            free(lo);
        }
        free(lh);
    }
    if (!reached && !stress) printf("note: loopback shares not reachable; identity checked by junction and 8.3 spellings only\n");
    CHECK(plat_path_kind(proj) == 2);

    plat_rmdir(cwd_b);
    plat_rmdir(cwd_a);
    plat_rmdir(proj);
    plat_rmdir(home);
    plat_rmdir(other);
    plat_rmdir(base);
    free(base);
    free(home);
    free(proj);
    free(cwd_a);
    free(cwd_b);
    free(other);
    free(jh);
    free(jb);
    free(pre);
    free(home_sep);
    free(missing);
    free(tmp);
}

/* The home folder is itself a junction (B2/B3): neither the link nor its target may be removed or
 * moved, whatever the spelling (here the 8.3 name, which the text checks do not recognise). */
static void test_home_is_link(bool stress) {
    char *tmp = plat_temp_dir();
    if (!tmp) return;
    char name[64];
    snprintf(name, sizeof name, "nya_test_tmp_hl_%d", plat_pid());
    char *base = join_path(tmp, name);
    char *real = join_path(base, "RealHomeTarget");
    char *precious = join_path(real, "precious.txt");
    char *hj = join_path(base, "JunctionHomeLongName");
    char *dst = join_path(base, "moved");
    CHECK(plat_mkdir(base) == 0 || plat_path_kind(base) == 2);
    CHECK(plat_mkdir(real) == 0);
    FILE *f = plat_fopen(precious, "wb");
    CHECK(f != NULL);
    if (f) fclose(f);
    bool jok = make_junction(hj, real);
    CHECK(jok);
    if (jok) {
        const char *homes[] = {hj, NULL};
        char *walk = NULL;
        char shortp[MAX_PATH];
        DWORD sn = GetShortPathNameA(hj, shortp, MAX_PATH);
        CHECK(sn > 0 && sn < MAX_PATH && strcmp(shortp, hj) != 0);
        if (sn > 0 && sn < MAX_PATH) {
            CHECK_INT(filesystem_remove_target(shortp, homes, NULL, &walk), RT_HOME);
            CHECK(walk == NULL);
            char *ss = cat3(shortp, "\\", "");
            CHECK_INT(filesystem_remove_target(ss, homes, NULL, &walk), RT_HOME);
            free(ss);
            check_refused_calls(shortp, hj, dst, stress);
        }
        CHECK(plat_is_link(hj));
        CHECK(plat_path_kind(precious) == 1);
        CHECK(plat_path_kind(dst) == 0);
        CHECK_INT(plat_rmdir(hj), 0);
    }
    CHECK(plat_path_kind(precious) == 1);
    plat_remove_file(precious);
    plat_rmdir(real);
    plat_rmdir(base);
    free(base);
    free(real);
    free(precious);
    free(hj);
    free(dst);
    free(tmp);
}

/* A3: link-ness is decided on the normalised form, so `jn\ `, `jn\ .` and `jn/ ` (which Win32
 * turns into `jn\`) are the link; a recursive remove_dir removes only the link. */
static void test_link_normalised(bool stress) {
    char *tmp = plat_temp_dir();
    if (!tmp) return;
    char name[64];
    snprintf(name, sizeof name, "nya_test_tmp_ln_%d", plat_pid());
    char *base = join_path(tmp, name);
    char *home = join_path(base, "home");
    char *tgt = join_path(base, "tgt");
    char *tfile = join_path(tgt, "precious.txt");
    char *jn = join_path(base, "jn");
    CHECK(plat_mkdir(base) == 0 || plat_path_kind(base) == 2);
    CHECK(plat_mkdir(home) == 0);
    CHECK(plat_mkdir(tgt) == 0);
    FILE *f = plat_fopen(tfile, "wb");
    CHECK(f != NULL);
    if (f) fclose(f);
    const char *homes[] = {home, NULL};
    const char *tails[] = {"\\ ", "\\ .", "/ "};
    for (int i = 0; i < 3; i++) {
        bool jok = make_junction(jn, tgt);
        CHECK(jok);
        if (!jok) break;
        char *spelled = cat3(jn, tails[i], "");
        char *walk = NULL;
        CHECK_INT(filesystem_remove_target(spelled, homes, NULL, &walk), RT_LINK);
        CHECK(walk != NULL && strcmp(walk, jn) == 0);
        free(walk);
        Interp I;
        interp_init(&I);
        I.gc_stress = stress;
        interp_ensure_init(&I);
        ObjModule *m = make_module(&I, "fsln");
        set_str(&I, m, "P", spelled);
        CHECK(exec(&I, m, "adopt filesystem\nfilesystem.remove_dir(P, recursive=awake)\n"));
        if (I.has_error) clear_error(&I);
        UNROOT(&I, 1);
        interp_free(&I);
        CHECK(plat_path_kind(tfile) == 1); /* the target and its file survive */
        CHECK(plat_path_kind(jn) == 0);    /* only the link went */
        if (plat_path_kind(jn) != 0) plat_rmdir(jn);
        free(spelled);
    }
    CHECK(plat_path_kind(tfile) == 1);
    plat_remove_file(tfile);
    plat_rmdir(tgt);
    plat_rmdir(home);
    plat_rmdir(base);
    free(base);
    free(home);
    free(tgt);
    free(tfile);
    free(jn);
    free(tmp);
}

/* Device paths that writes (and move destinations) refuse. Pure text. */
static void test_device_paths(bool stress) {
    (void)stress;
    CHECK(filesystem_is_device_path("\\??\\C:\\x"));
    CHECK(filesystem_is_device_path("/?" "?/C:/x"));
    CHECK(filesystem_is_device_path("\\\\?\\C:"));
    CHECK(filesystem_is_device_path("//?/c:"));
    CHECK(filesystem_is_device_path("\\\\.\\C:"));
    CHECK(!filesystem_is_device_path("\\\\?\\C:\\"));
    CHECK(!filesystem_is_device_path("\\\\?\\C:\\x"));
    const char *dev[] = {"nul", "NUL", "con", "Con.txt", "prn", "aux.log", "COM1", "com9.x",
                         "LPT1", "lpt9.tar.gz", "C:\\x\\nul", "C:/x/CON.txt", "x\\aux",
                         "C:nul", "nul ", "nul .txt", "nul.", "conin$", "CONOUT$", "com\xc2\xb9",
                         "lpt\xc2\xb2.txt", "nul:", "COM0", "com0.txt", "lpt0", "LPT0.log"};
    for (size_t i = 0; i < sizeof dev / sizeof dev[0]; i++) {
        CHECK(filesystem_is_device_path(dev[i]));
        if (!filesystem_is_device_path(dev[i])) printf("  not a device: %s\n", dev[i]);
    }
    const char *plain[] = {"null", "console.txt", "com10", "lpt00", "lpt", "comx.txt",
                           "C:\\nul\\x", "nulx.txt", "xnul", "C:\\x\\connect", "auxiliary"};
    for (size_t i = 0; i < sizeof plain / sizeof plain[0]; i++) {
        CHECK(!filesystem_is_device_path(plain[i]));
        if (filesystem_is_device_path(plain[i])) printf("  wrongly a device: %s\n", plain[i]);
    }
}

/* write_text/append_text/create/copy and move refuse device destinations (ValueError). */
static void test_device_writes(bool stress) {
    char *tmp = plat_temp_dir();
    if (!tmp) return;
    char name[64];
    snprintf(name, sizeof name, "nya_test_tmp_dv_%d", plat_pid());
    char *base = join_path(tmp, name);
    char *src = join_path(base, "src.txt");
    char *dev = join_path(base, "nul.txt");
    CHECK(plat_mkdir(base) == 0 || plat_path_kind(base) == 2);
    FILE *f = plat_fopen(src, "wb");
    CHECK(f != NULL);
    if (f) fclose(f);
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    interp_ensure_init(&I);
    ObjModule *m = make_module(&I, "fsdv");
    set_str(&I, m, "S", src);
    set_str(&I, m, "D", dev);
    CHECK(exec(&I, m,
               "adopt filesystem\ncat n = 0\ncat msg = \"\"\n"
               "investigate:\n    filesystem.write_text(D, \"x\")\ncatch ValueError:\n    n += 1\n"
               "investigate:\n    filesystem.append_text(D, \"x\")\ncatch ValueError:\n    n += 1\n"
               "investigate:\n    filesystem.create(D)\ncatch ValueError:\n    n += 1\n"
               "investigate:\n    filesystem.copy(S, D)\ncatch ValueError:\n    n += 1\n"
               "investigate:\n    filesystem.move(S, D)\ncatch ValueError as e:\n    n += 1\n"
               "    msg = e.message\n"));
    if (I.has_error) clear_error(&I);
    CHECK_INT(get_int(m, "n"), 5);
    CHECK_STR(get_cstr(m, "msg"), "filesystem.move() can't write to a device path.");
    UNROOT(&I, 1);
    interp_free(&I);
    CHECK(plat_path_kind(src) == 1); /* the source was not moved */
    plat_remove_file(src);
    plat_rmdir(base);
    free(base);
    free(src);
    free(dev);
    free(tmp);
}
#endif

#if NYA_POSIX
/* POSIX: a symlink argument is judged and acted on as the link itself (plat_abs_path is lexical,
 * never realpath), so remove_dir (plain or recursive) removes only the link and move moves only
 * the link; the folder it points to and its file survive. Everything lives in a fresh mkdtemp
 * folder. Compiled by tools/posix_syntax on Windows; runs on Linux. */
static void test_posix_symlink(bool stress) {
    char *tmp = plat_temp_dir();
    if (!tmp) return;
    char *tmpl = join_path(tmp, "nya_test_tmp_sl_XXXXXX");
    char *base = mkdtemp(tmpl);
    CHECK(base != NULL);
    if (!base) {
        free(tmpl);
        free(tmp);
        return;
    }
    char *home = join_path(base, "home");
    char *tgt = join_path(base, "tgt");
    char *tfile = join_path(tgt, "precious.txt");
    char *lnk = join_path(base, "lnk");
    char *lnk2 = join_path(base, "lnk2");
    CHECK(plat_mkdir(home) == 0);
    CHECK(plat_mkdir(tgt) == 0);
    FILE *f = plat_fopen(tfile, "wb");
    CHECK(f != NULL);
    if (f) fclose(f);
    const char *homes[] = {home, NULL};
    const char *calls[] = {"filesystem.remove_dir(P, recursive=awake)\n",
                           "filesystem.remove_dir(P)\n", "filesystem.move(P, Q)\n"};
    for (int i = 0; i < 3; i++) {
        CHECK(symlink(tgt, lnk) == 0);
        char *abs = plat_abs_path(lnk);
        CHECK_STR(abs, lnk); /* the link's own path, not the target's */
        free(abs);
        char *walk = NULL;
        CHECK_INT(filesystem_remove_target(lnk, homes, NULL, &walk), RT_LINK);
        CHECK(walk != NULL && strcmp(walk, lnk) == 0);
        free(walk);
        Interp I;
        interp_init(&I);
        I.gc_stress = stress;
        interp_ensure_init(&I);
        ObjModule *m = make_module(&I, "fssl");
        set_str(&I, m, "P", lnk);
        set_str(&I, m, "Q", lnk2);
        char src[200];
        snprintf(src, sizeof src, "adopt filesystem\n%s", calls[i]);
        CHECK(exec(&I, m, src));
        if (I.has_error) clear_error(&I);
        UNROOT(&I, 1);
        interp_free(&I);
        CHECK(plat_path_kind(tfile) == 1); /* the target and its file survive */
        CHECK(!plat_is_link(lnk) && plat_path_kind(lnk) == 0); /* the link itself went */
        if (i == 2) {
            CHECK(plat_is_link(lnk2)); /* moved as a link */
            plat_remove_file(lnk2);
        }
        if (plat_is_link(lnk)) plat_remove_file(lnk);
    }
    plat_remove_file(tfile);
    plat_rmdir(tgt);
    plat_rmdir(home);
    plat_rmdir(base);
    free(home);
    free(tgt);
    free(tfile);
    free(lnk);
    free(lnk2);
    free(tmpl);
    free(tmp);
}

static void write_small(const char *path, const char *text) {
    FILE *f = plat_fopen(path, "wb");
    CHECK(f != NULL);
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

/* POSIX realpath cases, all inside one fresh mkdtemp folder:
 * (a) a script run through a symlink searches its target's folder for `adopt`;
 * (b) `dirlink/../x` for remove_dir/move is the x beside dirlink's REAL parent (what open() reads);
 * (c) links to the home folder and to the running folder are still judged by identity, and a
 *     `link/..` target is judged by its real location (judgments only, nothing is deleted). */
static void test_posix_realpath(bool stress) {
    char *tmp = plat_temp_dir();
    if (!tmp) return;
    char *tmpl = join_path(tmp, "nya_test_tmp_rp_XXXXXX");
    char *base = mkdtemp(tmpl);
    CHECK(base != NULL);
    if (!base) {
        free(tmpl);
        free(tmp);
        return;
    }
    char *realdir = join_path(base, "real dir \xC3\xA9 x");
    char *lib = join_path(realdir, "lib.nya");
    char *mainf = join_path(realdir, "main.nya");
    char *elsewhere = join_path(base, "elsewhere");
    char *link = join_path(elsewhere, "link.nya");
    CHECK(plat_mkdir(realdir) == 0);
    CHECK(plat_mkdir(elsewhere) == 0);
    write_small(lib, "cat marker = 7\n");
    write_small(mainf, "adopt lib\n");
    char *decoy = join_path(elsewhere, "lib.nya");
    write_small(decoy, "cat marker = 99\n");
    CHECK(symlink(mainf, link) == 0);
    { /* (a) */
        Interp I;
        interp_init(&I);
        I.gc_stress = stress;
        interp_ensure_init(&I);
        ObjStr *nm = str_intern(&I, "link", 4);
        ObjStr *path = str_intern(&I, link, strlen(link));
        ObjModule *m = module_new(&I, nm, path);
        ROOT(&I, V_OBJ(m));
        CHECK(exec(&I, m, "adopt lib\ncat v = lib.marker\n"));
        if (I.has_error) clear_error(&I);
        else CHECK_INT(get_int(m, "v"), 7);
        /* the shown folder is the real one too (like Python sys.path[0]), not the link's */
        ObjModule *m2 = module_new(&I, nm, path); /* a module runs its source once */
        ROOT(&I, V_OBJ(m2));
        CHECK(!exec(&I, m2, "adopt nya_test_tmp_zzz_nothing\n"));
        const char *msg = nya_error_message(&I);
        CHECK(strstr(msg, realdir) != NULL);
        CHECK(strstr(msg, elsewhere) == NULL);
        clear_error(&I);
        UNROOT(&I, 2);
        interp_free(&I);
    }
    /* (b) other/ and dirlink -> other live in different folders: x beside other's parent (base) */
    char *other = join_path(base, "other");
    char *dl_dir = join_path(base, "linkhome");
    char *dirlink = join_path(dl_dir, "dirlink");
    char *x_real = join_path(base, "x");     /* what dirlink/../x really is */
    char *x_lex = join_path(dl_dir, "x");    /* what a lexical fold would hit */
    char *viaq = join_path(dirlink, "../x");
    char *dest = join_path(base, "moved");
    CHECK(plat_mkdir(other) == 0);
    CHECK(plat_mkdir(dl_dir) == 0);
    CHECK(symlink(other, dirlink) == 0);
    CHECK(plat_mkdir(x_real) == 0);
    CHECK(plat_mkdir(x_lex) == 0);
    for (int i = 0; i < 2; i++) {
        CHECK(plat_path_kind(x_real) == 2);
        Interp I;
        interp_init(&I);
        I.gc_stress = stress;
        interp_ensure_init(&I);
        ObjModule *m = make_module(&I, "fsrp");
        set_str(&I, m, "P", viaq);
        set_str(&I, m, "Q", dest);
        CHECK(exec(&I, m, i == 0 ? "adopt filesystem\nfilesystem.remove_dir(P)\n"
                                 : "adopt filesystem\nfilesystem.move(P, Q)\n"));
        if (I.has_error) clear_error(&I);
        UNROOT(&I, 1);
        interp_free(&I);
        CHECK(plat_path_kind(x_lex) == 2); /* the lexical meaning is untouched */
        CHECK(plat_path_kind(x_real) == 0); /* the real one went / moved */
        if (i == 1) {
            CHECK(plat_path_kind(dest) == 2);
            CHECK(plat_rmdir(dest) == 0);
        }
        CHECK(plat_mkdir(x_real) == 0); /* back for the next round (stress pass) */
    }
    /* (c) judgments with a home and a cwd of our own */
    char *home = join_path(base, "home");
    char *runs = join_path(base, "runs");
    char *run = join_path(runs, "run");
    char *hl = join_path(elsewhere, "hl");
    char *cl = join_path(elsewhere, "cl");
    char *hl_up = join_path(hl, "..");
    char *cl_up = join_path(cl, "..");
    CHECK(plat_mkdir(home) == 0);
    CHECK(plat_mkdir(runs) == 0);
    CHECK(plat_mkdir(run) == 0);
    CHECK(symlink(home, hl) == 0);
    CHECK(symlink(run, cl) == 0);
    const char *homes[] = {home, NULL};
    char *walk = NULL;
    CHECK_INT(filesystem_remove_target(hl, homes, run, &walk), RT_HOME);
    free(walk);
    walk = NULL;
    CHECK_INT(filesystem_remove_target(cl, homes, run, &walk), RT_CWD);
    free(walk);
    walk = NULL;
    CHECK_INT(filesystem_remove_target(hl_up, homes, run, &walk), RT_CONTAINS_HOME);
    free(walk);
    walk = NULL;
    CHECK_INT(filesystem_remove_target(cl_up, homes, run, &walk), RT_CWD);
    free(walk);
    plat_remove_file(hl);
    plat_remove_file(cl);
    plat_rmdir(run);
    plat_rmdir(runs);
    plat_rmdir(home);
    plat_remove_file(dirlink);
    plat_rmdir(x_lex);
    plat_rmdir(x_real);
    plat_rmdir(dl_dir);
    plat_rmdir(other);
    plat_remove_file(link);
    plat_remove_file(mainf);
    plat_remove_file(decoy);
    plat_remove_file(lib);
    plat_rmdir(elsewhere);
    plat_rmdir(realdir);
    plat_rmdir(base);
    free(hl); free(cl); free(hl_up); free(cl_up); free(home); free(runs); free(run);
    free(other); free(dl_dir); free(dirlink); free(x_real); free(x_lex); free(viaq); free(dest);
    free(realdir); free(lib); free(mainf); free(elsewhere); free(link); free(decoy);
    free(tmpl);
    free(tmp);
}
#endif

/* File identity rules (final fix wave): an all-zero id is unusable (judge_identity refuses it),
 * two ids are the same entry when the volume matches and EITHER the 128-bit FileIdInfo id or the
 * 64-bit file index matches (ReFS over SMB can disagree on one of them); a zero part never
 * matches. And without any usable home or cwd, recursive deletes and folder moves are refused. */
static void test_file_ids(bool stress) {
    (void)stress;
    PlatFileId zero = {0, 0, 0, 0}, a = {7, 1, 2, 3}, same128 = {7, 1, 2, 99},
               sameidx = {7, 5, 6, 3}, other = {7, 5, 6, 4}, othervol = {8, 1, 2, 3};
    CHECK(filesystem_id_unusable(&zero));
    PlatFileId volonly = {9, 0, 0, 0};
    CHECK(filesystem_id_unusable(&volonly));
    CHECK(!filesystem_id_unusable(&a));
    CHECK(filesystem_same_id(&a, &a));
    CHECK(filesystem_same_id(&a, &same128));
    CHECK(filesystem_same_id(&a, &sameidx));
    CHECK(!filesystem_same_id(&a, &other));
    CHECK(!filesystem_same_id(&a, &othervol));
    CHECK(!filesystem_same_id(&zero, &zero));
    PlatFileId z1 = {7, 0, 0, 3}, z2 = {7, 0, 0, 4};
    CHECK(!filesystem_same_id(&z1, &z2)); /* the zero 128-bit parts don't make them equal */

    char *tmp = plat_temp_dir();
    if (!tmp) return;
    char name[64];
    snprintf(name, sizeof name, "nya_test_tmp_id_%d", plat_pid());
    char *base = join_path(tmp, name);
    char *gone = join_path(base, "not_there");
    CHECK(plat_mkdir(base) == 0 || plat_path_kind(base) == 2);
    const char *none[] = {NULL};
    const char *missing[] = {gone, NULL};
    const char *real[] = {base, NULL};
    CHECK(filesystem_refs_missing(none, NULL));
    CHECK(filesystem_refs_missing(missing, gone));
    CHECK(!filesystem_refs_missing(real, NULL));
    CHECK(!filesystem_refs_missing(none, base));
    CHECK(!filesystem_refs_missing(missing, base));
    plat_rmdir(base);
    free(gone);
    free(base);
    free(tmp);
}

static void run_tests(void) {
    for (int s = 0; s < 2; s++) {
        bool stress = s == 1;
        test_isolation(stress);
        test_generator_across(stress);
        test_clan_default_across(stress);
        test_attr_errors(stress);
        test_misc(stress);
        test_cross(stress);
        test_main_unrooted(stress);
        test_search_order(stress);
        test_adopt_from_inside_package(stress);
        test_missing_message(stress);
        test_exit_quiet(stress);
        test_refuse_roots(stress);
        test_remove_target(stress);
        test_file_ids(stress);
#if NYA_WINDOWS
        test_trailing_dot(stress);
        test_link_trailing_sep(stress);
        test_identity(stress);
        test_home_is_link(stress);
        test_link_normalised(stress);
        test_device_paths(stress);
        test_device_writes(stress);
#endif
#if NYA_WINDOWS
        test_case_fold(stress);
#endif
#if NYA_POSIX
        test_posix_symlink(stress);
        test_posix_realpath(stress);
#endif
    }
    (void)g_I;
}

UNIT_MAIN()
