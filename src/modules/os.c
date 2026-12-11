/* Built-in module `os`: the environment, facts about the machine
 * and process, the script's own arguments, and os.exit. No command execution. */
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "collections.h"
#include "common.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "platform.h"
#include "table.h"
#include "fuzz_sandbox.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

/* A malloc'd platform string as a Nyathon str (freed here); NULL = `os.<what>() ...` Error. */
static bool text_result(Interp *I, char *s, const char *fq, const char *what, Value *out) {
    if (!s) return nya_raise(I, ERR_ERROR, "%s() couldn't find out %s.", fq, what);
    ObjStr *r = str_new(I, s, strlen(s));
    free(s);
    *out = V_OBJ(r);
    return true;
}

FN(os_env) {
    FUZZ_REFUSE(I, "os.env()");
    BIND("os.env", 1, "name", "default");
    ObjStr *name;
    if (!arg_str(I, "os.env", "name", a[0], &name)) return false;
    char *v = plat_getenv(name->chars);
    if (!v) {
        *out = IS_UNDEF(a[1]) ? V_VOID : a[1];
        return true;
    }
    ObjStr *r = str_new(I, v, strlen(v));
    free(v);
    *out = V_OBJ(r);
    return true;
}

FN(os_set_env) {
    FUZZ_REFUSE(I, "os.set_env()");
    BIND("os.set_env", 2, "name", "value");
    ObjStr *name, *value = NULL;
    if (!arg_str(I, "os.set_env", "name", a[0], &name)) return false;
    if (!IS_VOID(a[1]) && !arg_str(I, "os.set_env", "value", a[1], &value)) return false;
    if (name->len == 0 || strlen(name->chars) != name->len || strchr(name->chars, '='))
        return nya_raise(I, ERR_VALUE, "os.set_env() name can't be empty or contain '='.");
    if (value && strlen(value->chars) != value->len)
        return nya_raise(I, ERR_VALUE, "os.set_env() value can't contain a NUL character.");
    if (!plat_setenv(name->chars, value ? value->chars : NULL))
        return nya_raise(I, ERR_ERROR, "os.set_env() couldn't change '%s'.", name->chars);
    *out = V_VOID;
    return true;
}

FN(os_env_all) {
    FUZZ_REFUSE(I, "os.env_all()");
    BIND0("os.env_all");
    int count;
    char **env = plat_environ(&count);
    if (!env) return nya_raise(I, ERR_ERROR, "os.env_all() couldn't read the environment.");
    ObjDict *d = dict_new(I);
    ROOT(I, V_OBJ(d));
    bool ok = true;
    for (int i = 0; ok && i < count; i++) {
        char *eq = strchr(env[i], '=');
        if (!eq) continue;
        ObjStr *k = str_new(I, env[i], (size_t)(eq - env[i]));
        ROOT(I, V_OBJ(k));
        ObjStr *v = str_new(I, eq + 1, strlen(eq + 1));
        ROOT(I, V_OBJ(v));
        ok = table_set(I, &d->t, V_OBJ(k), V_OBJ(v));
        UNROOT(I, 2);
    }
    for (int i = 0; i < count; i++) free(env[i]);
    free(env);
    UNROOT(I, 1);
    *out = V_OBJ(d);
    return ok;
}

FN(os_platform) {
    BIND0("os.platform");
#if NYA_WINDOWS
    const char *p = "windows";
#elif defined(__linux__)
    const char *p = "linux";
#elif defined(__APPLE__)
    const char *p = "macos";
#else
    const char *p = "unknown";
#endif
    *out = V_OBJ(str_new(I, p, strlen(p)));
    return true;
}

FN(os_arch) {
    BIND0("os.arch");
#if defined(__x86_64__) || defined(_M_X64)
    const char *p = "x86_64";
#elif defined(__aarch64__) || defined(_M_ARM64)
    const char *p = "arm64";
#elif defined(__i386__) || defined(_M_IX86)
    const char *p = "x86";
#elif defined(__arm__) || defined(_M_ARM)
    const char *p = "arm";
#else
    const char *p = "unknown";
#endif
    *out = V_OBJ(str_new(I, p, strlen(p)));
    return true;
}

FN(os_pid) {
    BIND0("os.pid");
    *out = V_INT(plat_pid());
    return true;
}

FN(os_cpu_count) {
    BIND0("os.cpu_count");
    *out = V_INT(plat_cpu_count());
    return true;
}

FN(os_cwd) {
    FUZZ_REFUSE(I, "os.cwd()");
    BIND0("os.cwd");
    return text_result(I, plat_cwd(), "os.cwd", "the current folder", out);
}

FN(os_hostname) {
    FUZZ_REFUSE(I, "os.hostname()");
    BIND0("os.hostname");
    return text_result(I, plat_hostname(), "os.hostname", "the computer's name", out);
}

FN(os_username) {
    FUZZ_REFUSE(I, "os.username()");
    BIND0("os.username");
    return text_result(I, plat_username(), "os.username", "the user name", out);
}

FN(os_home) {
    FUZZ_REFUSE(I, "os.home()");
    BIND0("os.home");
    return text_result(I, plat_home(), "os.home", "the home folder", out);
}

FN(os_temp_dir) {
    FUZZ_REFUSE(I, "os.temp_dir()");
    BIND0("os.temp_dir");
    return text_result(I, plat_temp_dir(), "os.temp_dir", "the temporary folder", out);
}

/* The exit signal: no traceback, nothing printed; interp_run_source returns I->exit_code. */
FN(os_exit) {
    BIND("os.exit", 0, "code");
    int64_t code = 0;
    if (!IS_UNDEF(a[0])) {
        if (!arg_int(I, "os.exit", "code", a[0], &code)) return false;
        if (code < 0 || code > 255)
            return nya_raise(I, ERR_VALUE, "os.exit() needs a code from 0 to 255, got %lld.",
                             (long long)code);
    }
    nya_free_traceback(I);
    I->err_hint[0] = '\0';
    I->exit_code = (int)code;
    I->error = V_INT(code);
    I->error_kind = ERR_EXIT;
    I->has_error = true;
    return false;
}

bool mod_os_init(Interp *I, ObjModule *m) {
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"env", "os.env", os_env},
        {"set_env", "os.set_env", os_set_env},
        {"env_all", "os.env_all", os_env_all},
        {"platform", "os.platform", os_platform},
        {"arch", "os.arch", os_arch},
        {"pid", "os.pid", os_pid},
        {"cwd", "os.cwd", os_cwd},
        {"exit", "os.exit", os_exit},
        {"cpu_count", "os.cpu_count", os_cpu_count},
        {"hostname", "os.hostname", os_hostname},
        {"username", "os.username", os_username},
        {"home", "os.home", os_home},
        {"temp_dir", "os.temp_dir", os_temp_dir},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    /* args: the script's own arguments, without the script path */
    ObjList *args = list_new(I, 0);
    ROOT(I, V_OBJ(args));
    for (int i = 1; i < I->script_argc; i++) {
        ObjStr *s = str_new(I, I->script_argv[i], strlen(I->script_argv[i]));
        list_push(I, args, V_OBJ(s));
    }
    bool ok = module_add_value(I, m, "args", V_OBJ(args));
    UNROOT(I, 1);
    if (!ok) return false;
#if NYA_WINDOWS
    ObjStr *sep = str_new(I, "\\", 1);
    ROOT(I, V_OBJ(sep));
    ok = module_add_value(I, m, "sep", V_OBJ(sep));
    UNROOT(I, 1);
    if (!ok) return false;
    ObjStr *ls = str_new(I, "\r\n", 2);
#else
    ObjStr *sep = str_new(I, "/", 1);
    ROOT(I, V_OBJ(sep));
    ok = module_add_value(I, m, "sep", V_OBJ(sep));
    UNROOT(I, 1);
    if (!ok) return false;
    ObjStr *ls = str_new(I, "\n", 1);
#endif
    return module_add_value(I, m, "line_sep", V_OBJ(ls));
}
