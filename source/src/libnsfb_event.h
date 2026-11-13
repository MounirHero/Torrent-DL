/* PS5 - NetSurf framebuffer event types (completed for the Northstar bridge).
 * The real libnsfb header isn't shipped; these match the libnsfb event ABI the bridge consumes. */
#pragma once
#include "libnsfb.h"

enum nsfb_event_type_e {
    NSFB_EVENT_NONE = 0,
    NSFB_EVENT_CONTROL,
    NSFB_EVENT_KEY_DOWN,
    NSFB_EVENT_KEY_UP,
    NSFB_EVENT_MOVE_ABSOLUTE,
    NSFB_EVENT_MOVE_RELATIVE,
    NSFB_EVENT_RESIZE
};

enum nsfb_key_code_e {
    NSFB_KEY_NONE = 0,
    NSFB_KEY_MOUSE_1 = 1, NSFB_KEY_MOUSE_2, NSFB_KEY_MOUSE_3, NSFB_KEY_MOUSE_4, NSFB_KEY_MOUSE_5
};

typedef struct nsfb_event_s {
    enum nsfb_event_type_e type;
    union {
        enum nsfb_key_code_e keycode;
        struct { int x, y; } vector;
        struct { int w, h; } resize;
    } value;
} nsfb_event_t;
