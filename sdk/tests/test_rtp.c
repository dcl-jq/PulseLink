#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pl_internal.h"

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        return 1; \
    } \
} while (0)

static int test_rtp_header_roundtrip(void) {
    uint8_t packet[PL_RTP_HEADER_SIZE + 4] = {0};
    pl_rtp_header_t in;
    pl_rtp_header_t out;

    in.payload_type = 96;
    in.marker = 1;
    in.sequence = 513;
    in.timestamp = 90000;
    in.ssrc = 0x12345678u;

    CHECK(pl_rtp_write_header(packet, sizeof(packet), &in) == PL_RTP_HEADER_SIZE);
    CHECK(pl_rtp_parse_header(packet, sizeof(packet), &out) == 0);
    CHECK(out.payload_type == in.payload_type);
    CHECK(out.marker == in.marker);
    CHECK(out.sequence == in.sequence);
    CHECK(out.timestamp == in.timestamp);
    CHECK(out.ssrc == in.ssrc);
    return 0;
}

static int test_h264_single_nalu_roundtrip(void) {
    const uint8_t nalu[] = {0x65, 0x88, 0x84, 0x21};
    const uint8_t expected[] = {0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x21};
    uint8_t packets[4][PL_MAX_RTP_PACKET_SIZE];
    size_t packet_sizes[4] = {0};
    uint8_t out[64];
    size_t out_size = 0;
    pl_h264_reassembler_t rx;

    int count = pl_h264_packetize(nalu, sizeof(nalu), 1400, 7, 1234, 0x11111111u,
                                   packets, packet_sizes, 4);
    CHECK(count == 1);
    pl_h264_reassembler_init(&rx);
    CHECK(pl_h264_reassembler_push(&rx, packets[0], packet_sizes[0], out, sizeof(out),
                                    &out_size) == PL_REASSEMBLER_FRAME_READY);
    CHECK(out_size == sizeof(expected));
    CHECK(memcmp(out, expected, sizeof(expected)) == 0);
    return 0;
}

static int test_h264_fua_roundtrip(void) {
    uint8_t nalu[3000];
    uint8_t expected[3004];
    uint8_t packets[8][PL_MAX_RTP_PACKET_SIZE];
    size_t packet_sizes[8] = {0};
    uint8_t out[4096];
    size_t out_size = 0;
    pl_h264_reassembler_t rx;
    int ready = 0;
    int count;

    nalu[0] = 0x65;
    for (size_t i = 1; i < sizeof(nalu); ++i) {
        nalu[i] = (uint8_t)(i & 0xffu);
    }
    expected[0] = 0x00;
    expected[1] = 0x00;
    expected[2] = 0x00;
    expected[3] = 0x01;
    memcpy(expected + 4, nalu, sizeof(nalu));

    count = pl_h264_packetize(nalu, sizeof(nalu), 600, 22, 5678, 0x22222222u,
                               packets, packet_sizes, 8);
    CHECK(count > 1);
    pl_h264_reassembler_init(&rx);
    for (int i = 0; i < count; ++i) {
        int rc = pl_h264_reassembler_push(&rx, packets[i], packet_sizes[i], out, sizeof(out),
                                           &out_size);
        if (rc == PL_REASSEMBLER_FRAME_READY) {
            ready++;
        }
    }
    CHECK(ready == 1);
    CHECK(out_size == sizeof(expected));
    CHECK(memcmp(out, expected, sizeof(expected)) == 0);
    return 0;
}

static int test_h264_access_unit_roundtrip(void) {
    const uint8_t au[] = {
        0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0x00, 0x1f,
        0x00, 0x00, 0x00, 0x01, 0x68, 0xce, 0x06, 0xe2,
        0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x21,
        0x00, 0x00, 0x00, 0x01, 0x65, 0x99, 0xaa, 0xbb
    };
    uint8_t packets[8][PL_MAX_RTP_PACKET_SIZE];
    size_t packet_sizes[8] = {0};
    uint8_t out[128];
    size_t out_size = 0;
    pl_h264_reassembler_t rx;
    int ready = 0;

    int count = pl_h264_packetize(au, sizeof(au), 1400, 90, 12345, 0x44444444u,
                                   packets, packet_sizes, 8);
    CHECK(count == 4);
    pl_h264_reassembler_init(&rx);
    for (int i = 0; i < count; ++i) {
        int rc = pl_h264_reassembler_push(&rx, packets[i], packet_sizes[i], out, sizeof(out),
                                           &out_size);
        if (rc == PL_REASSEMBLER_FRAME_READY) {
            ready++;
        }
    }
    CHECK(ready == 1);
    CHECK(out_size == sizeof(au));
    CHECK(memcmp(out, au, sizeof(au)) == 0);
    return 0;
}

static int test_h264_gap_drops_frame(void) {
    uint8_t nalu[1800];
    uint8_t packets[8][PL_MAX_RTP_PACKET_SIZE];
    size_t packet_sizes[8] = {0};
    uint8_t out[4096];
    size_t out_size = 0;
    pl_h264_reassembler_t rx;
    int count;

    nalu[0] = 0x65;
    memset(nalu + 1, 0x5a, sizeof(nalu) - 1);

    count = pl_h264_packetize(nalu, sizeof(nalu), 500, 80, 1000, 0x33333333u,
                               packets, packet_sizes, 8);
    CHECK(count >= 3);
    pl_h264_reassembler_init(&rx);
    CHECK(pl_h264_reassembler_push(&rx, packets[0], packet_sizes[0], out, sizeof(out),
                                    &out_size) == PL_REASSEMBLER_WAITING);
    CHECK(pl_h264_reassembler_push(&rx, packets[2], packet_sizes[2], out, sizeof(out),
                                    &out_size) == PL_REASSEMBLER_DROPPED);
    return 0;
}

static int test_audio_payload_roundtrip(void) {
    const uint8_t payload[] = {0x01, 0x02, 0x03, 0x04, 0x05};
    uint8_t packet[1600];
    const uint8_t *parsed_payload = NULL;
    size_t parsed_size = 0;
    pl_rtp_header_t header;

    CHECK(pl_audio_packetize(PL_AUDIO_CODEC_OPUS, payload, sizeof(payload), 44, 48000,
                              0x44444444u, packet, sizeof(packet)) ==
          (int)(PL_RTP_HEADER_SIZE + sizeof(payload)));
    CHECK(pl_audio_parse(packet, PL_RTP_HEADER_SIZE + sizeof(payload), &header,
                          &parsed_payload, &parsed_size) == 0);
    CHECK(header.payload_type == PL_RTP_PT_OPUS);
    CHECK(header.marker == 1);
    CHECK(header.sequence == 44);
    CHECK(header.timestamp == 48000);
    CHECK(parsed_size == sizeof(payload));
    CHECK(memcmp(parsed_payload, payload, sizeof(payload)) == 0);
    return 0;
}

int main(void) {
    int rc = 0;
    rc |= test_rtp_header_roundtrip();
    rc |= test_h264_single_nalu_roundtrip();
    rc |= test_h264_fua_roundtrip();
    rc |= test_h264_access_unit_roundtrip();
    rc |= test_h264_gap_drops_frame();
    rc |= test_audio_payload_roundtrip();
    if (rc == 0) {
        puts("test_rtp: all tests passed");
    }
    return rc;
}
