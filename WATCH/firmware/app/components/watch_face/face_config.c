#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "face_config.h"

static const char *const STYLES[FACE_STYLES] = {"dark", "white", "dial"};

face_config_t face_config_default(void) { return (face_config_t){FACE_DARK, true, true}; }

static bool read_bool(const cJSON *root, const char *key, bool *out) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!item) return true;
    if (!cJSON_IsBool(item)) return false;
    *out = cJSON_IsTrue(item);
    return true;
}

bool face_config_apply(face_config_t *cfg, const char *json) {
    if (!cfg || !json || strlen(json) > FACE_CONFIG_MAX) return false;
    cJSON *root = cJSON_Parse(json);
    face_config_t next = *cfg;
    bool ok = cJSON_IsObject(root);
    const cJSON *style = ok ? cJSON_GetObjectItemCaseSensitive(root, "style") : NULL;
    if (style) {
        ok = false;
        for (int i = 0; cJSON_IsString(style) && i < FACE_STYLES; i++) {
            if (strcmp(style->valuestring, STYLES[i]) == 0) { next.style = (face_style_t)i; ok = true; }
        }
    }
    ok = ok && read_bool(root, "seconds", &next.seconds) && read_bool(root, "art", &next.art);
    cJSON_Delete(root);
    if (ok) *cfg = next;
    return ok;
}

bool face_config_write(const face_config_t *cfg, char *out, size_t len) {
    int n = snprintf(out, len, "{\"style\":\"%s\",\"seconds\":%s,\"art\":%s}",
                     STYLES[cfg->style], cfg->seconds ? "true" : "false", cfg->art ? "true" : "false");
    return n > 0 && (size_t)n < len;
}
