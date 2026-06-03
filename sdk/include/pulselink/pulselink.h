#ifndef PULSELINK_PULSELINK_H
#define PULSELINK_PULSELINK_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#define PL_API __declspec(dllexport)
#else
#define PL_API __attribute__((visibility("default")))
#endif

#ifndef PULSELINK_VERSION_MAJOR
#define PULSELINK_VERSION_MAJOR 0
#endif

#ifndef PULSELINK_VERSION_MINOR
#define PULSELINK_VERSION_MINOR 0
#endif

#ifndef PULSELINK_VERSION_PATCH
#define PULSELINK_VERSION_PATCH 0
#endif

#ifndef PULSELINK_VERSION
#define PULSELINK_VERSION "0.0.0"
#endif

#ifndef PULSELINK_RESULT_DEFINED
#define PULSELINK_RESULT_DEFINED
typedef enum pl_result {
    PL_OK = 0,
    PL_ERROR_INVALID_ARGUMENT = -1,
    PL_ERROR_UNSUPPORTED = -2,
    PL_ERROR_IO = -3,
    PL_ERROR_NOT_READY = -4,
    PL_ERROR_INVITE_TIMEOUT = -5,
    PL_ERROR_PROTOCOL = -6,
    PL_ERROR_REJECTED = -7,
    PL_ERROR_CLOSED = -8,
    PL_ERROR_MEDIA_TIMEOUT = -9,
    PL_ERROR_FRAME_DROPPED = -11
} pl_result_t;
#endif

typedef struct pl_client pl_client_t;
typedef struct pl_session pl_session_t;

typedef enum pl_video_codec {
    PL_VIDEO_CODEC_NONE = 0,
    PL_VIDEO_CODEC_H264 = 1,
    PL_VIDEO_CODEC_H265 = 2
} pl_video_codec_t;

typedef enum pl_audio_codec {
    PL_AUDIO_CODEC_NONE = 0,
    PL_AUDIO_CODEC_AAC = 1,
    PL_AUDIO_CODEC_OPUS = 2,
    PL_AUDIO_CODEC_PCM_S16LE = 3
} pl_audio_codec_t;

typedef enum pl_media_type {
    PL_MEDIA_TYPE_VIDEO = 1,
    PL_MEDIA_TYPE_AUDIO = 2
} pl_media_type_t;

typedef enum pl_frame_flags {
    PL_FRAME_FLAG_NONE = 0,
    PL_FRAME_FLAG_KEYFRAME = 1u << 0
} pl_frame_flags_t;

typedef enum pl_transport_protocol {
    PL_TRANSPORT_PROTOCOL_UDP = 1,
    PL_TRANSPORT_PROTOCOL_TCP = 2
} pl_transport_protocol_t;

typedef enum pl_event_type {
    PL_EVENT_STATE_CHANGED = 1,
    PL_EVENT_HANDSHAKE_TIMEOUT = 2,
    PL_EVENT_PROTOCOL_MISMATCH = 3,
    PL_EVENT_PEER_READY = 4,
    PL_EVENT_PEER_CLOSED = 5,
    PL_EVENT_PACKET_LOSS = 6,
    PL_EVENT_SOCKET_ERROR = 7,
    PL_EVENT_FRAME_DROPPED = 8
} pl_event_type_t;

typedef enum pl_transfer_event_type {
    PL_TRANSFER_EVENT_READY = 1,
    PL_TRANSFER_EVENT_MEDIA_TIMEOUT = 2,
    PL_TRANSFER_EVENT_SOCKET_ERROR = 3,
    PL_TRANSFER_EVENT_PACKET_LOSS = 4,
    PL_TRANSFER_EVENT_FRAME_DROPPED = 5,
    PL_TRANSFER_EVENT_PEER_CLOSED = 6
} pl_transfer_event_type_t;

typedef enum pl_send_mode {
    PL_SEND_MODE_DIRECT = 0,
    PL_SEND_MODE_ASYNC = 1
} pl_send_mode_t;

typedef enum pl_session_state {
    PL_SESSION_STATE_PENDING = 1,
    PL_SESSION_STATE_STARTING = 2,
    PL_SESSION_STATE_HANDSHAKING = 3,
    PL_SESSION_STATE_READY = 4,
    PL_SESSION_STATE_CLOSING = 5,
    PL_SESSION_STATE_CLOSED = 6,
    PL_SESSION_STATE_FAILED = 7
} pl_session_state_t;

typedef struct pl_stats {
    uint64_t packets_sent;
    uint64_t packets_received;
    uint64_t frames_sent;
    uint64_t frames_received;
    uint64_t packets_lost;
    uint64_t frames_dropped;
    uint64_t bytes_sent;
    uint64_t bytes_received;
} pl_stats_t;

typedef struct pl_transport_info {
    pl_transport_protocol_t protocol;
    const char *ip;
    uint16_t port;
} pl_transport_info_t;

typedef struct pl_session_info {
    const char *session_id;
    const char *uid;
    pl_transport_info_t transport;
    pl_video_codec_t video_codec;
    pl_audio_codec_t audio_codec;
    uint32_t pcm_sample_rate;
    uint8_t pcm_channels;
} pl_session_info_t;

typedef struct pl_video_frame {
    const uint8_t *data;
    size_t size;
    uint64_t pts_us;
    uint32_t flags;
} pl_video_frame_t;

typedef struct pl_audio_frame {
    const uint8_t *data;
    size_t size;
    uint64_t pts_us;
    uint32_t flags;
} pl_audio_frame_t;

typedef struct pl_frame {
    pl_media_type_t media_type;
    uint32_t codec;
    const uint8_t *data;
    size_t size;
    uint64_t pts_us;
    uint32_t flags;
} pl_frame_t;

typedef void (*pl_frame_callback_t)(void *user_data,
                                    pl_session_t *session,
                                    const pl_frame_t *frame);

typedef void (*pl_event_callback_t)(void *user_data,
                                     pl_event_type_t type,
                                     int code);

typedef void (*pl_client_on_invite_t)(void *user_data,
                                        pl_session_t *session,
                                        const pl_session_info_t *remote_info);

typedef void (*pl_session_on_remote_accept_t)(void *user_data,
                                               pl_session_t *session,
                                               const pl_session_info_t *remote_info);

typedef void (*pl_session_on_remote_reject_t)(void *user_data,
                                               pl_session_t *session,
                                               int reason,
                                               const pl_session_info_t *remote_info);

typedef void (*pl_session_on_invite_timeout_t)(void *user_data,
                                                pl_session_t *session);

typedef void (*pl_session_on_remote_close_t)(void *user_data,
                                              pl_session_t *session,
                                              int reason,
                                              const pl_session_info_t *remote_info);

typedef void (*pl_session_on_signaling_disconnect_t)(void *user_data,
                                                      pl_session_t *session,
                                                      pl_result_t result,
                                                      int code);

typedef void (*pl_transfer_event_callback_t)(void *user_data,
                                              pl_session_t *session,
                                              pl_transfer_event_type_t type,
                                              pl_result_t result,
                                              int code);

typedef struct pl_client_config {
    const char *listen_ip;
    /* 0 means dial-only: the client can create outgoing sessions without listening. */
    uint16_t listen_port;
    pl_client_on_invite_t on_invite;
    pl_event_callback_t on_event;
    void *user_data;
} pl_client_config_t;

typedef struct pl_session_config {
    const char *session_id;
    const char *uid;
    const char *remote_ip;
    uint16_t remote_control_port;
    pl_transport_info_t local_transport;
    uint16_t local_media_port;
    pl_video_codec_t video_codec;
    pl_audio_codec_t audio_codec;
    uint32_t pcm_sample_rate;
    uint8_t pcm_channels;
    pl_frame_callback_t on_frame;
    pl_session_on_remote_accept_t on_remote_accept;
    pl_session_on_remote_reject_t on_remote_reject;
    pl_session_on_invite_timeout_t on_invite_timeout;
    pl_session_on_remote_close_t on_remote_close;
    pl_session_on_signaling_disconnect_t on_signaling_disconnect;
    pl_transfer_event_callback_t on_transfer_event;
    pl_event_callback_t on_event;
    void *user_data;
    uint32_t handshake_timeout_ms;
    pl_send_mode_t send_mode;
} pl_session_config_t;

PL_API const char *pl_get_version(void);
PL_API pl_result_t pl_client_init(const pl_client_config_t *config,
                                     pl_client_t **out);
PL_API pl_result_t pl_client_start(pl_client_t *client);
PL_API pl_result_t pl_client_stop(pl_client_t *client);
PL_API void pl_client_deinit(pl_client_t *client);

PL_API pl_result_t pl_session_create(pl_client_t *client,
                                        const pl_session_config_t *config,
                                        uint32_t timeout_ms,
                                        pl_session_t **out);
PL_API pl_result_t pl_session_accept(pl_session_t *session,
                                        const pl_session_config_t *config);
PL_API pl_result_t pl_session_reject(pl_session_t *session, int reason);
PL_API pl_session_state_t pl_session_get_state(pl_session_t *session);
PL_API pl_result_t pl_session_send_video(pl_session_t *session,
                                         const pl_video_frame_t *frame);
PL_API pl_result_t pl_session_send_audio(pl_session_t *session,
                                         const pl_audio_frame_t *frame);
PL_API pl_result_t pl_session_get_stats(pl_session_t *session,
                                           pl_stats_t *out);
PL_API pl_result_t pl_session_close(pl_session_t *session);
PL_API void pl_session_release(pl_session_t *session);

#ifdef __cplusplus
}
#endif

#endif
