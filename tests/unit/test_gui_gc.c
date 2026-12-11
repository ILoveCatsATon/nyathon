/* gui: canvas memory is plain malloc; it must be freed on close and counted by the GC so abandoned
 * windows are swept. 60 hidden 2048x2048 windows are 960 MB if nothing is
 * released. Hidden windows only. */
#include "unit.h"

#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "gui_backend.h"
#include "interp.h"

#if NYA_WINDOWS
#define PSAPI_VERSION 2
#include <windows.h>
#include <psapi.h>
static size_t peak_bytes(void) {
    PROCESS_MEMORY_COUNTERS pmc;
    if (!K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) return 0;
    return pmc.PeakPagefileUsage; /* committed memory: what malloc'd canvases cost */
}
#else
static size_t peak_bytes(void) { return 0; }
#endif

#define MB ((size_t)1024 * 1024)

static void run_loop(const char *src, bool stress, size_t *peak_out) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    int rc = interp_run_source(&I, "t.nya", src, strlen(src));
    CHECK_INT(rc, 0);
    if (peak_out) *peak_out = peak_bytes();
    /* every window is closed or unreachable: at most a few canvases may still be counted */
    CHECK(I.bytes < 100 * MB);
    interp_free(&I);
}

static void run_tests(void) {
    if (!gui_backend_available()) { /* a build without X11: adopt gui raises ImportError */
        printf("  no gui backend in this build: skipped\n");
        return;
    }
    size_t base = peak_bytes(), peak = 0;
    /* closed explicitly: each canvas is freed at close, no sweep needed */
    run_loop("adopt gui\ncat i = 0\nwhile i < 60:\n    cat w = gui.window(\"t\", 2048, 2048, hidden=awake)\n"
             "    w.clear(\"red\")\n    w.close()\n    i += 1\n", false, &peak);
    printf("  closed loop: peak commit %zu MB (base %zu MB)\n", peak / MB, base / MB);
    if (peak) CHECK(peak - base < 200 * MB);
    /* abandoned (never closed): the canvas bytes count toward the GC trigger, so sweeps run */
    base = peak_bytes();
    run_loop("adopt gui\ncat i = 0\nwhile i < 60:\n    cat w = gui.window(\"t\", 2048, 2048, hidden=awake)\n"
             "    w.clear(\"red\")\n    i += 1\n", false, &peak);
    printf("  abandoned loop: peak commit %zu MB (base %zu MB)\n", peak / MB, base / MB);
    if (peak) CHECK(peak - base < 400 * MB);
    /* a window and its widgets form a cycle (window list -> widget -> window): swept together */
    base = peak_bytes();
    run_loop("adopt gui\ncat i = 0\nwhile i < 60:\n    cat w = gui.window(\"t\", 2048, 2048, hidden=awake)\n"
             "    w.button(1, 1, \"b\", kitten(): w)\n    w.label(0, 0, \"l\")\n    w.textbox(0, 20, 64)\n    i += 1\n", false, &peak);
    printf("  abandoned with widgets: peak commit %zu MB (base %zu MB)\n", peak / MB, base / MB);
    if (peak) CHECK(peak - base < 400 * MB);
    /* a closed window raises, keeps width/height and its repr */
    run_loop("adopt gui\ncat w = gui.window(\"t\", 30, 20, hidden=awake)\nw.close()\n"
             "insist w.width == 30 and w.height == 20\ninsist repr(w) == \"<Window \\\"t\\\" 30x20 hidden closed>\"\n", false, NULL);
    run_loop("adopt gui\ncat i = 0\nwhile i < 20:\n    cat w = gui.window(\"t\", 300, 300, hidden=awake)\n    i += 1\n", true, NULL);
}

UNIT_MAIN()
