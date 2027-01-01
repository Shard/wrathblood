// What C tells pads.blood. All of it belongs to the program's first thread.
#ifndef PD_H
#define PD_H
#include <stddef.h>
#include <stdint.h>

// `kind`, and what the rest means then:
//   CAME     a pad is there: `number` is its style
//   GONE     it isn't any more
//   BUTTON   `number` is which, `x` how far it is pressed, 0 to 1
//   STICK    `number` 0 left, 1 right; `x` to the right and `y` up, -1 to 1
//   STRANGE  one came whose buttons nobody knows; `pad` is 0
enum { PD_CAME = 1, PD_GONE, PD_BUTTON, PD_STICK, PD_STRANGE };
typedef struct { uint32_t kind, pad, number; float x, y; } PdEvent;

// The styles: what stands on the buttons.
enum { PD_LETTERS = 0, PD_SHAPES = 1, PD_SWAPPED = 2 };

// The buttons, in the order of pads.blood's `BUTTONS`.
enum {
    PD_UP = 0, PD_RIGHT, PD_DOWN, PD_LEFT, PD_1, PD_2, PD_3, PD_4, PD_5, PD_6, PD_LSTICK, PD_RSTICK, PD_LSHOULDER, PD_RSHOULDER,
    PD_LTRIGGER, PD_RTRIGGER, PD_PADDLE1 = 24, PD_PADDLE2, PD_PADDLE3, PD_PADDLE4, PD_FORWARD, PD_BACK, PD_SYSTEM, PD_SOCIAL
};
#endif
