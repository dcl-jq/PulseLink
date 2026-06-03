#include "pl_internal.h"

#include <string.h>

static size_t start_code_size_at(const uint8_t *data, size_t size, size_t pos) {
    if (pos + 3 <= size && data[pos] == 0x00 && data[pos + 1] == 0x00 && data[pos + 2] == 0x01) {
        return 3;
    }
    if (pos + 4 <= size && data[pos] == 0x00 && data[pos + 1] == 0x00 &&
        data[pos + 2] == 0x00 && data[pos + 3] == 0x01) {
        return 4;
    }
    return 0;
}

static size_t find_start_code(const uint8_t *data, size_t size, size_t from, size_t *code_size) {
    for (size_t i = from; i + 3 <= size; ++i) {
        size_t found = start_code_size_at(data, size, i);
        if (found != 0) {
            *code_size = found;
            return i;
        }
    }
    *code_size = 0;
    return size;
}

static int is_annexb(const uint8_t *data, size_t size) {
    size_t code_size = 0;
    return find_start_code(data, size, 0, &code_size) < size && code_size != 0;
}

static int packetize_single_nalu(const uint8_t *nalu,
                                 size_t nalu_size,
                                 size_t payload_mtu,
                                 uint16_t sequence_start,
                                 uint32_t timestamp,
                                 uint32_t ssrc,
                                 uint8_t marker,
                                 uint8_t packets[][PL_MAX_RTP_PACKET_SIZE],
                                 size_t *packet_sizes,
                                 int max_packets) {
    if (!nalu || nalu_size == 0 || !packets || !packet_sizes || max_packets <= 0 ||
        payload_mtu == 0 || payload_mtu > PL_MAX_RTP_PACKET_SIZE - PL_RTP_HEADER_SIZE) {
        return -1;
    }

    if (nalu_size <= payload_mtu) {
        pl_rtp_header_t header;
        header.payload_type = PL_RTP_PT_H264;
        header.marker = marker;
        header.sequence = sequence_start;
        header.timestamp = timestamp;
        header.ssrc = ssrc;
        if (pl_rtp_write_header(packets[0], PL_MAX_RTP_PACKET_SIZE, &header) == 0) {
            return -1;
        }
        memcpy(packets[0] + PL_RTP_HEADER_SIZE, nalu, nalu_size);
        packet_sizes[0] = PL_RTP_HEADER_SIZE + nalu_size;
        return 1;
    }

    if (payload_mtu <= 2) {
        return -1;
    }

    uint8_t nal_header = nalu[0];
    uint8_t fu_indicator = (uint8_t)((nal_header & 0xe0u) | 28u);
    uint8_t nal_type = (uint8_t)(nal_header & 0x1fu);
    size_t offset = 1;
    size_t max_fragment = payload_mtu - 2;
    int count = 0;

    while (offset < nalu_size) {
        if (count >= max_packets) {
            return -1;
        }
        size_t remaining = nalu_size - offset;
        size_t fragment = remaining < max_fragment ? remaining : max_fragment;
        int start = offset == 1;
        int end = offset + fragment == nalu_size;
        pl_rtp_header_t header;
        header.payload_type = PL_RTP_PT_H264;
        header.marker = (uint8_t)(end ? marker : 0);
        header.sequence = (uint16_t)(sequence_start + count);
        header.timestamp = timestamp;
        header.ssrc = ssrc;
        if (pl_rtp_write_header(packets[count], PL_MAX_RTP_PACKET_SIZE, &header) == 0) {
            return -1;
        }
        packets[count][PL_RTP_HEADER_SIZE] = fu_indicator;
        packets[count][PL_RTP_HEADER_SIZE + 1] =
            (uint8_t)((start ? 0x80 : 0x00) | (end ? 0x40 : 0x00) | nal_type);
        memcpy(packets[count] + PL_RTP_HEADER_SIZE + 2, nalu + offset, fragment);
        packet_sizes[count] = PL_RTP_HEADER_SIZE + 2 + fragment;
        offset += fragment;
        count++;
    }

    return count;
}

int pl_h264_packetize(const uint8_t *data,
                       size_t size,
                       size_t payload_mtu,
                       uint16_t sequence_start,
                       uint32_t timestamp,
                       uint32_t ssrc,
                       uint8_t packets[][PL_MAX_RTP_PACKET_SIZE],
                       size_t *packet_sizes,
                       int max_packets) {
    if (!data || size == 0) {
        return -1;
    }
    if (!is_annexb(data, size)) {
        return packetize_single_nalu(data, size, payload_mtu, sequence_start, timestamp, ssrc,
                                     1, packets, packet_sizes, max_packets);
    }

    int total = 0;
    size_t code_size = 0;
    size_t start = find_start_code(data, size, 0, &code_size);
    while (start < size && code_size != 0) {
        size_t nalu_start = start + code_size;
        size_t next_code_size = 0;
        size_t next = find_start_code(data, size, nalu_start, &next_code_size);
        size_t nalu_size = next > nalu_start ? next - nalu_start : 0;
        while (nalu_size > 0 && (data[nalu_start + nalu_size - 1] == '\n' ||
                                 data[nalu_start + nalu_size - 1] == '\r')) {
            nalu_size--;
        }
        if (nalu_size > 0) {
            int is_last = next >= size || next_code_size == 0;
            int count = packetize_single_nalu(data + nalu_start, nalu_size, payload_mtu,
                                              (uint16_t)(sequence_start + total), timestamp, ssrc,
                                              (uint8_t)is_last, packets + total,
                                              packet_sizes + total, max_packets - total);
            if (count <= 0) {
                return -1;
            }
            total += count;
        }
        start = next;
        code_size = next_code_size;
    }
    return total > 0 ? total : -1;
}

void pl_h264_reassembler_init(pl_h264_reassembler_t *rx) {
    if (!rx) {
        return;
    }
    memset(rx, 0, sizeof(*rx));
}

static int append_complete_nalu(pl_h264_reassembler_t *rx,
                                const uint8_t *payload,
                                size_t payload_size) {
    static const uint8_t start_code[] = {0x00, 0x00, 0x00, 0x01};
    if (sizeof(start_code) + payload_size > sizeof(rx->au_buffer) - rx->au_size) {
        return PL_REASSEMBLER_ERROR;
    }
    memcpy(rx->au_buffer + rx->au_size, start_code, sizeof(start_code));
    rx->au_size += sizeof(start_code);
    memcpy(rx->au_buffer + rx->au_size, payload, payload_size);
    rx->au_size += payload_size;
    rx->au_started = 1;
    return PL_REASSEMBLER_WAITING;
}

static int flush_access_unit(pl_h264_reassembler_t *rx,
                             uint8_t *out,
                             size_t out_capacity,
                             size_t *out_size) {
    if (!rx->au_started || rx->au_size == 0) {
        return PL_REASSEMBLER_WAITING;
    }
    if (rx->au_size > out_capacity) {
        rx->au_size = 0;
        rx->au_started = 0;
        return PL_REASSEMBLER_ERROR;
    }
    memcpy(out, rx->au_buffer, rx->au_size);
    *out_size = rx->au_size;
    rx->au_size = 0;
    rx->au_started = 0;
    return PL_REASSEMBLER_FRAME_READY;
}

int pl_h264_reassembler_push(pl_h264_reassembler_t *rx,
                              const uint8_t *packet,
                              size_t packet_size,
                              uint8_t *out,
                              size_t out_capacity,
                              size_t *out_size) {
    pl_rtp_header_t header;
    const uint8_t *payload;
    size_t payload_size;
    uint8_t nal_type;

    if (!rx || !packet || !out || !out_size || packet_size <= PL_RTP_HEADER_SIZE) {
        return PL_REASSEMBLER_ERROR;
    }
    *out_size = 0;
    if (pl_rtp_parse_header(packet, packet_size, &header) != 0 ||
        header.payload_type != PL_RTP_PT_H264) {
        return PL_REASSEMBLER_ERROR;
    }

    payload = packet + PL_RTP_HEADER_SIZE;
    payload_size = packet_size - PL_RTP_HEADER_SIZE;
    nal_type = (uint8_t)(payload[0] & 0x1fu);

    if (rx->au_started && header.timestamp != rx->timestamp) {
        int rc = flush_access_unit(rx, out, out_capacity, out_size);
        if (rc == PL_REASSEMBLER_FRAME_READY) {
            return rc;
        }
    }
    if (!rx->au_started) {
        rx->timestamp = header.timestamp;
    }

    if (nal_type != 28) {
        rx->started = 0;
        rx->dropping = 0;
        int rc = append_complete_nalu(rx, payload, payload_size);
        if (rc != PL_REASSEMBLER_WAITING) {
            return rc;
        }
        return header.marker ? flush_access_unit(rx, out, out_capacity, out_size)
                             : PL_REASSEMBLER_WAITING;
    }

    if (payload_size < 2) {
        return PL_REASSEMBLER_ERROR;
    }

    uint8_t fu_indicator = payload[0];
    uint8_t fu_header = payload[1];
    int start = (fu_header & 0x80) != 0;
    int end = (fu_header & 0x40) != 0;
    uint8_t rebuilt_header = (uint8_t)((fu_indicator & 0xe0u) | (fu_header & 0x1fu));
    const uint8_t *fragment = payload + 2;
    size_t fragment_size = payload_size - 2;

    if (start) {
        rx->size = 0;
        rx->started = 1;
        rx->dropping = 0;
        rx->expected_sequence = (uint16_t)(header.sequence + 1);
        if (1 + fragment_size > sizeof(rx->buffer)) {
            rx->started = 0;
            return PL_REASSEMBLER_ERROR;
        }
        rx->buffer[rx->size++] = rebuilt_header;
        memcpy(rx->buffer + rx->size, fragment, fragment_size);
        rx->size += fragment_size;
        if (end) {
            int rc = append_complete_nalu(rx, rx->buffer, rx->size);
            rx->started = 0;
            if (rc != PL_REASSEMBLER_WAITING) {
                return rc;
            }
            return header.marker ? flush_access_unit(rx, out, out_capacity, out_size)
                                 : PL_REASSEMBLER_WAITING;
        }
        return PL_REASSEMBLER_WAITING;
    }

    if (!rx->started || rx->dropping || header.sequence != rx->expected_sequence) {
        rx->started = 0;
        rx->dropping = 1;
        return PL_REASSEMBLER_DROPPED;
    }

    rx->expected_sequence = (uint16_t)(header.sequence + 1);
    if (rx->size + fragment_size > sizeof(rx->buffer)) {
        rx->started = 0;
        return PL_REASSEMBLER_ERROR;
    }
    memcpy(rx->buffer + rx->size, fragment, fragment_size);
    rx->size += fragment_size;

    if (!end) {
        return PL_REASSEMBLER_WAITING;
    }

    int rc = append_complete_nalu(rx, rx->buffer, rx->size);
    rx->started = 0;
    rx->dropping = 0;
    if (rc != PL_REASSEMBLER_WAITING) {
        return rc;
    }
    return header.marker ? flush_access_unit(rx, out, out_capacity, out_size)
                         : PL_REASSEMBLER_WAITING;
}
