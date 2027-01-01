// Where nobody reads pads yet. Linux has no window either (gfx/native/window_none.c); once it has one, a file with these
// functions over evdev is all that is missing here.
#ifndef __APPLE__
#include "pd.h"

int32_t pd_open(void) { return 0; }
void pd_close(void) {}
int32_t pd_next(PdEvent *e) { (void)e; return 0; }
size_t pd_name(uint32_t pad, uint8_t *out, size_t cap) { (void)pad; (void)out; (void)cap; return 0; }
int32_t pd_power(uint32_t pad) { (void)pad; return -1; }
int32_t pd_rumble(uint32_t pad, uint32_t motor, float strength) { (void)pad; (void)motor; (void)strength; return 0; }
void pd_calm(uint32_t pad) { (void)pad; }
int32_t pd_light(uint32_t pad, float r, float g, float b) { (void)pad; (void)r; (void)g; (void)b; return 0; }
int32_t pd_rehearse(uint32_t what, uint32_t number, float x, float y) { (void)what; (void)number; (void)x; (void)y; return 0; }
#endif
