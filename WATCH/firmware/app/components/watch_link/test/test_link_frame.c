// Host test: see WATCH/README.md
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "link_frame.h"

int main(void) {
    link_frame_t f;
    assert(link_parse("{\"m\":\"phone\",\"t\":\"time\",\"ts\":1798500000,\"off\":-300}", &f));
    assert(f.type == LINK_TIME && f.ts == 1798500000 && f.offset_min == -300);
    assert(link_parse("{\"m\":\"phone\",\"t\":\"face\",\"style\":\"dial\"}", &f) && f.type == LINK_FACE);
    assert(link_parse("{\"m\":\"phone\",\"t\":\"call\",\"state\":\"ring\",\"who\":\"Mom\"}", &f));
    assert(f.type == LINK_CALL && f.call == CALL_RING && strcmp(f.who, "Mom") == 0);
    assert(link_parse("{\"m\":\"phone\",\"t\":\"call\",\"state\":\"end\"}", &f) && f.call == CALL_END && f.who[0] == 0);
    assert(link_parse("{\"m\":\"phone\",\"t\":\"msg\",\"from\":\"Alex\",\"text\":\"hi\"}", &f));
    assert(f.type == LINK_MSG && strcmp(f.text, "hi") == 0);
    const char *bad[] = {"", "x", "[]", "{}", "{\"m\":\"atlas\",\"t\":\"msg\",\"from\":\"a\",\"text\":\"b\"}",
        "{\"m\":\"phone\",\"t\":\"time\",\"ts\":1,\"off\":0}", "{\"m\":\"phone\",\"t\":\"time\",\"ts\":1798500000,\"off\":9999}",
        "{\"m\":\"phone\",\"t\":\"call\",\"state\":\"maybe\"}", "{\"m\":\"phone\",\"t\":\"msg\",\"from\":1,\"text\":\"b\"}"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) assert(!link_parse(bad[i], &f) && f.type == LINK_BAD);
    // a long name is cut without splitting a two-byte letter
    char frame[LINK_FRAME_MAX + 1], name[81] = "";
    for (int i = 0; i < 40; i++) strcat(name, "é");
    snprintf(frame, sizeof(frame), "{\"m\":\"phone\",\"t\":\"call\",\"state\":\"ring\",\"who\":\"%s\"}", name);
    assert(link_parse(frame, &f) && strlen(f.who) == 62);
    puts("link_frame ok");
    return 0;
}
