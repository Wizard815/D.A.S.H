// What the watch face shows. Stored as JSON so the DASH phone app can edit it (docs/face.md).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum { FACE_DARK, FACE_WHITE, FACE_DIAL, FACE_STYLES } face_style_t;

typedef struct {
    face_style_t style;
    bool seconds;
    bool art;
} face_config_t;

#define FACE_CONFIG_MAX 240   // one DASH frame

face_config_t face_config_default(void);
// Applies the fields present in json on top of *cfg. Returns false, leaving *cfg alone,
// if json is not an object, is too long, or a known field has the wrong type or value.
bool face_config_apply(face_config_t *cfg, const char *json);
// Writes cfg as JSON. Returns false if it does not fit.
bool face_config_write(const face_config_t *cfg, char *out, size_t len);

#ifdef __cplusplus
}
#endif
