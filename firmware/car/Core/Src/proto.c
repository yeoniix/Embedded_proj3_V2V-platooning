#include "proto.h"
#include <string.h>

static uint8_t xor_sum(const uint8_t *d, int n) {
    uint8_t c = 0;
    while (n--) c ^= *d++;
    return c;
}

int proto_build(uint8_t *out, uint8_t type, uint8_t src, uint8_t seq,
                const void *payload, uint8_t len) {
    if (len > PROTO_MAX_PAYLOAD) return 0;
    out[0] = SOF; out[1] = type; out[2] = src; out[3] = seq; out[4] = len;
    if (len) memcpy(&out[5], payload, len);
    out[5 + len] = xor_sum(&out[1], 4 + len); /* TYPE부터 payload 끝까지 XOR */
    return 6 + len;
}

void proto_parser_init(Parser *ps) { ps->n = 0; ps->need = 0; }

int proto_feed(Parser *ps, uint8_t b, Frame *f) {
    if (ps->n == 0 && b != SOF) return 0; /* 시작 바이트 대기 */
    ps->buf[ps->n++] = b;
    if (ps->n == 5) {
        if (ps->buf[4] > PROTO_MAX_PAYLOAD) { ps->n = 0; return 0; }
        ps->need = 6 + ps->buf[4];
    }
    if (ps->n >= 5 && ps->n == ps->need) {
        ps->n = 0;
        if (xor_sum(&ps->buf[1], ps->need - 2) != ps->buf[ps->need - 1]) return 0;
        f->type = ps->buf[1]; f->src = ps->buf[2]; f->seq = ps->buf[3]; f->len = ps->buf[4];
        memcpy(f->p, &ps->buf[5], f->len);
        return 1;
    }
    return 0;
}
