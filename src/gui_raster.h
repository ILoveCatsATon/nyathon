/* Software rasterizer for the gui module.
 * Pixels are 0x00RRGGBB in a row-major buffer, top row first. Everything is
 * clipped to the buffer and the work is proportional to the clipped area.
 * Pure C, malloc only: no dependency on the interpreter. */
#ifndef NYA_GUI_RASTER_H
#define NYA_GUI_RASTER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Canvas {
    int w, h;
    uint32_t *px;
} Canvas;

/* false = out of memory or a non-positive size; c is then left empty. */
bool canvas_init(Canvas *c, int w, int h, uint32_t fill);
void canvas_free(Canvas *c);
void canvas_clear(Canvas *c, uint32_t col);
/* Columns x..x+w-1, rows y..y+h-1; nothing when w or h <= 0. */
void canvas_rect(Canvas *c, int x, int y, int w, int h, uint32_t col, bool fill);
/* Fill = dx^2+dy^2 <= r^2; outline additionally needs > (r-1)^2. */
void canvas_circle(Canvas *c, int cx, int cy, int r, uint32_t col, bool fill);
/* Bresenham with both ends; thick (clamped to 1-100) stamps a t x t
 * square at each point, starting at -(t-1)/2. */
void canvas_line(Canvas *c, int x1, int y1, int x2, int y2, uint32_t col, int thick);
/* Scale = max(1, round(size / 8)); (x, y) is the top-left corner; every
 * character advances 8 * scale; characters outside 32-126 (and each invalid
 * UTF-8 byte) draw as the hollow box. */
void canvas_text(Canvas *c, int x, int y, const char *utf8, size_t len, uint32_t col, int size);
/* 8 * scale * number of code points. */
int canvas_text_width(const char *utf8, size_t len, int size);
/* The caller checks bounds. */
uint32_t canvas_get(const Canvas *c, int x, int y);
/* Case-insensitive colour names. */
bool color_by_name(const char *name, size_t len, uint32_t *out);
/* The accepted names in table order (for Did-you-mean). */
const char *const *color_names(int *count);

/* gui_font.c: [code - 32][row], bit 7 = leftmost column; [95] = hollow box. */
extern const uint8_t gui_font[96][8];

#endif
