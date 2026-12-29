#include <string.h>
#include "cJSON.h"
#include "link_frame.h"

// Copies a string field, cutting on a UTF-8 character boundary.
static bool text_field(const cJSON *root, const char *key, char *out, size_t len) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsString(item)) return false;
    size_t n = strlen(item->valuestring);
    if (n >= len) {
        n = len - 1;
        while (n > 0 && ((unsigned char)item->valuestring[n] & 0xC0) == 0x80) n--;
    }
    memcpy(out, item->valuestring, n);
    out[n] = 0;
    return true;
}

static bool number_field(const cJSON *root, const char *key, double min, double max, double *out) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsNumber(item) || item->valuedouble < min || item->valuedouble > max) return false;
    *out = item->valuedouble;
    return true;
}

bool link_parse(const char *frame, link_frame_t *out) {
    memset(out, 0, sizeof(*out));
    if (!frame || strlen(frame) > LINK_FRAME_MAX) return false;
    cJSON *root = cJSON_Parse(frame);
    char mod[8] = "", type[8] = "", state[8] = "";
    link_type_t result = LINK_BAD;
    if (cJSON_IsObject(root) && text_field(root, "m", mod, sizeof(mod)) && strcmp(mod, "phone") == 0 &&
        text_field(root, "t", type, sizeof(type))) {
        double ts, off;
        if (strcmp(type, "time") == 0) {
            if (number_field(root, "ts", 1700000000, 4102444800.0, &ts) && number_field(root, "off", -840, 840, &off)) {
                out->ts = (int64_t)ts;
                out->offset_min = (int)off;
                result = LINK_TIME;
            }
        } else if (strcmp(type, "face") == 0) {
            result = LINK_FACE;   // face_config_apply checks the fields
        } else if (strcmp(type, "call") == 0 && text_field(root, "state", state, sizeof(state))) {
            const bool known = strcmp(state, "ring") == 0 || strcmp(state, "active") == 0 || strcmp(state, "end") == 0;
            out->call = strcmp(state, "ring") == 0 ? CALL_RING : strcmp(state, "active") == 0 ? CALL_ACTIVE : CALL_END;
            if (!text_field(root, "who", out->who, sizeof(out->who))) out->who[0] = 0;
            if (known) result = LINK_CALL;
        } else if (strcmp(type, "msg") == 0) {
            if (text_field(root, "from", out->who, sizeof(out->who)) && text_field(root, "text", out->text, sizeof(out->text))) {
                result = LINK_MSG;
            }
        }
    }
    cJSON_Delete(root);
    out->type = result;
    return result != LINK_BAD;
}
