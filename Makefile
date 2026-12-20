# Nyathon Makefile (Linux; tested on Arch Linux with gcc and clang, see STATUS.md)
CC ?= gcc
# -Werror only for the test builds (make test, SAN=1, fuzz-check); plain make and make install print warnings but build.
WERROR ?=
# `make test` sets it at parse time so the flags stamp (build/flags.txt) changes and every object is rebuilt with -Werror,
# even after a plain `make` left up-to-date objects built without it.
ifneq ($(filter test,$(MAKECMDGOALS)),)
  WERROR = -Werror
endif
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic $(WERROR) -Wno-unused-parameter -O2 -g -Isrc -Itests/unit
LIBS = -lm -lpthread
LDFLAGS =
BUILD = build

# Sanitizer build: `make SAN=1 test` (with X11: `xvfb-run -a -s "-noreset" make SAN=1 test`) builds everything
# with AddressSanitizer + UndefinedBehaviorSanitizer at -O1 into build-san/ (never mixed with build/) and runs
# the whole suite; any report fails the run (UB halts, leaks count, see tools/linux/lsan.supp). The ucontext
# coroutine switches carry ASan fiber annotations in this build only (src/platform_posix.c).
SAN ?= 0
ifeq ($(SAN),1)
  BUILD = build-san
  WERROR = -Werror
  SAN_FLAGS = -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -O1
  CFLAGS += $(SAN_FLAGS)
  LDFLAGS += $(SAN_FLAGS)
  # max_uar_stack_size_log=16: ASan gives every coroutine stack its own fake stack (use-after-return
  # checking); at the default size (2^20 per size class) the 2000 tasks of async/many_tasks need 3.5 GB.
  export ASAN_OPTIONS ?= detect_leaks=1:halt_on_error=1:exitcode=86:max_uar_stack_size_log=16
  export UBSAN_OPTIONS ?= halt_on_error=1:print_stacktrace=1:exitcode=86
  export LSAN_OPTIONS ?= suppressions=$(CURDIR)/tools/linux/lsan.supp:print_suppressions=0
endif

# Profiling build: `make prof` builds build-prof/nyathon with the normal flags plus -pg (never mixed with build/, not
# stripped). Run it from an empty folder: it writes gmon.out there at exit; then `gprof build-prof/nyathon gmon.out`.
# (For perf, profile a normal build instead.) Tools: bench/README.md, "Profiling".
PROF ?= 0
ifeq ($(PROF),1)
  BUILD = build-prof
  CFLAGS += -pg
  LDFLAGS += -pg
endif

# Fuzz build: `make fuzz-check` builds everything with -DNYA_FUZZ (src/fuzz_sandbox.h: outside-world functions refuse,
# step and byte budgets) plus ASan+UBSan into build-fuzz/ (never mixed with build/) and runs
# tools/fuzz/sandbox_test.sh and the differential selftest (build-fuzz/fuzz_diff_selftest, 3 fixed programs). -Werror is on here as in every test build.
FUZZ ?= 0
FUZZ_COV ?=
ifeq ($(FUZZ),1)
  BUILD = build-fuzz
  WERROR = -Werror
  FUZZ_FLAGS = -DNYA_FUZZ -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -O1 $(FUZZ_COV)
  CFLAGS += $(FUZZ_FLAGS) -Itools/fuzz
  LDFLAGS += $(FUZZ_FLAGS)
  export ASAN_OPTIONS ?= detect_leaks=1:halt_on_error=1:exitcode=86:max_uar_stack_size_log=16
  export UBSAN_OPTIONS ?= halt_on_error=1:print_stacktrace=1:exitcode=86
  export LSAN_OPTIONS ?= suppressions=$(CURDIR)/tools/linux/lsan.supp:print_suppressions=0
endif

# Link-time optimisation (see "compiler flags" in bench/RESULTS.md) for the normal, test and prof builds; not for the sanitizer and
# fuzz builds (-O1, they want fast rebuilds). Every compile AND link line carries CFLAGS, so -flto reaches both.
# gcc: -flto-partition=one (one LTRANS job: with several, the Windows gcc prints a 'serial compilation' warning); clang has no such option.
# `make LTO=0` builds without link-time optimisation.
LTO ?= 1
ifeq ($(SAN)$(FUZZ)$(LTO),001)
  LTO_FLAGS := $(if $(findstring clang,$(shell $(CC) --version 2>/dev/null)),-flto,-flto -flto-partition=one)
  CFLAGS += $(LTO_FLAGS)
endif

# Optional X11 window backend for the gui module (src/gui_backend_x11.c).
# NYA_X11=auto (default): used when `pkg-config --exists x11`; NYA_X11=1: forced on (the pkg-config flags
# when pkg-config knows x11, else plain -lX11 with the default include path); NYA_X11=0: forced off (the gui
# module then reports "needs X11" and `make test` skips the gui tests).
# With X11 and no desktop, run the tests as `xvfb-run -a -s "-noreset" make test`: every golden is its own
# process, and a plain xvfb-run server resets (refusing connections for a moment) whenever its last client leaves.
NYA_X11 ?= auto
X11_PKG := $(shell pkg-config --exists x11 >/dev/null 2>&1 && echo yes)
ifeq ($(NYA_X11),auto)
  ifeq ($(X11_PKG),yes)
    NYA_X11_ON = 1
  endif
endif
ifeq ($(NYA_X11),1)
  NYA_X11_ON = 1
endif
ifeq ($(NYA_X11_ON),1)
  ifeq ($(X11_PKG),yes)
    CFLAGS += -DNYA_HAVE_X11 $(shell pkg-config --cflags x11)
    LIBS += $(shell pkg-config --libs x11)
  else
    CFLAGS += -DNYA_HAVE_X11
    LIBS += -lX11
  endif
endif

# Every src/*.c except main.c and the Windows platform file, plus src/modules/*.c and src/help/*.c.
LIB_SRC = $(filter-out src/main.c src/platform_win.c,$(wildcard src/*.c)) $(wildcard src/modules/*.c) $(wildcard src/help/*.c)
# The library is compiled once into $(BUILD)/obj and linked into nyathon and every unit program
# (each object depends on every header: a header change rebuilds them all).
LIB_OBJ = $(patsubst %.c,$(BUILD)/obj/%.o,$(LIB_SRC))
HEADERS = $(wildcard src/*.h) $(wildcard src/modules/*.h)
UNIT_SRC = $(wildcard tests/unit/test_*.c)
UNIT_BIN = $(patsubst tests/unit/%.c,$(BUILD)/%,$(UNIT_SRC))

PREFIX ?= /usr/local

.PHONY: all prof test vscode-test clean install uninstall fuzz-check fuzz-lib fuzz-libs

all: $(BUILD)/nyathon $(BUILD)/runner

$(BUILD):
	mkdir -p $(BUILD)

prof:
	$(MAKE) PROF=1 build-prof/nyathon

# The compiler and flags of the last build: when they change (CC=clang, NYA_X11=0, ...) this file
# changes and everything below is rebuilt, so objects built with other flags are never mixed in.
FLAGS_STAMP = $(BUILD)/flags.txt
$(FLAGS_STAMP): FORCE | $(BUILD)
	@printf '%s\n' '$(CC) $(CFLAGS) $(LDFLAGS) $(LIBS)' | cmp -s - $@ || printf '%s\n' '$(CC) $(CFLAGS) $(LDFLAGS) $(LIBS)' > $@

FORCE:

$(BUILD)/obj/%.o: %.c $(HEADERS) $(FLAGS_STAMP)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/nyathon: src/main.c $(LIB_OBJ) $(HEADERS) $(FLAGS_STAMP) | $(BUILD)
	$(CC) $(CFLAGS) src/main.c $(LIB_OBJ) -o $@ $(LDFLAGS) $(LIBS)

$(BUILD)/runner: tests/runner.c tests/runner_util.c tests/runner_docs.c tests/runner_util.h $(FLAGS_STAMP) | $(BUILD)
	$(CC) $(CFLAGS) tests/runner.c tests/runner_util.c tests/runner_docs.c -o $@ $(LDFLAGS)

$(BUILD)/test_%: tests/unit/test_%.c $(LIB_OBJ) $(HEADERS) tests/unit/unit.h $(FLAGS_STAMP) | $(BUILD)
	$(CC) $(CFLAGS) $< $(LIB_OBJ) -o $@ $(LDFLAGS) $(LIBS)

$(BUILD)/run_one: tools/fuzz/run_one.c tools/fuzz/fuzz_core.c tools/fuzz/fuzz_core.h $(LIB_OBJ) $(HEADERS) $(FLAGS_STAMP) | $(BUILD)
	$(CC) $(CFLAGS) tools/fuzz/run_one.c tools/fuzz/fuzz_core.c $(LIB_OBJ) -o $@ $(LDFLAGS) $(LIBS)

$(BUILD)/fuzz_diff_selftest: tools/fuzz/fuzz_diff.c tools/fuzz/fuzz_core.c tools/fuzz/fuzz_core.h $(LIB_OBJ) $(HEADERS) $(FLAGS_STAMP) | $(BUILD)
	$(CC) $(CFLAGS) -DFUZZ_DIFF_SELFTEST tools/fuzz/fuzz_diff.c tools/fuzz/fuzz_core.c $(LIB_OBJ) -o $@ $(LDFLAGS) $(LIBS)

fuzz-check:
	$(MAKE) FUZZ=1 build-fuzz/run_one build-fuzz/fuzz_diff_selftest
	sh tools/fuzz/sandbox_test.sh build-fuzz/run_one
	./build-fuzz/fuzz_diff_selftest </dev/null

# For tools/fuzz/build.sh (libFuzzer targets): the library objects (built with BUILD=... FUZZ_COV=...) and the link libraries.
fuzz-lib: $(LIB_OBJ)

fuzz-libs:
	@echo $(LIBS)

test: all $(UNIT_BIN)
ifneq ($(NYA_X11_ON),1)
	@echo "gui: built without X11 (NYA_X11=$(NYA_X11)): the gui unit checks, goldens and help examples are skipped"
endif
	@for t in $(UNIT_BIN); do ./$$t || exit 1; done
	$(if $(filter 1,$(NYA_X11_ON)),,NYA_TEST_NO_GUI=1 )./$(BUILD)/runner $(BUILD)/nyathon tests/cases
	@# Runner self-check: platform skip markers (checked-in markers name Windows; flip them here).
	@mkdir -p $(BUILD)/runner_test && cp -r tests/runner_test/. $(BUILD)/runner_test/
	@printf ' posix \r\n' > $(BUILD)/runner_test/area/runs_here.only
	@printf 'windows\n' > $(BUILD)/runner_test/area/other.only
	@out=$$(./$(BUILD)/runner $(BUILD)/nyathon $(BUILD)/runner_test --engines tree); code=$$?; \
	if [ $$code -eq 1 ] && printf '%s\n' "$$out" | grep -qx '2 passed, 1 failed, 0 pending, 1 skipped' \
	   && printf '%s\n' "$$out" | grep -q '^BAD-ONLY area/bad'; then echo "runner self-check: ok"; \
	else echo "runner self-check: FAILED"; printf '%s\n' "$$out"; exit 1; fi
	@# Docs self-check: 5 fixture files pass, 8 fail once each (13 passed, 8 failed), nothing written outside temp folders.
	@out=$$(./$(BUILD)/runner $(BUILD)/nyathon --docs tests/runner_docs_test --engines tree); code=$$?; ok=1; \
	[ $$code -eq 1 ] || ok=0; \
	printf '%s\n' "$$out" | grep -qx 'docs: 13 passed, 8 failed, 0 skipped' || ok=0; \
	if printf '%s\n' "$$out" | grep -q '^reference:'; then ok=0; fi; \
	for f in bad_tag orphan_output wrong_output hang tag_typo_output indented_fence tilde_fence capital_tag; do \
		[ "$$(printf '%s\n' "$$out" | grep -c "^FAIL [^ ]*/$$f\.md:[0-9]* ")" -eq 1 ] || ok=0; done; \
	for f in ok crlf utf8 writes_file nicode; do \
		if printf '%s\n' "$$out" | grep -q "^FAIL [^ ]*$$f\.md"; then ok=0; fi; done; \
	if [ -e made.txt ] || [ -e tests/runner_docs_test/made.txt ] || [ -e $(BUILD)/made.txt ]; then ok=0; fi; \
	if [ $$ok -eq 1 ]; then echo "docs self-check: ok"; \
	else echo "docs self-check: FAILED"; printf '%s\n' "$$out"; exit 1; fi
	@# The real docs: every Markdown block under docs/ runs and docs/reference/library equals --help-markdown.
	$(if $(filter 1,$(NYA_X11_ON)),,NYA_TEST_NO_GUI=1 )./$(BUILD)/runner $(BUILD)/nyathon --docs docs docs/reference/library
	$(MAKE) vscode-test

# VS Code extension tests (needs node; the .ps1 package test runs on Windows only).
vscode-test:
	@if command -v node >/dev/null 2>&1; then node --test "vscode-nyathon/test/*.test.js"; \
	else echo "vscode tests: SKIPPED (node not found)"; fi

clean:
	rm -rf $(BUILD)

install: $(BUILD)/nyathon
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/lib/nyathon
	install -m 755 $(BUILD)/nyathon $(DESTDIR)$(PREFIX)/bin/nyathon

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/nyathon
	[ ! -d $(DESTDIR)$(PREFIX)/lib/nyathon ] || rmdir $(DESTDIR)$(PREFIX)/lib/nyathon 2>/dev/null || true
