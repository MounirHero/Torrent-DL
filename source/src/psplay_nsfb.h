/* PS Play <-> NetSurf framebuffer surface (psplay_surface.c) */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "libnsfb.h"
#include "libnsfb_event.h"
#ifdef __cplusplus
extern "C" {
#endif
/* queue an input event for NetSurf (any thread) */
void psplay_fb_push_event(const nsfb_event_t *ev);
/* the page buffer (ABGR8888 = bytes R,G,B,A) and, when something changed since the last call, the changed box;
   returns 1 when *dirty is valid */
int psplay_fb_take_frame(uint8_t **ptr, int *w, int *h, int *stride, nsfb_bbox_t *dirty, unsigned *seq);
#ifdef __cplusplus
}
#endif
