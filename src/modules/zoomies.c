/* Built-in module `zoomies` : the event loop for `zoom think` functions.
 * `run`, `spawn`, `sleep`, `gather` and `timeout`. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "common.h"
#include "errors.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "zoom.h"
#include "fuzz_sandbox.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

FN(z_run) {
    BIND("zoomies.run", 1, "z");
    return zoom_run(I, a[0], out);
}

FN(z_spawn) {
    BIND("zoomies.spawn", 1, "z");
    return zoom_spawn(I, a[0], out);
}

/* Checks `seconds` for fname: a finite int or float, not negative. On success *s is the number
 * and (when `text` is not NULL) *text the number as purr shows it (malloc'd, the caller frees it). */
static bool seconds_arg(Interp *I, const char *fname, Value v, double *s, char **text) {
    if (IS_INT(v)) *s = (double)v.as.i;
    else if (IS_FLOAT(v)) *s = v.as.f;
    else
        return nya_raise(I, ERR_TYPE, "%s() needs a number of seconds, got %s.", fname, value_type_name(v));
    Buf b;
    buf_init(&b);
    if (!value_repr(I, v, &b)) {
        buf_free(&b);
        return false;
    }
    bool bad = true;
    if (isnan(*s) || isinf(*s))
        nya_raise(I, ERR_VALUE, "%s() needs a finite number of seconds, got %s.", fname, b.data);
    else if (*s < 0)
        nya_raise(I, ERR_VALUE, "%s() needs 0 or more seconds, got %s.", fname, b.data);
    else
        bad = false;
    if (!bad && text) {
        *text = malloc(b.len + 1);
        if (!*text) buf_oom();
        memcpy(*text, b.data, b.len + 1);
    }
    buf_free(&b);
    return !bad;
}

FN(z_sleep) {
    FUZZ_REFUSE(I, "zoomies.sleep()");
    BIND("zoomies.sleep", 1, "seconds");
    double s;
    if (!seconds_arg(I, "zoomies.sleep", a[0], &s, NULL)) return false;
    return zoom_sleep_new(I, s, out);
}

FN(z_gather) {
    if (kwargs && kwargs->t.live > 0)
        return nya_raise(I, ERR_TYPE, "zoomies.gather() doesn't take keyword arguments.");
    return zoom_gather_new(I, argv, argc, out);
}

FN(z_timeout) {
    FUZZ_REFUSE(I, "zoomies.timeout()");
    BIND("zoomies.timeout", 2, "aw", "seconds");
    if (!IS_ZOOM(a[0]) && !zoom_is_task(a[0])) /* checked first so the seconds check can't hide it */
        return nya_raise(I, ERR_TYPE, "zoomies.timeout() needs a zoom call or task, got %s.",
                         value_type_name(a[0]));
    double s;
    char *text = NULL;
    if (!seconds_arg(I, "zoomies.timeout", a[1], &s, &text)) return false;
    bool ok = zoom_timeout_new(I, a[0], s, text, out);
    free(text);
    return ok;
}

bool mod_zoomies_init(Interp *I, ObjModule *m) {
    if (!zoom_types_init(I)) return false;
    static const struct {
        const char *name, *qual;
        NativeFn fn;
    } fns[] = {
        {"run", "zoomies.run", z_run},
        {"spawn", "zoomies.spawn", z_spawn},
        {"sleep", "zoomies.sleep", z_sleep},
        {"gather", "zoomies.gather", z_gather},
        {"timeout", "zoomies.timeout", z_timeout},
    };
    for (size_t i = 0; i < sizeof fns / sizeof fns[0]; i++)
        if (!module_add_fn(I, m, fns[i].name, fns[i].qual, fns[i].fn)) return false;
    return true;
}
