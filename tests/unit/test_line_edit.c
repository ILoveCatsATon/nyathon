/* The pure line editor: editing keys, history, key decoding. */
#define _POSIX_C_SOURCE 200809L /* setenv, mkdtemp (the history mode checks) */
#include "unit.h"

#include <stdlib.h>
#include <string.h>

#include "line_edit.h"

static void typ(LineEdit *e, const char *s) {
    for (size_t i = 0; s[i];) {
        size_t n = 1;
        unsigned char c = (unsigned char)s[i];
        if (c >= 0xF0) n = 4;
        else if (c >= 0xE0) n = 3;
        else if (c >= 0xC0) n = 2;
        le_feed(e, LE_KEY_CHAR, s + i, n);
        i += n;
    }
}

static void keys(LineEdit *e, LeKey k, int times) {
    for (int i = 0; i < times; i++) le_feed(e, k, NULL, 0);
}

#ifndef _WIN32
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include "platform.h"

/* The history file is private (spec goal 8, Review Focus 5): 0600 on creation, tightened on rewrite,
 * and a silent no-op without HOME. HOME points at a fresh temp folder and is restored afterwards. */
static void history_mode_tests(void) {
    char *old_home = getenv("HOME") ? strdup(getenv("HOME")) : NULL;
    const char *tmpbase = getenv("TMPDIR") && getenv("TMPDIR")[0] ? getenv("TMPDIR") : "/tmp";
    char dir[512];
    snprintf(dir, sizeof dir, "%s/nya_hist_test.XXXXXX", tmpbase);
    if (!mkdtemp(dir)) {
        CHECK(0 && "mkdtemp");
        free(old_home);
        return;
    }
    char file[600];
    snprintf(file, sizeof file, "%s/.nyathon_history", dir);
    struct stat st;

    setenv("HOME", dir, 1);
    plat_history_add("1 + 1", 5);
    CHECK(stat(file, &st) == 0);
    CHECK_INT(st.st_mode & 0777, 0600);

    /* a loose file from an older run is tightened by the next save */
    CHECK(chmod(file, 0644) == 0);
    CHECK(stat(file, &st) == 0 && (st.st_mode & 0777) == 0644);
    plat_history_add("2 + 2", 5);
    CHECK(stat(file, &st) == 0);
    CHECK_INT(st.st_mode & 0777, 0600);

    /* a history file that is a symbolic link is refused, not followed: the link target stays as it
     * was and one clear message goes to stderr (both in our own temp folder) */
    CHECK(unlink(file) == 0);
    char target[600], errfile[600];
    snprintf(target, sizeof target, "%s/target.txt", dir);
    snprintf(errfile, sizeof errfile, "%s/stderr.txt", dir);
    FILE *tf = fopen(target, "wb");
    CHECK(tf != NULL);
    if (tf) {
        fputs("KEEP ME\n", tf);
        fclose(tf);
    }
    CHECK(symlink(target, file) == 0);
    fflush(stderr);
    int saved_err = dup(2);
    int efd = open(errfile, O_CREAT | O_WRONLY | O_TRUNC, 0600);
    CHECK(efd >= 0 && saved_err >= 0);
    if (efd >= 0 && saved_err >= 0) {
        dup2(efd, 2);
        plat_history_add("5 + 5", 5);
        plat_history_add("6 + 6", 5); /* the refusal is said once, not at every input */
        fflush(stderr);
        dup2(saved_err, 2);
    }
    if (efd >= 0) close(efd);
    if (saved_err >= 0) close(saved_err);
    char text[256] = "";
    FILE *rf = fopen(target, "rb");
    if (rf) {
        size_t got = fread(text, 1, sizeof text - 1, rf);
        text[got] = 0;
        fclose(rf);
    }
    CHECK_STR(text, "KEEP ME\n");
    char msg[512] = "";
    rf = fopen(errfile, "rb");
    if (rf) {
        size_t got = fread(msg, 1, sizeof msg - 1, rf);
        msg[got] = 0;
        fclose(rf);
    }
    CHECK(strstr(msg, "symbolic link") != NULL);
    CHECK(strstr(msg, ".nyathon_history") != NULL);
    CHECK(strstr(msg, "history file") != NULL);
    char *second = strstr(msg, "symbolic link");
    CHECK(second && strstr(second + 1, "symbolic link") == NULL);
    unlink(file);
    unlink(target);
    unlink(errfile);

    /* HOME unset or empty: nothing is written anywhere */
    plat_history_add("7 + 7", 5); /* a fresh file again: the refusal does not stick to HOME */
    CHECK(unlink(file) == 0);
    unsetenv("HOME");
    plat_history_add("3 + 3", 5);
    setenv("HOME", "", 1);
    plat_history_add("4 + 4", 5);
    CHECK(stat(file, &st) != 0);

    if (old_home) setenv("HOME", old_home, 1);
    else unsetenv("HOME");
    free(old_home);
    rmdir(dir);
}
#endif

static void run_tests(void) {
    LineEdit e;

    le_init(&e, NULL, 0);
    typ(&e, "abc");
    keys(&e, LE_LEFT, 2);
    typ(&e, "X");
    CHECK_STR(e.buf, "aXbc");
    CHECK_INT((int)e.cursor, 2);
    le_free(&e);

    le_init(&e, NULL, 0);
    typ(&e, "h\xC3\xA9llo");
    CHECK_INT((int)e.len, 6);
    keys(&e, LE_END, 1);
    keys(&e, LE_BACKSPACE, 4);
    CHECK_STR(e.buf, "h");
    CHECK_INT((int)e.cursor, 1);
    /* the cursor steps over the 2-byte e-acute as one character */
    typ(&e, "\xC3\xA9");
    keys(&e, LE_LEFT, 1);
    CHECK_INT((int)e.cursor, 1);
    keys(&e, LE_RIGHT, 1);
    CHECK_INT((int)e.cursor, 3);
    keys(&e, LE_LEFT, 1);
    keys(&e, LE_DELETE, 1);
    CHECK_STR(e.buf, "h");
    le_free(&e);

    le_init(&e, NULL, 0);
    typ(&e, "ab");
    keys(&e, LE_HOME, 1);
    keys(&e, LE_DELETE, 1);
    CHECK_STR(e.buf, "b");
    le_free(&e);

    le_init(&e, NULL, 0);
    typ(&e, "abc");
    keys(&e, LE_LEFT, 2);
    keys(&e, LE_KILL_LINE, 1);
    CHECK_STR(e.buf, "bc");
    CHECK_INT((int)e.cursor, 0);
    le_free(&e);

    le_init(&e, NULL, 0);
    typ(&e, "abc");
    keys(&e, LE_LEFT, 2);
    keys(&e, LE_KILL_END, 1);
    CHECK_STR(e.buf, "a");
    le_free(&e);

    le_init(&e, NULL, 0);
    typ(&e, "foo bar ");
    keys(&e, LE_KILL_WORD, 1);
    CHECK_STR(e.buf, "foo ");
    le_free(&e);

    {
        char *h[] = {"one", "two"};
        le_init(&e, h, 2);
        typ(&e, "new");
        keys(&e, LE_UP, 1);
        CHECK_STR(e.buf, "two");
        CHECK_INT((int)e.cursor, 3);
        keys(&e, LE_UP, 1);
        CHECK_STR(e.buf, "one");
        keys(&e, LE_UP, 1);
        CHECK_STR(e.buf, "one");
        keys(&e, LE_DOWN, 1);
        CHECK_STR(e.buf, "two");
        keys(&e, LE_DOWN, 1);
        CHECK_STR(e.buf, "new");
        keys(&e, LE_DOWN, 1);
        CHECK_STR(e.buf, "new");
        le_free(&e);
    }

    le_init(&e, NULL, 0);
    typ(&e, "x");
    CHECK_INT(le_feed(&e, LE_ENTER, NULL, 0), LE_DONE);
    le_free(&e);

    le_init(&e, NULL, 0);
    CHECK_INT(le_feed(&e, LE_EOF, NULL, 0), LE_END_OF_INPUT);
    typ(&e, "ab");
    keys(&e, LE_HOME, 1);
    CHECK_INT(le_feed(&e, LE_EOF, NULL, 0), LE_CONTINUE); /* ^D on text acts like Delete */
    CHECK_STR(e.buf, "b");
    CHECK_INT(le_feed(&e, LE_CANCEL, NULL, 0), LE_CANCELLED);
    le_free(&e);


    {
        /* escaping a multi-line history entry */
        size_t n;
        const char bs[] = "\x5c";
        char *s = le_hist_escape("a\nb\x5c" "c", 5, &n);
        CHECK_STR(s, "a\x5c" "nb\x5c\x5c" "c");
        CHECK_INT((int)n, 7);
        char *u = le_hist_unescape(s, n, &n);
        CHECK_STR(u, "a\nb\x5c" "c");
        CHECK_INT((int)n, 5);
        free(s);
        free(u);
        u = le_hist_unescape("x\x5c" "ny", 4, &n); /* the two characters backslash-n are a newline */
        CHECK_STR(u, "x\ny");
        CHECK_INT(bs[0], 92);
        free(u);
    }

    {
        /* a pasted chunk: only the bytes of the first line are consumed, the rest stays pending */
        const unsigned char chunk[] = "ab\rcd\r";
        LeResult r;
        le_init(&e, NULL, 0);
        size_t used = le_feed_bytes(&e, chunk, 6, &r);
        CHECK_INT((int)used, 3);
        CHECK_INT(r, LE_DONE);
        CHECK_STR(e.buf, "ab");
        le_free(&e);
        le_init(&e, NULL, 0);
        used = le_feed_bytes(&e, chunk + 3, 3, &r);
        CHECK_INT((int)used, 3);
        CHECK_INT(r, LE_DONE);
        CHECK_STR(e.buf, "cd");
        le_free(&e);
        /* an incomplete key at the end is left unconsumed */
        le_init(&e, NULL, 0);
        used = le_feed_bytes(&e, (const unsigned char *)"x\xC3", 2, &r);
        CHECK_INT((int)used, 1);
        CHECK_INT(r, LE_CONTINUE);
        CHECK_STR(e.buf, "x");
        le_free(&e);
        /* Tab inserts a real tab character (tabs are legal indentation) */
        le_init(&e, NULL, 0);
        used = le_feed_bytes(&e, (const unsigned char *)"\tx", 2, &r);
        CHECK_INT((int)used, 2);
        CHECK_INT(r, LE_CONTINUE);
        CHECK_STR(e.buf, "\tx");
        le_free(&e);
        /* ^C stops the feed: the typeahead after it stays unconsumed, so the caller can drop it */
        le_init(&e, NULL, 0);
        used = le_feed_bytes(&e, (const unsigned char *)"ab\x03" "cd\r", 6, &r);
        CHECK_INT((int)used, 3);
        CHECK_INT(r, LE_CANCELLED);
        le_free(&e);
    }
    {
        LeKey k;
        size_t used;
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1b[A", 3, &k, &used), 1);
        CHECK_INT(k, LE_UP);
        CHECK_INT((int)used, 3);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1b[B", 3, &k, &used), 1);
        CHECK_INT(k, LE_DOWN);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1b[C", 3, &k, &used), 1);
        CHECK_INT(k, LE_RIGHT);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1b[D", 3, &k, &used), 1);
        CHECK_INT(k, LE_LEFT);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1b[H", 3, &k, &used), 1);
        CHECK_INT(k, LE_HOME);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1b[1~", 4, &k, &used), 1);
        CHECK_INT(k, LE_HOME);
        CHECK_INT((int)used, 4);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1b[F", 3, &k, &used), 1);
        CHECK_INT(k, LE_END);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1b[4~", 4, &k, &used), 1);
        CHECK_INT(k, LE_END);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1b[3~", 4, &k, &used), 1);
        CHECK_INT(k, LE_DELETE);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1bOH", 3, &k, &used), 1);
        CHECK_INT(k, LE_HOME);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x01", 1, &k, &used), 1);
        CHECK_INT(k, LE_HOME);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x05", 1, &k, &used), 1);
        CHECK_INT(k, LE_END);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x7f", 1, &k, &used), 1);
        CHECK_INT(k, LE_BACKSPACE);
        CHECK_INT(le_decode_keys((const unsigned char *)"\r", 1, &k, &used), 1);
        CHECK_INT(k, LE_ENTER);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x03", 1, &k, &used), 1);
        CHECK_INT(k, LE_CANCEL);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x04", 1, &k, &used), 1);
        CHECK_INT(k, LE_EOF);
        CHECK_INT(le_decode_keys((const unsigned char *)"\xC3\xA9", 2, &k, &used), 1);
        CHECK_INT(k, LE_KEY_CHAR);
        CHECK_INT((int)used, 2);
        CHECK_INT(le_decode_keys((const unsigned char *)"\xC3", 1, &k, &used), 0); /* incomplete */
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1b[", 2, &k, &used), 0);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1b", 1, &k, &used), 0);
        CHECK_INT(le_decode_keys((const unsigned char *)"\x1b[9Z", 4, &k, &used), 1); /* unknown: eaten */
        CHECK_INT(k, LE_IGNORE);
        CHECK_INT((int)used, 4);
    }
#ifndef _WIN32
    history_mode_tests();
#endif
}

UNIT_MAIN()
