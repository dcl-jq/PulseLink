#include "pl_internal.h"

#include <string.h>

size_t pl_rtp_write_header(uint8_t *packet, size_t capacity, const pl_rtp_header_t *header) {
    if (!packet || !header || capacity < PL_RTP_HEADER_SIZE) {
        return 0;
    }

    packet[0] = 0x80;
    packet[1] = (uint8_t)((header->marker ? 0x80 : 0x00) | (header->payload_type & 0x7f));
    packet[2] = (uint8_t)(header->sequence >> 8);
    packet[3] = (uint8_t)(header->sequence & 0xff);
    packet[4] = (uint8_t)(header->timestamp >> 24);
    packet[5] = (uint8_t)(header->timestamp >> 16);
    packet[6] = (uint8_t)(header->timestamp >> 8);
    packet[7] = (uint8_t)(header->timestamp & 0xff);
    packet[8] = (uint8_t)(header->ssrc >> 24);
    packet[9] = (uint8_t)(header->ssrc >> 16);
    packet[10] = (uint8_t)(header->ssrc >> 8);
    packet[11] = (uint8_t)(header->ssrc & 0xff);
    return PL_RTP_HEADER_SIZE;
}

int pl_rtp_parse_header(const uint8_t *packet, size_t size, pl_rtp_header_t *out) {
    if (!packet || !out || size < PL_RTP_HEADER_SIZE) {
        return -1;
    }
    if ((packet[0] >> 6) != 2) {
        return -1;
    }

    memset(out, 0, sizeof(*out));
    out->marker = (uint8_t)((packet[1] & 0x80) != 0);
    out->payload_type = (uint8_t)(packet[1] & 0x7f);
    out->sequence = (uint16_t)(((uint16_t)packet[2] << 8) | packet[3]);
    out->timestamp = ((uint32_t)packet[4] << 24) |
                     ((uint32_t)packet[5] << 16) |
                     ((uint32_t)packet[6] << 8) |
                     packet[7];
    out->ssrc = ((uint32_t)packet[8] << 24) |
                ((uint32_t)packet[9] << 16) |
                ((uint32_t)packet[10] << 8) |
                packet[11];
    return 0;
}

uint8_t pl_audio_payload_type(pl_audio_codec_t codec) {
    switch (codec) {
    case PL_AUDIO_CODEC_AAC:
        return PL_RTP_PT_AAC;
    case PL_AUDIO_CODEC_OPUS:
        return PL_RTP_PT_OPUS;
    case PL_AUDIO_CODEC_PCM_S16LE:
        return PL_RTP_PT_PCM_S16LE;
    default:
        return 0;
    }
}

pl_audio_codec_t pl_audio_codec_for_payload(uint8_t payload_type) {
    switch (payload_type) {
    case PL_RTP_PT_AAC:
        return PL_AUDIO_CODEC_AAC;
    case PL_RTP_PT_OPUS:
        return PL_AUDIO_CODEC_OPUS;
    case PL_RTP_PT_PCM_S16LE:
        return PL_AUDIO_CODEC_PCM_S16LE;
    default:
        return 0;
    }
}
