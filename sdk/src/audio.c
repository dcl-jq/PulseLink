#include "pl_internal.h"

#include <string.h>

int pl_audio_packetize(pl_audio_codec_t codec,
                        const uint8_t *payload,
                        size_t payload_size,
                        uint16_t sequence,
                        uint32_t timestamp,
                        uint32_t ssrc,
                        uint8_t *packet,
                        size_t packet_capacity) {
    uint8_t payload_type = pl_audio_payload_type(codec);
    pl_rtp_header_t header;
    if (!payload || !packet || payload_size == 0 || payload_type == 0 ||
        packet_capacity < PL_RTP_HEADER_SIZE + payload_size) {
        return -1;
    }

    header.payload_type = payload_type;
    header.marker = 1;
    header.sequence = sequence;
    header.timestamp = timestamp;
    header.ssrc = ssrc;
    if (pl_rtp_write_header(packet, packet_capacity, &header) == 0) {
        return -1;
    }
    memcpy(packet + PL_RTP_HEADER_SIZE, payload, payload_size);
    return (int)(PL_RTP_HEADER_SIZE + payload_size);
}

int pl_audio_parse(const uint8_t *packet,
                    size_t packet_size,
                    pl_rtp_header_t *header,
                    const uint8_t **payload,
                    size_t *payload_size) {
    if (!packet || !header || !payload || !payload_size ||
        packet_size <= PL_RTP_HEADER_SIZE) {
        return -1;
    }
    if (pl_rtp_parse_header(packet, packet_size, header) != 0) {
        return -1;
    }
    if (pl_audio_codec_for_payload(header->payload_type) == 0) {
        return -1;
    }
    *payload = packet + PL_RTP_HEADER_SIZE;
    *payload_size = packet_size - PL_RTP_HEADER_SIZE;
    return 0;
}
