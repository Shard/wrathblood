// Where there is no window yet: everything draws offscreen.
#ifndef __APPLE__
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t kind, key, mods, number; float x, y, dx, dy; } GxEvent;

void *gx_window_layer(uint64_t window) { (void)window; return NULL; }
uint64_t gx_window_open(const uint8_t *title, size_t n, uint32_t w, uint32_t h, int32_t how, uint8_t *why, size_t cap, uint64_t *len) {
    (void)title; (void)n; (void)w; (void)h; (void)how;
    static const char text[] = "there are no windows on this system yet, only pictures and streams: see README.md";
    *len = sizeof text - 1 < cap ? sizeof text - 1 : cap;
    memcpy(why, text, *len);
    return 0;
}
int32_t gx_window_next(uint64_t window, GxEvent *e) { (void)window; (void)e; return 0; }
void gx_window_wait(uint64_t window, double seconds) { (void)window; (void)seconds; }
int32_t gx_window_size(uint64_t window, uint32_t *w, uint32_t *h, float *scale) { (void)window; *w = *h = 0; *scale = 1; return 0; }
void gx_window_resize(uint64_t window, uint32_t w, uint32_t h) { (void)window; (void)w; (void)h; }
void gx_window_mode(uint64_t window, int32_t mode) { (void)window; (void)mode; }
int32_t gx_window_mode_now(uint64_t window) { (void)window; return 0; }
uint32_t gx_window_buffers(uint64_t window) { (void)window; return 0; }
void gx_window_lock(uint64_t window, int32_t locked) { (void)window; (void)locked; }
int32_t gx_window_locked(uint64_t window) { (void)window; return 0; }
void gx_window_grid(uint64_t window, uint32_t w, uint32_t h) { (void)window; (void)w; (void)h; }
size_t gx_window_screen(uint64_t window, uint32_t *out, size_t cap) { (void)window; (void)out; (void)cap; return 0; }
void gx_window_title(uint64_t window, const uint8_t *title, size_t n) { (void)window; (void)title; (void)n; }
void gx_window_cursor(uint64_t window, int32_t shown, int32_t held) { (void)window; (void)shown; (void)held; }
void gx_window_pretend(uint64_t window, const GxEvent *e) { (void)window; (void)e; }
void gx_window_close(uint64_t window) { (void)window; }
void gx_window_typing(uint64_t window, int32_t on, float left, float top, float w, float h) { (void)window; (void)on; (void)left; (void)top; (void)w; (void)h; }
size_t gx_window_composing(uint64_t window, uint8_t *out, size_t cap, uint64_t *from, uint64_t *to) { (void)window; (void)out; (void)cap; *from = *to = 0; return 0; }
size_t gx_window_clipboard(uint64_t window, uint8_t *out, size_t cap) { (void)window; (void)out; (void)cap; return 0; }
void gx_window_set_clipboard(uint64_t window, const uint8_t *text, size_t n) { (void)window; (void)text; (void)n; }
#endif
