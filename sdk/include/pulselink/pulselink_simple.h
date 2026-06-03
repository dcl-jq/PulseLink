#ifndef PULSELINK_PULSELINK_SIMPLE_H
#define PULSELINK_PULSELINK_SIMPLE_H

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

typedef struct pl_simple_server pl_simple_server_t;
typedef struct pl_simple_client pl_simple_client_t;

typedef enum pl_simple_frame_type {
    PL_SIMPLE_FRAME_H264 = 1,
    PL_SIMPLE_FRAME_PCM_S16LE = 2
} pl_simple_frame_type_t;

typedef enum pl_simple_disconnect_reason {
    PL_SIMPLE_DISCONNECT_REMOTE_CLOSE = 1,
    PL_SIMPLE_DISCONNECT_SIGNALING = 2,
    PL_SIMPLE_DISCONNECT_MEDIA_TIMEOUT = 3,
    PL_SIMPLE_DISCONNECT_SOCKET_ERROR = 4,
    PL_SIMPLE_DISCONNECT_PEER_CLOSED = 5,
    PL_SIMPLE_DISCONNECT_REPLACED = 6
} pl_simple_disconnect_reason_t;

typedef struct pl_simple_frame {
    pl_simple_frame_type_t type;
    const uint8_t *data;
    size_t size;
    uint64_t pts_us;
    int keyframe;
} pl_simple_frame_t;

typedef void (*pl_simple_on_connected_t)(void *user_data);
typedef void (*pl_simple_on_frame_t)(void *user_data,
                                     const pl_simple_frame_t *frame);
typedef void (*pl_simple_on_disconnected_t)(void *user_data, int reason);

typedef struct pl_simple_callbacks {
    pl_simple_on_connected_t on_connected;
    pl_simple_on_frame_t on_frame;
    pl_simple_on_disconnected_t on_disconnected;
    void *user_data;
} pl_simple_callbacks_t;

PL_API pl_result_t pl_simple_server_start(uint16_t listen_port,
                                          const pl_simple_callbacks_t *callbacks,
                                          pl_simple_server_t **out_server);
PL_API pl_result_t pl_simple_server_send_h264(pl_simple_server_t *server,
                                               const uint8_t *data,
                                               size_t size,
                                               uint64_t pts_us,
                                               int keyframe);
PL_API pl_result_t pl_simple_server_send_pcm_s16le(pl_simple_server_t *server,
                                                   const uint8_t *data,
                                                   size_t size,
                                                   uint64_t pts_us);
PL_API pl_result_t pl_simple_server_disconnect(pl_simple_server_t *server);
PL_API pl_result_t pl_simple_server_stop(pl_simple_server_t *server);

PL_API pl_result_t pl_simple_client_connect(const char *server_ip,
                                            uint16_t server_port,
                                            const pl_simple_callbacks_t *callbacks,
                                            pl_simple_client_t **out_client);
PL_API pl_result_t pl_simple_client_send_h264(pl_simple_client_t *client,
                                               const uint8_t *data,
                                               size_t size,
                                               uint64_t pts_us,
                                               int keyframe);
PL_API pl_result_t pl_simple_client_send_pcm_s16le(pl_simple_client_t *client,
                                                   const uint8_t *data,
                                                   size_t size,
                                                   uint64_t pts_us);
PL_API pl_result_t pl_simple_client_disconnect(pl_simple_client_t *client);

#ifdef __cplusplus
}
#endif

#endif
