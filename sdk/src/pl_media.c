#include "pl_internal.h"

#include <stdlib.h>
#include <string.h>

void pl_media_handle_packet(pl_session_t *session, const uint8_t *packet, size_t size) {
    pl_rtp_header_t header;
    if (size == strlen(PL_MEDIA_HELLO) && memcmp(packet, PL_MEDIA_HELLO, size) == 0) {
        pthread_mutex_lock(&session->lock);
        session->media_peer_seen = 1;
        pthread_mutex_unlock(&session->lock);
        pl_media_transport_send_control(session, PL_MEDIA_ACK);
        pl_media_maybe_mark_ready(session);
        return;
    }
    if (size == strlen(PL_MEDIA_ACK) && memcmp(packet, PL_MEDIA_ACK, size) == 0) {
        pthread_mutex_lock(&session->lock);
        session->media_ack_seen = 1;
        pthread_mutex_unlock(&session->lock);
        pl_media_maybe_mark_ready(session);
        return;
    }

    if (pl_rtp_parse_header(packet, size, &header) != 0) {
        return;
    }

    if (header.payload_type == PL_RTP_PT_H264) {
        size_t frame_size = 0;
        int rc = pl_h264_reassembler_push(&session->h264_rx, packet, size, session->h264_frame,
                                           sizeof(session->h264_frame), &frame_size);
        if (rc == PL_REASSEMBLER_FRAME_READY) {
            pl_stats_add_received(session, size, 1);
            if (session->config.on_frame) {
                pl_frame_t frame;
                memset(&frame, 0, sizeof(frame));
                frame.media_type = PL_MEDIA_TYPE_VIDEO;
                frame.codec = PL_VIDEO_CODEC_H264;
                frame.data = session->h264_frame;
                frame.size = frame_size;
                frame.pts_us = ((uint64_t)header.timestamp * 1000u) / 90u;
                session->config.on_frame(session->config.user_data, session, &frame);
            }
        } else if (rc == PL_REASSEMBLER_DROPPED) {
            pl_stats_add_drop(session);
            pl_emit_transfer_event(session, PL_TRANSFER_EVENT_FRAME_DROPPED,
                                    PL_ERROR_FRAME_DROPPED, 0);
            pl_emit_event(session, PL_EVENT_FRAME_DROPPED, 0);
        } else {
            pl_stats_add_received(session, size, 0);
        }
        return;
    }

    pl_audio_codec_t codec = pl_audio_codec_for_payload(header.payload_type);
    if (codec != 0) {
        const uint8_t *payload = NULL;
        size_t payload_size = 0;
        if (pl_audio_parse(packet, size, &header, &payload, &payload_size) == 0) {
            pl_stats_add_received(session, size, 1);
            if (session->config.on_frame) {
                pl_frame_t frame;
                memset(&frame, 0, sizeof(frame));
                frame.media_type = PL_MEDIA_TYPE_AUDIO;
                frame.codec = codec;
                frame.data = payload;
                frame.size = payload_size;
                frame.pts_us = ((uint64_t)header.timestamp * 1000u) / 48u;
                session->config.on_frame(session->config.user_data, session, &frame);
            }
        }
    }
}

pl_result_t pl_session_send_video(pl_session_t *session,
                                  const pl_video_frame_t *frame) {
    uint8_t(*packets)[PL_MAX_RTP_PACKET_SIZE] = NULL;
    size_t *packet_sizes = NULL;
    int count;
    size_t bytes = 0;
    pl_result_t result = PL_OK;
    int locked = 0;

    if (!session || !frame || !frame->data || frame->size == 0) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    if (pl_get_state_locked(session) != PL_SESSION_STATE_READY) {
        return PL_ERROR_NOT_READY;
    }
    if (session->config.video_codec == PL_VIDEO_CODEC_H265) {
        return PL_ERROR_UNSUPPORTED;
    }
    if (session->config.video_codec != PL_VIDEO_CODEC_H264) {
        return PL_ERROR_INVALID_ARGUMENT;
    }

    packets = (uint8_t(*)[PL_MAX_RTP_PACKET_SIZE])calloc(512, PL_MAX_RTP_PACKET_SIZE);
    packet_sizes = (size_t *)calloc(512, sizeof(*packet_sizes));
    if (!packets || !packet_sizes) {
        free(packets);
        free(packet_sizes);
        return PL_ERROR_IO;
    }

    pthread_mutex_lock(&session->send_api_lock);
    locked = 1;
    session->video_timestamp = frame->pts_us == 0
                               ? pl_monotonic_ms() * 90u
                               : (uint32_t)((frame->pts_us * 90u) / 1000u);
    count = pl_h264_packetize(frame->data, frame->size, PL_DEFAULT_PAYLOAD_MTU, session->video_sequence,
                               session->video_timestamp, session->video_ssrc, packets,
                               packet_sizes, 512);
    if (count <= 0) {
        result = PL_ERROR_INVALID_ARGUMENT;
        goto cleanup;
    }
    for (int i = 0; i < count; ++i) {
        if (session->config.send_mode == PL_SEND_MODE_DIRECT) {
            if (pl_media_transport_send_packet(session, packets[i], packet_sizes[i]) != 0) {
                result = PL_ERROR_IO;
                goto cleanup;
            }
        }
        bytes += packet_sizes[i];
    }
    if (session->config.send_mode == PL_SEND_MODE_ASYNC) {
        (void)bytes;
        result = pl_media_transport_enqueue_packets(session, packets, packet_sizes, count, 1);
    } else {
        pl_stats_add_sent(session, bytes, 1, (uint64_t)count);
    }
    if (result == PL_OK) {
        session->video_sequence = (uint16_t)(session->video_sequence + count);
    }

cleanup:
    if (locked) {
        pthread_mutex_unlock(&session->send_api_lock);
    }
    free(packets);
    free(packet_sizes);
    return result;
}

pl_result_t pl_session_send_audio(pl_session_t *session,
                                  const pl_audio_frame_t *frame) {
    uint8_t packet[PL_MAX_RTP_PACKET_SIZE];
    int packet_size;
    pl_result_t result = PL_OK;

    if (!session || !frame || !frame->data || frame->size == 0 ||
        frame->size > PL_DEFAULT_PAYLOAD_MTU) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    if (pl_get_state_locked(session) != PL_SESSION_STATE_READY) {
        return PL_ERROR_NOT_READY;
    }
    if (session->config.audio_codec == PL_AUDIO_CODEC_NONE) {
        return PL_ERROR_UNSUPPORTED;
    }

    pthread_mutex_lock(&session->send_api_lock);
    session->audio_timestamp = frame->pts_us == 0
                                   ? pl_monotonic_ms() * 48u
                                   : (uint32_t)((frame->pts_us * 48u) / 1000u);
    packet_size = pl_audio_packetize(session->config.audio_codec, frame->data, frame->size,
                                      session->audio_sequence,
                                      session->audio_timestamp, session->audio_ssrc, packet,
                                      sizeof(packet));
    if (packet_size <= 0) {
        pthread_mutex_unlock(&session->send_api_lock);
        return PL_ERROR_IO;
    }
    if (session->config.send_mode == PL_SEND_MODE_ASYNC) {
        uint8_t packets[1][PL_MAX_RTP_PACKET_SIZE];
        size_t packet_sizes[1];
        memcpy(packets[0], packet, (size_t)packet_size);
        packet_sizes[0] = (size_t)packet_size;
        result = pl_media_transport_enqueue_packets(session, packets, packet_sizes, 1, 1);
    } else if (pl_media_transport_send_packet(session, packet, (size_t)packet_size) != 0) {
        result = PL_ERROR_IO;
    } else {
        pl_stats_add_sent(session, (size_t)packet_size, 1, 1);
    }
    if (result == PL_OK) {
        session->audio_sequence++;
    }
    pthread_mutex_unlock(&session->send_api_lock);
    return result;
}
