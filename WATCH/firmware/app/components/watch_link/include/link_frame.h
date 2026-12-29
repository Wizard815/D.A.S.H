// The frames the phone sends (docs/link.md). Parsing only, so it runs on a computer too.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define LINK_FRAME_MAX 240

typedef enum { LINK_BAD, LINK_TIME, LINK_FACE, LINK_CALL, LINK_MSG } link_type_t;
typedef enum { CALL_RING, CALL_ACTIVE, CALL_END } call_state_t;

typedef struct {
    link_type_t type;
    int64_t ts;                  // time: unix seconds
    int offset_min;              // time: minutes east of UTC
    call_state_t call;
    char who[64];                // call: caller; msg: sender
    char text[200];              // msg
} link_frame_t;

// frame must be NUL-terminated. Returns false and sets type LINK_BAD for anything malformed.
bool link_parse(const char *frame, link_frame_t *out);

#ifdef __cplusplus
}
#endif
