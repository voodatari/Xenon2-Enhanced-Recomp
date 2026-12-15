/* GODS padmap, with labels supplied by the Amiga host. */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum PadControl {
    XB_LB,
    XB_RB,
    PB_LT,
    PB_RT,
    XB_BACK,
    XB_START,
    XB_Y,
    XB_B,
    XB_A,
    XB_X,
    XB_L3,
    XB_R3,
    XB_DPAD,
    PAD_COUNT
};
typedef struct {
    const char *title, *description;
    int dim;
} PadLabel;
uint8_t* padmap_render(int* w, int* h, const PadLabel labels[PAD_COUNT]);
#ifdef __cplusplus
}
#endif
