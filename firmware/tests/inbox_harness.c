#include <stdio.h>
#include <string.h>

#include "inbox.h"
#include "../main/inbox.c"

static int fail(const char *w)
{
    fprintf(stderr, "FAIL: %s\n", w);
    return 1;
}

int main(void)
{
    inbox_init();
    inbox_reset();
    const char *s1 = "{\"t\": \"snapshot\", \"rev\": 1}", *s2 = "{\"t\": \"snapshot\", \"rev\": 2}",
               *s3 = "{\"t\": \"snapshot\", \"rev\": 3}", *ack = "{\"t\": \"ack\", \"item\": \"x\"}";
    uint8_t bin[4] = {1, 2, 3, 4};
    if (!inbox_post_text(s1, strlen(s1)) || !inbox_post_text(ack, strlen(ack)) || !inbox_post_text(s2, strlen(s2)) ||
        !inbox_post_binary(bin, sizeof bin) || !inbox_post_text(s3, strlen(s3)))
        return fail("post");
    inbox_msg_t m;
    /* pending snapshots collapse into the first snapshot's slot, holding the latest; others keep order */
    if (!inbox_next(&m) || m.kind != INBOX_SNAPSHOT || strcmp((char *)m.data, s3)) return fail("latest snapshot, first slot");
    inbox_free(&m);
    if (!inbox_next(&m) || m.kind != INBOX_TEXT || strcmp((char *)m.data, ack)) return fail("ack");
    inbox_free(&m);
    if (!inbox_next(&m) || m.kind != INBOX_BINARY || m.len != 4 || m.data[3] != 4) return fail("binary");
    inbox_free(&m);
    if (inbox_next(&m)) return fail("empty");
    for (int i = 0; i < INBOX_DEPTH; i++) inbox_post_text(ack, strlen(ack));
    if (inbox_post_text(ack, strlen(ack))) return fail("full queue must drop");
    /* a dropped avatar binary must not let the next binary pair with the old header */
    if (inbox_post_binary(bin, sizeof bin)) return fail("binary dropped when full");
    for (int i = 0; i < INBOX_DEPTH; i++) {
        if (!inbox_next(&m) || m.after_drop) return fail("queued before the drop");
        inbox_free(&m);
    }
    if (!inbox_post_binary(bin, sizeof bin) || !inbox_post_binary(bin, sizeof bin)) return fail("post after drain");
    if (!inbox_next(&m) || !m.after_drop) return fail("first message after a drop is marked");
    inbox_free(&m);
    if (!inbox_next(&m) || m.after_drop) return fail("only the first one");
    inbox_free(&m);
    /* an ack dropped behind avatar binaries made a delivered reply look failed */
    for (int i = 0; i < INBOX_DEPTH; i++) inbox_post_binary(bin, sizeof bin);
    if (!inbox_post_text(ack, strlen(ack))) return fail("control text evicts the oldest binary");
    int texts = 0, bins = 0;
    while (inbox_next(&m)) {
        texts += m.kind == INBOX_TEXT;
        bins += m.kind == INBOX_BINARY;
        inbox_free(&m);
    }
    if (texts != 1 || bins != INBOX_DEPTH - 1) return fail("one binary made room");
    /* evicting only the binary left its header, and a queue of 8
     * orphan headers then dropped a snapshot or an ack */
    const char *hdr = "{\"t\":\"avatar\",\"sha\":\"00000001\"}";
    for (int i = 0; i < INBOX_DEPTH; i++) inbox_post_text(hdr, strlen(hdr));
    if (!inbox_post_text(ack, strlen(ack))) return fail("an ack evicts a media header");
    for (int i = 0; i < INBOX_DEPTH / 2; i++) {
        inbox_post_text(hdr, strlen(hdr));
        inbox_post_binary(bin, sizeof bin);
    }
    inbox_reset();
    for (int i = 0; i < INBOX_DEPTH / 2; i++) {
        inbox_post_text(hdr, strlen(hdr));
        inbox_post_binary(bin, sizeof bin);
    }
    if (!inbox_post_text(ack, strlen(ack))) return fail("full of pairs: room for an ack");
    int media = 0;
    texts = bins = 0;
    while (inbox_next(&m)) {
        media += m.kind == INBOX_MEDIA;
        bins += m.kind == INBOX_BINARY;
        texts += m.kind == INBOX_TEXT;
        inbox_free(&m);
    }
    if (texts != 1 || media != bins || bins != INBOX_DEPTH / 2 - 1) return fail("a whole pair made room");
    return 0;
}
