#include "pulselink/pulselink.h"

#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct demo_state {
    pl_session_t *receiver_session;
    int receiver_ready;
    int ready_events;
    uint64_t received_frames;
    uint64_t received_bytes;
    pthread_mutex_t lock;
    pthread_cond_t cond;
} demo_state_t;

typedef struct byte_buffer {
    uint8_t *data;
    size_t size;
} byte_buffer_t;

static const char *result_name(pl_result_t result) {
    switch (result) {
        case PL_OK:
            return "PL_OK";
        case PL_ERROR_INVALID_ARGUMENT:
            return "PL_ERROR_INVALID_ARGUMENT";
        case PL_ERROR_UNSUPPORTED:
            return "PL_ERROR_UNSUPPORTED";
        case PL_ERROR_IO:
            return "PL_ERROR_IO";
        case PL_ERROR_NOT_READY:
            return "PL_ERROR_NOT_READY";
        case PL_ERROR_INVITE_TIMEOUT:
            return "PL_ERROR_INVITE_TIMEOUT";
        case PL_ERROR_PROTOCOL:
            return "PL_ERROR_PROTOCOL";
        case PL_ERROR_REJECTED:
            return "PL_ERROR_REJECTED";
        case PL_ERROR_CLOSED:
            return "PL_ERROR_CLOSED";
        case PL_ERROR_MEDIA_TIMEOUT:
            return "PL_ERROR_MEDIA_TIMEOUT";
        case PL_ERROR_FRAME_DROPPED:
            return "PL_ERROR_FRAME_DROPPED";
        default:
            return "PL_ERROR_UNKNOWN";
    }
}

static const char *event_name(pl_event_type_t type) {
    switch (type) {
        case PL_EVENT_STATE_CHANGED:
            return "PL_EVENT_STATE_CHANGED";
        case PL_EVENT_HANDSHAKE_TIMEOUT:
            return "PL_EVENT_HANDSHAKE_TIMEOUT";
        case PL_EVENT_PROTOCOL_MISMATCH:
            return "PL_EVENT_PROTOCOL_MISMATCH";
        case PL_EVENT_PEER_READY:
            return "PL_EVENT_PEER_READY";
        case PL_EVENT_PEER_CLOSED:
            return "PL_EVENT_PEER_CLOSED";
        case PL_EVENT_PACKET_LOSS:
            return "PL_EVENT_PACKET_LOSS";
        case PL_EVENT_SOCKET_ERROR:
            return "PL_EVENT_SOCKET_ERROR";
        case PL_EVENT_FRAME_DROPPED:
            return "PL_EVENT_FRAME_DROPPED";
        default:
            return "PL_EVENT_UNKNOWN";
    }
}

static const char *transfer_event_name(pl_transfer_event_type_t type) {
    switch (type) {
        case PL_TRANSFER_EVENT_READY:
            return "PL_TRANSFER_EVENT_READY";
        case PL_TRANSFER_EVENT_MEDIA_TIMEOUT:
            return "PL_TRANSFER_EVENT_MEDIA_TIMEOUT";
        case PL_TRANSFER_EVENT_SOCKET_ERROR:
            return "PL_TRANSFER_EVENT_SOCKET_ERROR";
        case PL_TRANSFER_EVENT_PACKET_LOSS:
            return "PL_TRANSFER_EVENT_PACKET_LOSS";
        case PL_TRANSFER_EVENT_FRAME_DROPPED:
            return "PL_TRANSFER_EVENT_FRAME_DROPPED";
        case PL_TRANSFER_EVENT_PEER_CLOSED:
            return "PL_TRANSFER_EVENT_PEER_CLOSED";
        default:
            return "PL_TRANSFER_EVENT_UNKNOWN";
    }
}

static void print_api_result(const char *api, pl_result_t result) {
    if (result == PL_OK) {
        printf("[app][result] %s success\n", api);
    } else {
        printf("[app][result] %s failed error=%s(%d)\n", api, result_name(result), (int)result);
    }
}

static void demo_on_event(void *user_data, pl_event_type_t type, int code) {
    (void)user_data;
    printf("[sdk][callback] on_event type=%s(%d) code=%d\n", event_name(type), (int)type, code);
}

static void demo_on_frame(void *user_data, pl_session_t *session, const pl_frame_t *frame) {
    demo_state_t *state = (demo_state_t *)user_data;
    uint64_t frame_index;
    (void)session;
    if (!frame || frame->media_type != PL_MEDIA_TYPE_VIDEO ||
        frame->codec != PL_VIDEO_CODEC_H264) {
        return;
    }

    pthread_mutex_lock(&state->lock);
    state->received_frames++;
    state->received_bytes += frame->size;
    frame_index = state->received_frames;
    pthread_cond_broadcast(&state->cond);
    pthread_mutex_unlock(&state->lock);

    printf("[sdk][callback] on_frame type=PL_VIDEO_CODEC_H264 frame=%llu bytes=%zu\n",
           (unsigned long long)frame_index,
           frame->size);
}

static void demo_on_transfer_event(void *user_data,
                                   pl_session_t *session,
                                   pl_transfer_event_type_t type,
                                   pl_result_t reason,
                                   int code) {
    demo_state_t *state = (demo_state_t *)user_data;
    (void)session;
    printf("[sdk][callback] on_transfer_event type=%s(%d) result=%s(%d) code=%d\n",
           transfer_event_name(type),
           (int)type,
           result_name(reason),
           (int)reason,
           code);
    pthread_mutex_lock(&state->lock);
    if (type == PL_TRANSFER_EVENT_READY) {
        state->ready_events++;
    }
    pthread_cond_broadcast(&state->cond);
    pthread_mutex_unlock(&state->lock);
}

static void demo_on_invite(void *user_data, pl_session_t *session, const pl_session_info_t *remote_info) {
    demo_state_t *state = (demo_state_t *)user_data;
    pl_session_config_t config;
    pl_result_t rc;

    printf("[sdk][callback] on_invite session_id=%s uid=%s media=%s://%s:%u\n",
           remote_info && remote_info->session_id ? remote_info->session_id : "",
           remote_info && remote_info->uid ? remote_info->uid : "",
           remote_info && remote_info->transport.protocol == PL_TRANSPORT_PROTOCOL_TCP ? "tcp" : "udp",
           remote_info && remote_info->transport.ip ? remote_info->transport.ip : "",
           remote_info ? remote_info->transport.port : 0);

    memset(&config, 0, sizeof(config));
    config.local_media_port = 0;
    config.video_codec = PL_VIDEO_CODEC_H264;
    config.audio_codec = PL_AUDIO_CODEC_NONE;
    config.on_frame = demo_on_frame;
    config.on_transfer_event = demo_on_transfer_event;
    config.on_event = demo_on_event;
    config.user_data = state;
    config.handshake_timeout_ms = 3000;

    printf("[app][api] pl_session_accept\n");
    rc = pl_session_accept(session, &config);
    print_api_result("pl_session_accept", rc);
    if (rc != PL_OK) {
        pl_session_release(session);
        return;
    }

    pthread_mutex_lock(&state->lock);
    state->receiver_session = session;
    state->receiver_ready = 1;
    pthread_cond_broadcast(&state->cond);
    pthread_mutex_unlock(&state->lock);
}

static int wait_for_receiver_session(demo_state_t *state) {
    for (int i = 0; i < 150; ++i) {
        pthread_mutex_lock(&state->lock);
        if (state->receiver_ready) {
            pthread_mutex_unlock(&state->lock);
            return 0;
        }
        pthread_mutex_unlock(&state->lock);
        usleep(20000);
    }
    return -1;
}

static int wait_for_ready_events(demo_state_t *state, int expected) {
    for (int i = 0; i < 150; ++i) {
        pthread_mutex_lock(&state->lock);
        if (state->ready_events >= expected) {
            pthread_mutex_unlock(&state->lock);
            return 0;
        }
        pthread_mutex_unlock(&state->lock);
        usleep(20000);
    }
    return -1;
}

static int wait_for_received_frames(demo_state_t *state, uint64_t expected) {
    for (int i = 0; i < 250; ++i) {
        pthread_mutex_lock(&state->lock);
        if (state->received_frames >= expected) {
            pthread_mutex_unlock(&state->lock);
            return 0;
        }
        pthread_mutex_unlock(&state->lock);
        usleep(20000);
    }
    return -1;
}

static int load_file(const char *path, byte_buffer_t *out) {
    FILE *file = fopen(path, "rb");
    long length;
    size_t read_size;

    if (file == NULL) {
        fprintf(stderr, "open %s failed: %s\n", path, strerror(errno));
        return -1;
    }

    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return -1;
    }
    length = ftell(file);
    if (length <= 0) {
        fclose(file);
        fprintf(stderr, "input file is empty\n");
        return -1;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return -1;
    }

    out->data = (uint8_t *)malloc((size_t)length);
    if (out->data == NULL) {
        fclose(file);
        return -1;
    }
    read_size = fread(out->data, 1, (size_t)length, file);
    fclose(file);
    if (read_size != (size_t)length) {
        free(out->data);
        out->data = NULL;
        return -1;
    }
    out->size = read_size;
    return 0;
}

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

typedef struct h264_bit_reader {
    const uint8_t *data;
    size_t size;
    size_t pos;
    uint8_t current;
    uint8_t bits_left;
    int zero_count;
} h264_bit_reader_t;

static int h264_read_byte(h264_bit_reader_t *reader, uint8_t *out) {
    while (reader->pos < reader->size) {
        uint8_t byte = reader->data[reader->pos++];
        if (reader->zero_count == 2 && byte == 0x03) {
            reader->zero_count = 0;
            continue;
        }
        if (byte == 0x00) {
            if (reader->zero_count < 2) {
                reader->zero_count++;
            }
        } else {
            reader->zero_count = 0;
        }
        *out = byte;
        return 0;
    }
    return -1;
}

static int h264_read_bit(h264_bit_reader_t *reader, uint32_t *bit) {
    if (reader->bits_left == 0) {
        if (h264_read_byte(reader, &reader->current) != 0) {
            return -1;
        }
        reader->bits_left = 8;
    }
    reader->bits_left--;
    *bit = (uint32_t)((reader->current >> reader->bits_left) & 0x01);
    return 0;
}

static int h264_read_ue(h264_bit_reader_t *reader, uint32_t *value) {
    uint32_t zeros = 0;
    uint32_t bit = 0;
    uint32_t suffix = 0;

    while (h264_read_bit(reader, &bit) == 0 && bit == 0) {
        zeros++;
        if (zeros > 31) {
            return -1;
        }
    }
    if (bit != 1) {
        return -1;
    }
    for (uint32_t i = 0; i < zeros; ++i) {
        if (h264_read_bit(reader, &bit) != 0) {
            return -1;
        }
        suffix = (suffix << 1) | bit;
    }
    *value = ((uint32_t)1 << zeros) - 1 + suffix;
    return 0;
}

static int h264_first_mb_in_slice(const uint8_t *nalu, size_t size, uint32_t *first_mb) {
    h264_bit_reader_t reader;
    if (size <= 1) {
        return -1;
    }
    memset(&reader, 0, sizeof(reader));
    reader.data = nalu + 1;
    reader.size = size - 1;
    return h264_read_ue(&reader, first_mb);
}

static int is_vcl_nalu(uint8_t type) {
    return type >= 1 && type <= 5;
}

static int is_access_unit_prefix_nalu(uint8_t type) {
    return type == 6 || type == 7 || type == 8 || type == 9;
}

static int is_keyframe_nalu_type(uint8_t type) {
    return type == 5;
}

static int send_annexb_file(pl_session_t *session,
                            const uint8_t *data,
                            size_t size,
                            uint64_t *sent_frames) {
    size_t code_size = 0;
    size_t start = find_start_code(data, size, 0, &code_size);
    size_t au_start = 0;
    size_t au_end = 0;
    int au_open = 0;
    int au_has_vcl = 0;
    int au_has_keyframe = 0;

    *sent_frames = 0;
    while (start < size && code_size != 0) {
        size_t nalu_start = start + code_size;
        size_t next_code_size = 0;
        size_t next = find_start_code(data, size, nalu_start, &next_code_size);
        size_t nalu_size = next > nalu_start ? next - nalu_start : 0;
        size_t nalu_end;
        uint8_t type;
        int starts_new_au = 0;

        while (nalu_size > 0 && (data[nalu_start + nalu_size - 1] == '\n' ||
                                 data[nalu_start + nalu_size - 1] == '\r')) {
            nalu_size--;
        }
        nalu_end = nalu_start + nalu_size;

        if (nalu_size > 0) {
            type = data[nalu_start] & 0x1f;
            if (au_open && au_has_vcl && is_access_unit_prefix_nalu(type)) {
                starts_new_au = 1;
            } else if (au_open && au_has_vcl && is_vcl_nalu(type)) {
                uint32_t first_mb = 0;
                if (h264_first_mb_in_slice(data + nalu_start, nalu_size, &first_mb) == 0 &&
                    first_mb == 0) {
                    starts_new_au = 1;
                }
            }

            if (starts_new_au && au_open && au_has_vcl) {
                pl_video_frame_t frame;
                size_t frame_size = au_end > au_start ? au_end - au_start : 0;
                memset(&frame, 0, sizeof(frame));
                frame.data = data + au_start;
                frame.size = frame_size;
                frame.flags = au_has_keyframe ? PL_FRAME_FLAG_KEYFRAME : PL_FRAME_FLAG_NONE;
                printf("[app][api] pl_session_send_video frame=%llu bytes=%zu flags=0x%x\n",
                       (unsigned long long)(*sent_frames + 1),
                       frame_size,
                       frame.flags);
                pl_result_t rc = pl_session_send_video(session, &frame);
                print_api_result("pl_session_send_video", rc);
                if (rc != PL_OK) {
                    return -1;
                }
                (*sent_frames)++;
                usleep(33000);
                au_open = 0;
                au_has_vcl = 0;
                au_has_keyframe = 0;
            }

            if (!au_open) {
                au_start = start;
                au_open = 1;
            }
            au_end = nalu_end;
            if (is_vcl_nalu(type)) {
                au_has_vcl = 1;
            }
            if (is_keyframe_nalu_type(type)) {
                au_has_keyframe = 1;
            }
        }

        start = next;
        code_size = next_code_size;
    }

    if (au_open && au_has_vcl) {
        pl_video_frame_t frame;
        size_t frame_size = au_end > au_start ? au_end - au_start : 0;
        memset(&frame, 0, sizeof(frame));
        frame.data = data + au_start;
        frame.size = frame_size;
        frame.flags = au_has_keyframe ? PL_FRAME_FLAG_KEYFRAME : PL_FRAME_FLAG_NONE;
        printf("[app][api] pl_session_send_video frame=%llu bytes=%zu flags=0x%x\n",
               (unsigned long long)(*sent_frames + 1),
               frame_size,
               frame.flags);
        pl_result_t rc = pl_session_send_video(session, &frame);
        print_api_result("pl_session_send_video", rc);
        if (rc != PL_OK) {
            return -1;
        }
        (*sent_frames)++;
    }
    printf("[demo] sent_frames=%llu\n", (unsigned long long)*sent_frames);
    return *sent_frames == 0 ? -1 : 0;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s /path/to/input.h264\n", argv[0]);
        return 2;
    }
    const char *input_path = argv[1];
    uint16_t control_port = 0;
    pl_client_t *client = NULL;
    pl_session_t *sender_session = NULL;
    byte_buffer_t input;
    demo_state_t state;
    pl_client_config_t client_config;
    pl_session_config_t sender_config;
    pl_stats_t sender_stats;
    pl_stats_t receiver_stats;
    uint64_t sent_frames = 0;
    int exit_code = 1;

    memset(&input, 0, sizeof(input));
    memset(&state, 0, sizeof(state));
    memset(&client_config, 0, sizeof(client_config));
    memset(&sender_config, 0, sizeof(sender_config));
    memset(&sender_stats, 0, sizeof(sender_stats));
    memset(&receiver_stats, 0, sizeof(receiver_stats));
    pthread_mutex_init(&state.lock, NULL);
    pthread_cond_init(&state.cond, NULL);

    if (load_file(input_path, &input) != 0) {
        goto cleanup;
    }
    printf("[demo] input=%s bytes=%zu\n", input_path, input.size);

    for (int attempt = 0; attempt < 32; ++attempt) {
        control_port = (uint16_t)(45000 + ((getpid() + attempt) % 10000));
        client_config.listen_ip = "127.0.0.1";
        client_config.listen_port = control_port;
        client_config.on_invite = demo_on_invite;
        client_config.on_event = demo_on_event;
        client_config.user_data = &state;

        printf("[app][api] pl_client_init listen=%s:%u\n", client_config.listen_ip, client_config.listen_port);
        pl_result_t init_rc = pl_client_init(&client_config, &client);
        print_api_result("pl_client_init", init_rc);
        if (init_rc == PL_OK) {
            printf("[app][api] pl_client_start\n");
        }
        pl_result_t start_rc = init_rc == PL_OK ? pl_client_start(client) : init_rc;
        if (init_rc == PL_OK) {
            print_api_result("pl_client_start", start_rc);
        }
        if (init_rc == PL_OK && start_rc == PL_OK) {
            break;
        }
        if (client) {
            pl_client_deinit(client);
            client = NULL;
        }
    }
    if (!client) {
        fprintf(stderr, "client start failed after trying 32 local ports\n");
        goto cleanup;
    }

    sender_config.remote_ip = "127.0.0.1";
    sender_config.remote_control_port = control_port;
    sender_config.local_media_port = 0;
    sender_config.video_codec = PL_VIDEO_CODEC_H264;
    sender_config.audio_codec = PL_AUDIO_CODEC_NONE;
    sender_config.on_transfer_event = demo_on_transfer_event;
    sender_config.on_event = demo_on_event;
    sender_config.user_data = &state;
    sender_config.handshake_timeout_ms = 3000;

    printf("[app][api] pl_session_create remote=%s:%u timeout_ms=3000\n",
           sender_config.remote_ip,
           sender_config.remote_control_port);
    pl_result_t create_rc = pl_session_create(client, &sender_config, 3000, &sender_session);
    print_api_result("pl_session_create", create_rc);
    if (create_rc != PL_OK) {
        goto cleanup;
    }
    printf("[demo] wait on_invite/accept\n");
    if (wait_for_receiver_session(&state) != 0) {
        fprintf(stderr, "receiver session was not accepted\n");
        goto cleanup;
    }
    printf("[demo] wait PL_TRANSFER_EVENT_READY\n");
    if (wait_for_ready_events(&state, 2) != 0) {
        fprintf(stderr, "PulseLink transfer path did not become ready\n");
        goto cleanup;
    }

    printf("[demo] send Annex-B H264 frames\n");
    if (send_annexb_file(sender_session, input.data, input.size, &sent_frames) != 0) {
        fprintf(stderr, "send Annex-B H264 failed\n");
        goto cleanup;
    }
    printf("[demo] wait receiver frames=%llu\n", (unsigned long long)sent_frames);
    if (wait_for_received_frames(&state, sent_frames) != 0) {
        fprintf(stderr, "timed out waiting for receiver frames\n");
        goto cleanup;
    }

    printf("[app][api] pl_session_get_stats sender\n");
    (void)pl_session_get_stats(sender_session, &sender_stats);
    if (state.receiver_session != NULL) {
        printf("[app][api] pl_session_get_stats receiver\n");
        (void)pl_session_get_stats(state.receiver_session, &receiver_stats);
    }

    pthread_mutex_lock(&state.lock);
    printf("input=%s\n", input_path);
    printf("sent_frames=%llu\n", (unsigned long long)sent_frames);
    printf("received_frames=%llu\n", (unsigned long long)state.received_frames);
    printf("received_bytes=%llu\n", (unsigned long long)state.received_bytes);
    pthread_mutex_unlock(&state.lock);
    printf("sender_stats packets=%llu frames=%llu bytes=%llu\n",
           (unsigned long long)sender_stats.packets_sent,
           (unsigned long long)sender_stats.frames_sent,
           (unsigned long long)sender_stats.bytes_sent);
    printf("receiver_stats packets=%llu frames=%llu bytes=%llu dropped=%llu lost=%llu\n",
           (unsigned long long)receiver_stats.packets_received,
           (unsigned long long)receiver_stats.frames_received,
           (unsigned long long)receiver_stats.bytes_received,
           (unsigned long long)receiver_stats.frames_dropped,
           (unsigned long long)receiver_stats.packets_lost);
    exit_code = 0;

cleanup:
    if (sender_session != NULL) {
        pl_result_t close_rc;
        printf("[app][api] pl_session_close sender\n");
        close_rc = pl_session_close(sender_session);
        print_api_result("pl_session_close sender", close_rc);
        printf("[app][api] pl_session_release sender\n");
        pl_session_release(sender_session);
    }
    if (state.receiver_session != NULL) {
        pl_result_t close_rc;
        printf("[app][api] pl_session_close receiver\n");
        close_rc = pl_session_close(state.receiver_session);
        print_api_result("pl_session_close receiver", close_rc);
        printf("[app][api] pl_session_release receiver\n");
        pl_session_release(state.receiver_session);
    }
    if (client != NULL) {
        pl_result_t stop_rc;
        printf("[app][api] pl_client_stop\n");
        stop_rc = pl_client_stop(client);
        print_api_result("pl_client_stop", stop_rc);
        printf("[app][api] pl_client_deinit\n");
        pl_client_deinit(client);
    }
    free(input.data);
    pthread_cond_destroy(&state.cond);
    pthread_mutex_destroy(&state.lock);
    return exit_code;
}
