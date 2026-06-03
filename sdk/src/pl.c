#include "pl_internal.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

const char *pl_get_version(void) {
    return PULSELINK_VERSION;
}

uint32_t pl_monotonic_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

uint32_t pl_make_ssrc(uint32_t salt) {
    return 0x52544300u ^ pl_monotonic_ms() ^ salt;
}

uint32_t pl_make_session_id(void) {
    return 0x53450000u ^ pl_monotonic_ms() ^ (uint32_t)getpid();
}

void pl_copy_string(char *dst, size_t capacity, const char *src) {
    if (!dst || capacity == 0) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, capacity, "%s", src);
}

int pl_fill_addr(const char *ip, uint16_t port, struct sockaddr_in *addr) {
    memset(addr, 0, sizeof(*addr));
    addr->sin_family = AF_INET;
    addr->sin_port = htons(port);
    if (inet_pton(AF_INET, ip && ip[0] ? ip : "0.0.0.0", &addr->sin_addr) != 1) {
        return -1;
    }
    return 0;
}

uint16_t pl_socket_port(int fd) {
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    if (getsockname(fd, (struct sockaddr *)&addr, &len) != 0) {
        return 0;
    }
    return ntohs(addr.sin_port);
}

const char *pl_protocol_name(pl_transport_protocol_t protocol) {
    return protocol == PL_TRANSPORT_PROTOCOL_TCP ? "tcp" : "udp";
}

pl_transport_protocol_t pl_parse_protocol_name(const char *protocol) {
    if (protocol && strcmp(protocol, "tcp") == 0) {
        return PL_TRANSPORT_PROTOCOL_TCP;
    }
    return PL_TRANSPORT_PROTOCOL_UDP;
}

pl_transport_protocol_t pl_config_protocol(const pl_session_config_t *config) {
    return config->local_transport.protocol ? config->local_transport.protocol
                                            : PL_TRANSPORT_PROTOCOL_UDP;
}

uint16_t pl_config_media_port(const pl_session_config_t *config) {
    return config->local_transport.port ? config->local_transport.port : config->local_media_port;
}

const char *pl_config_transport_ip(const pl_session_config_t *config) {
    return (config->local_transport.ip && config->local_transport.ip[0])
               ? config->local_transport.ip
               : "0.0.0.0";
}

void pl_set_local_identity(pl_session_t *session, const pl_session_config_t *config) {
    if (config->session_id && config->session_id[0]) {
        pl_copy_string(session->local_session_id, sizeof(session->local_session_id), config->session_id);
    } else if (session->remote_session_id[0]) {
        pl_copy_string(session->local_session_id, sizeof(session->local_session_id),
                        session->remote_session_id);
    } else if (!session->local_session_id[0]) {
        snprintf(session->local_session_id, sizeof(session->local_session_id), "%u", session->session_id);
    }
    pl_copy_string(session->local_uid, sizeof(session->local_uid), config->uid);
    pl_copy_string(session->local_transport_ip, sizeof(session->local_transport_ip),
                    pl_config_transport_ip(config));
}

void pl_update_remote_info(pl_session_t *session) {
    session->remote_info.session_id = session->remote_session_id;
    session->remote_info.uid = session->remote_uid;
    session->remote_info.transport.protocol =
        session->remote_info.transport.protocol ? session->remote_info.transport.protocol
                                                : PL_TRANSPORT_PROTOCOL_UDP;
    session->remote_info.transport.ip = session->remote_transport_ip;
    session->remote_info.transport.port = session->remote_media_port;
    session->remote_info.video_codec = session->peer_video_codec;
    session->remote_info.audio_codec = session->peer_audio_codec;
}

void pl_emit_event(pl_session_t *session, pl_event_type_t type, int code) {
    if (session->config.on_event) {
        session->config.on_event(session->config.user_data, type, code);
    }
}

void pl_emit_transfer_event(pl_session_t *session,
                             pl_transfer_event_type_t type,
                             pl_result_t reason,
                             int code) {
    if (session->config.on_transfer_event) {
        session->config.on_transfer_event(session->config.user_data, session, type, reason, code);
    }
}

void pl_emit_invite_timeout(pl_session_t *session) {
    int should_emit = 0;
    pthread_mutex_lock(&session->lock);
    if (!session->timeout_emitted) {
        session->timeout_emitted = 1;
        should_emit = 1;
    }
    pthread_mutex_unlock(&session->lock);
    if (should_emit && session->config.on_invite_timeout) {
        session->config.on_invite_timeout(session->config.user_data, session);
    }
}

void pl_emit_remote_close(pl_session_t *session, int reason) {
    int should_emit = 0;
    pthread_mutex_lock(&session->lock);
    if (!session->remote_close_emitted) {
        session->remote_close_emitted = 1;
        should_emit = 1;
    }
    pthread_mutex_unlock(&session->lock);
    if (!should_emit) {
        return;
    }
    if (session->config.on_remote_close) {
        session->config.on_remote_close(session->config.user_data, session,
                                        reason, &session->remote_info);
    }
    pl_emit_transfer_event(session, PL_TRANSFER_EVENT_PEER_CLOSED, PL_OK, reason);
    pl_emit_event(session, PL_EVENT_PEER_CLOSED, reason);
}

void pl_emit_signaling_disconnect(pl_session_t *session, pl_result_t result, int code) {
    int should_emit = 0;
    pthread_mutex_lock(&session->lock);
    if (!session->signaling_disconnect_emitted) {
        session->signaling_disconnect_emitted = 1;
        should_emit = 1;
    }
    pthread_mutex_unlock(&session->lock);
    if (!should_emit) {
        return;
    }
    if (session->config.on_signaling_disconnect) {
        session->config.on_signaling_disconnect(session->config.user_data, session, result, code);
    }
    pl_emit_event(session, PL_EVENT_SOCKET_ERROR, code);
}

void pl_set_state(pl_session_t *session, pl_session_state_t state) {
    pthread_mutex_lock(&session->lock);
    if (session->state != state) {
        session->state = state;
        pthread_cond_broadcast(&session->cond);
        pthread_mutex_unlock(&session->lock);
        pl_emit_event(session, PL_EVENT_STATE_CHANGED, (int)state);
        if (state == PL_SESSION_STATE_READY) {
            pl_emit_event(session, PL_EVENT_PEER_READY, 0);
        }
        return;
    }
    pthread_mutex_unlock(&session->lock);
}

void pl_set_failure(pl_session_t *session, pl_result_t reason) {
    pthread_mutex_lock(&session->lock);
    session->failure_reason = reason;
    pthread_mutex_unlock(&session->lock);
    pl_set_state(session, PL_SESSION_STATE_FAILED);
}

void pl_set_closed_with_reason(pl_session_t *session, pl_result_t reason) {
    pthread_mutex_lock(&session->lock);
    session->failure_reason = reason;
    pthread_mutex_unlock(&session->lock);
    pl_set_state(session, PL_SESSION_STATE_CLOSED);
}

pl_session_state_t pl_get_state_locked(pl_session_t *session) {
    pl_session_state_t state;
    pthread_mutex_lock(&session->lock);
    state = session->state;
    pthread_mutex_unlock(&session->lock);
    return state;
}

int pl_is_local_closing(pl_session_t *session) {
    pl_session_state_t state = pl_get_state_locked(session);
    return state == PL_SESSION_STATE_CLOSING || state == PL_SESSION_STATE_CLOSED;
}

void pl_stats_add_sent(pl_session_t *session, size_t bytes, uint64_t frames, uint64_t packets) {
    pthread_mutex_lock(&session->lock);
    session->stats.bytes_sent += bytes;
    session->stats.frames_sent += frames;
    session->stats.packets_sent += packets;
    pthread_mutex_unlock(&session->lock);
}

void pl_stats_add_received(pl_session_t *session, size_t bytes, int frame_ready) {
    pthread_mutex_lock(&session->lock);
    session->stats.bytes_received += bytes;
    session->stats.packets_received++;
    if (frame_ready) {
        session->stats.frames_received++;
    }
    pthread_mutex_unlock(&session->lock);
}

void pl_stats_add_drop(pl_session_t *session) {
    pthread_mutex_lock(&session->lock);
    session->stats.frames_dropped++;
    session->stats.packets_lost++;
    pthread_mutex_unlock(&session->lock);
}

pl_session_t *pl_session_alloc(void) {
    pl_session_t *session = (pl_session_t *)calloc(1, sizeof(*session));
    if (!session) {
        return NULL;
    }
    session->control_fd = -1;
    session->socket_fd = -1;
    session->session_id = pl_make_session_id();
    session->video_ssrc = pl_make_ssrc(0x1111u);
    session->audio_ssrc = pl_make_ssrc(0x2222u);
    session->state = PL_SESSION_STATE_PENDING;
    session->failure_reason = PL_OK;
    pthread_mutex_init(&session->lock, NULL);
    pthread_mutex_init(&session->control_lock, NULL);
    pthread_mutex_init(&session->send_api_lock, NULL);
    pthread_mutex_init(&session->send_lock, NULL);
    pthread_cond_init(&session->cond, NULL);
    pthread_cond_init(&session->send_cond, NULL);
    pl_h264_reassembler_init(&session->h264_rx);
    return session;
}

pl_result_t pl_validate_session_config(const pl_session_config_t *config, int dialer) {
    if (!config) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    if (dialer && (!config->remote_ip || config->remote_control_port == 0)) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    if (pl_config_protocol(config) != PL_TRANSPORT_PROTOCOL_UDP) {
        return PL_ERROR_UNSUPPORTED;
    }
    if (config->video_codec != PL_VIDEO_CODEC_NONE &&
        config->video_codec != PL_VIDEO_CODEC_H264 &&
        config->video_codec != PL_VIDEO_CODEC_H265) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    if (config->audio_codec != PL_AUDIO_CODEC_NONE &&
        pl_audio_payload_type(config->audio_codec) == 0) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    if (config->send_mode != PL_SEND_MODE_DIRECT &&
        config->send_mode != PL_SEND_MODE_ASYNC) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    return PL_OK;
}
