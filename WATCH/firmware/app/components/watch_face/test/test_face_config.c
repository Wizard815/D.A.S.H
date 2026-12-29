// Host test: see WATCH/README.md
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "face_config.h"

int main(void) {
    face_config_t c = face_config_default();
    assert(c.style == FACE_DARK && c.seconds && c.art);
    assert(face_config_apply(&c, "{\"style\":\"dial\",\"art\":false}"));
    assert(c.style == FACE_DIAL && c.seconds && !c.art);
    assert(face_config_apply(&c, "{\"later\":1}") && c.style == FACE_DIAL);
    const char *bad[] = {"", "[1]", "nope", "{\"style\":\"pink\"}", "{\"style\":2}", "{\"style\":\"white\",\"seconds\":1}"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        assert(!face_config_apply(&c, bad[i]));
        assert(c.style == FACE_DIAL && c.seconds && !c.art);
    }
    char big[FACE_CONFIG_MAX + 2];
    memset(big, ' ', sizeof(big) - 1); big[0] = '{'; big[sizeof(big) - 2] = '}'; big[sizeof(big) - 1] = 0;
    assert(!face_config_apply(&c, big));
    char out[FACE_CONFIG_MAX + 1], tiny[8];
    assert(face_config_write(&c, out, sizeof(out)) && !face_config_write(&c, tiny, sizeof(tiny)));
    face_config_t back = face_config_default();
    assert(face_config_apply(&back, out) && back.style == FACE_DIAL && back.seconds && !back.art);
    puts("face_config ok");
    return 0;
}
