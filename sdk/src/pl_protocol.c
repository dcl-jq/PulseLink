#include "pl_internal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int json_get_string(const char *json, const char *key, char *out, size_t out_size) {
    char pattern[64];
    const char *p;
    const char *end;
    size_t len;
    snprintf(pattern, sizeof(pattern), "\"%s\":\"", key);
    p = strstr(json, pattern);
    if (!p) {
        return -1;
    }
    p += strlen(pattern);
    end = strchr(p, '"');
    if (!end) {
        return -1;
    }
    len = (size_t)(end - p);
    if (len >= out_size) {
        len = out_size - 1;
    }
    memcpy(out, p, len);
    out[len] = '\0';
    return 0;
}

static int json_get_uint(const char *json, const char *key, unsigned *out) {
    char pattern[64];
    const char *p;
    char *end = NULL;
    snprintf(pattern, sizeof(pattern), "\"%s\":", key);
    p = strstr(json, pattern);
    if (!p) {
        return -1;
    }
    p += strlen(pattern);
    errno = 0;
    *out = (unsigned)strtoul(p, &end, 10);
    return errno == 0 && end != p ? 0 : -1;
}

int pl_protocol_get_type(const char *line, char *type, size_t type_size) {
    return json_get_string(line, "type", type, type_size);
}

pl_result_t pl_signaling_send_offer(pl_session_t *session) {
    char line[PL_CONTROL_LINE_MAX];
    uint16_t local_port = pl_socket_port(session->socket_fd);
    int n;

    pl_set_local_identity(session, &session->config);
    n = snprintf(line, sizeof(line),
                 "{\"type\":\"offer\",\"version\":1,\"session_id\":\"%s\","
                 "\"uid\":\"%s\",\"transport\":{\"protocol\":\"%s\","
                 "\"ip\":\"%s\",\"port\":%u},\"media\":{\"video_codec\":%d,"
                 "\"audio_codec\":%d,\"pcm_sample_rate\":%u,\"pcm_channels\":%u}}\n",
                 session->local_session_id, session->local_uid,
                 pl_protocol_name(pl_config_protocol(&session->config)),
                 session->local_transport_ip, (unsigned)local_port,
                 (int)session->config.video_codec, (int)session->config.audio_codec,
                 session->config.pcm_sample_rate,
                 (unsigned)session->config.pcm_channels);
    if (n <= 0 || (size_t)n >= sizeof(line) ||
        pl_tcp_send_all(session->control_fd, line, (size_t)n) != 0) {
        return PL_ERROR_IO;
    }
    return PL_OK;
}

pl_result_t pl_signaling_send_answer(pl_session_t *session) {
    char line[PL_CONTROL_LINE_MAX];
    uint16_t local_port = pl_socket_port(session->socket_fd);
    int n;

    pl_set_local_identity(session, &session->config);
    n = snprintf(line, sizeof(line),
                 "{\"type\":\"answer\",\"version\":1,\"session_id\":\"%s\","
                 "\"uid\":\"%s\",\"accepted\":true,\"transport\":{\"protocol\":\"%s\","
                 "\"ip\":\"%s\",\"port\":%u},\"media\":{\"video_codec\":%d,"
                 "\"audio_codec\":%d,\"pcm_sample_rate\":%u,\"pcm_channels\":%u}}\n",
                 session->local_session_id, session->local_uid,
                 pl_protocol_name(pl_config_protocol(&session->config)),
                 session->local_transport_ip, (unsigned)local_port,
                 (int)session->config.video_codec, (int)session->config.audio_codec,
                 session->config.pcm_sample_rate,
                 (unsigned)session->config.pcm_channels);
    if (n <= 0 || (size_t)n >= sizeof(line) ||
        pl_tcp_send_all(session->control_fd, line, (size_t)n) != 0) {
        return PL_ERROR_IO;
    }
    return PL_OK;
}

pl_result_t pl_signaling_send_reject(pl_session_t *session, int reason) {
    char line[PL_CONTROL_LINE_MAX];
    int n;

    pl_set_local_identity(session, &session->config);
    n = snprintf(line, sizeof(line),
                 "{\"type\":\"answer\",\"version\":1,\"session_id\":\"%s\","
                 "\"uid\":\"%s\",\"accepted\":false,\"reason\":%d}\n",
                 session->local_session_id, session->local_uid, reason);
    if (n <= 0 || (size_t)n >= sizeof(line) ||
        pl_tcp_send_all(session->control_fd, line, (size_t)n) != 0) {
        return PL_ERROR_IO;
    }
    return PL_OK;
}

pl_result_t pl_signaling_send_close(pl_session_t *session, int reason) {
    char line[PL_CONTROL_LINE_MAX];
    int n;
    pl_result_t result = PL_OK;

    if (!session || session->control_fd < 0) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    pthread_mutex_lock(&session->control_lock);
    if (session->close_sent) {
        pthread_mutex_unlock(&session->control_lock);
        return PL_OK;
    }
    pl_set_local_identity(session, &session->config);
    n = snprintf(line, sizeof(line),
                 "{\"type\":\"close\",\"version\":1,\"session_id\":\"%s\","
                 "\"uid\":\"%s\",\"reason\":%d}\n",
                 session->local_session_id, session->local_uid, reason);
    if (n <= 0 || (size_t)n >= sizeof(line) ||
        pl_tcp_send_all(session->control_fd, line, (size_t)n) != 0) {
        result = PL_ERROR_IO;
    } else {
        session->close_sent = 1;
    }
    pthread_mutex_unlock(&session->control_lock);
    return result;
}

pl_result_t pl_protocol_parse_offer(const char *line, pl_session_t *session) {
    char type[16];
    char protocol[16];
    unsigned video;
    unsigned audio;
    unsigned pcm_rate;
    unsigned pcm_channels;
    unsigned media_port;
    if (json_get_string(line, "type", type, sizeof(type)) != 0 ||
        strcmp(type, "offer") != 0 ||
        json_get_string(line, "session_id", session->remote_session_id,
                        sizeof(session->remote_session_id)) != 0 ||
        json_get_string(line, "uid", session->remote_uid, sizeof(session->remote_uid)) != 0 ||
        json_get_string(line, "protocol", protocol, sizeof(protocol)) != 0 ||
        json_get_string(line, "ip", session->remote_transport_ip,
                        sizeof(session->remote_transport_ip)) != 0 ||
        json_get_uint(line, "port", &media_port) != 0 ||
        json_get_uint(line, "video_codec", &video) != 0 ||
        json_get_uint(line, "audio_codec", &audio) != 0 ||
        json_get_uint(line, "pcm_sample_rate", &pcm_rate) != 0 ||
        json_get_uint(line, "pcm_channels", &pcm_channels) != 0) {
        return PL_ERROR_PROTOCOL;
    }
    if (media_port == 0 || pl_parse_protocol_name(protocol) != PL_TRANSPORT_PROTOCOL_UDP) {
        return PL_ERROR_PROTOCOL;
    }
    session->peer_video_codec = (pl_video_codec_t)video;
    session->peer_audio_codec = (pl_audio_codec_t)audio;
    session->remote_media_port = (uint16_t)media_port;
    session->remote_info.transport.protocol = pl_parse_protocol_name(protocol);
    session->config.pcm_sample_rate = pcm_rate;
    session->config.pcm_channels = (uint8_t)pcm_channels;
    pl_update_remote_info(session);
    return PL_OK;
}

pl_result_t pl_protocol_parse_answer(const char *line, pl_session_t *session) {
    char type[16];
    char session_id[PL_ID_MAX];
    char protocol[16];
    unsigned video;
    unsigned audio;
    unsigned pcm_rate;
    unsigned pcm_channels;
    unsigned media_port;
    unsigned reason;
    if (json_get_string(line, "type", type, sizeof(type)) != 0 ||
        strcmp(type, "answer") != 0 ||
        json_get_string(line, "session_id", session_id, sizeof(session_id)) != 0 ||
        strcmp(session_id, session->local_session_id) != 0) {
        return PL_ERROR_PROTOCOL;
    }
    pl_copy_string(session->remote_session_id, sizeof(session->remote_session_id), session_id);
    if (strstr(line, "\"accepted\":false") != NULL) {
        if (json_get_string(line, "uid", session->remote_uid, sizeof(session->remote_uid)) != 0) {
            session->remote_uid[0] = '\0';
        }
        if (json_get_uint(line, "reason", &reason) != 0) {
            reason = 0;
        }
        session->reject_reason = (int)reason;
        pl_update_remote_info(session);
        return PL_ERROR_REJECTED;
    }
    if (strstr(line, "\"accepted\":true") == NULL ||
        json_get_string(line, "uid", session->remote_uid, sizeof(session->remote_uid)) != 0 ||
        json_get_string(line, "protocol", protocol, sizeof(protocol)) != 0 ||
        json_get_string(line, "ip", session->remote_transport_ip,
                        sizeof(session->remote_transport_ip)) != 0 ||
        json_get_uint(line, "port", &media_port) != 0 ||
        json_get_uint(line, "video_codec", &video) != 0 ||
        json_get_uint(line, "audio_codec", &audio) != 0 ||
        json_get_uint(line, "pcm_sample_rate", &pcm_rate) != 0 ||
        json_get_uint(line, "pcm_channels", &pcm_channels) != 0) {
        return PL_ERROR_PROTOCOL;
    }
    if (media_port == 0 || pl_parse_protocol_name(protocol) != PL_TRANSPORT_PROTOCOL_UDP) {
        return PL_ERROR_PROTOCOL;
    }
    session->peer_video_codec = (pl_video_codec_t)video;
    session->peer_audio_codec = (pl_audio_codec_t)audio;
    session->remote_media_port = (uint16_t)media_port;
    session->remote_info.transport.protocol = pl_parse_protocol_name(protocol);
    session->remote_info.pcm_sample_rate = pcm_rate;
    session->remote_info.pcm_channels = (uint8_t)pcm_channels;
    pl_update_remote_info(session);
    return PL_OK;
}

pl_result_t pl_protocol_parse_close(const char *line, pl_session_t *session, int *reason_out) {
    char type[16];
    char session_id[PL_ID_MAX];
    char uid[PL_ID_MAX];
    unsigned reason = 0;

    if (json_get_string(line, "type", type, sizeof(type)) != 0 ||
        strcmp(type, "close") != 0 ||
        json_get_string(line, "session_id", session_id, sizeof(session_id)) != 0) {
        return PL_ERROR_PROTOCOL;
    }
    if (session->local_session_id[0] && strcmp(session_id, session->local_session_id) != 0 &&
        session->remote_session_id[0] && strcmp(session_id, session->remote_session_id) != 0) {
        return PL_ERROR_PROTOCOL;
    }
    if (json_get_string(line, "uid", uid, sizeof(uid)) == 0 && uid[0]) {
        pl_copy_string(session->remote_uid, sizeof(session->remote_uid), uid);
        pl_update_remote_info(session);
    }
    if (json_get_uint(line, "reason", &reason) != 0) {
        reason = 0;
    }
    if (reason_out) {
        *reason_out = (int)reason;
    }
    return PL_OK;
}
