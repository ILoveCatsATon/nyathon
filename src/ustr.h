/* UTF-8 and float-formatting helpers. */
#ifndef NYA_USTR_H
#define NYA_USTR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "buf.h"
#include "value.h"

/* Number of code points in s[0..len). Each byte that is not part of a valid
 * UTF-8 sequence counts as one code point. *ascii (if non-NULL) is set true
 * only when every byte is < 0x80. */
size_t utf8_count(const char *s, size_t len, bool *ascii);

/* Byte offset of code point cp_index (same invalid-byte rule as utf8_count).
 * O(1) when ascii. Returns len when cp_index >= the code point count. */
size_t utf8_offset(const char *s, size_t len, bool ascii, size_t cp_index);

/* Encode cp as UTF-8 into out; returns the byte count (1-4), or 0 for a
 * surrogate or a value above U+10FFFF (nothing written). Not NUL-terminated. */
int utf8_encode(uint32_t cp, char out[4]);

/* True if s[0..len) is well-formed UTF-8 (no overlongs, surrogates, or
 * values above U+10FFFF). */
bool utf8_valid(const char *s, size_t len);

/* Shortest round-trip float text: "0.1", "3.0", "1e+100", "-0.0", "inf",
 * "-inf", "nan". Always NUL-terminates buf (n >= 1); truncates if too small.
 * 32 bytes is always enough. Assumes the C locale (LC_NUMERIC is never changed; the X11 gui
 * backend sets only LC_CTYPE, briefly, while its input method opens). */
void format_float_repr(double d, char *buf, size_t n);


/* Formats v per a format spec `[[fill]align][sign][0][width][,][.precision][type]`
 * (align < > ^, type d f e % x b s). Appends to out. A bad spec raises
 * ValueError "Bad format spec '<spec>' for <type>." and returns false. */
bool format_spec(Interp *I, Value v, const char *spec, int len, Buf *out);

#endif
