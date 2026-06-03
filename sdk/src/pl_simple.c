#include "pulselink/pulselink_simple.h"

#include "pulselink/pulselink.h"

#include <arpa/inet.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define PL_SIMPLE_DEFAULT_IP "0.0.0.0"
#define PL_SIMPLE_SERVER_UID "server"
#define PL_SIMPLE_CLIENT_UID "client"
#define PL_SIMPLE_HANDSHAKE_TIMEOUT_MS 3000u
#define PL_SIMPLE_PCM_SAMPLE_RATE 48000u
#define PL_SIMPLE_PCM_CHANNELS 1u
#define PL_SIMPLE_PCM_BYTES_PER_SAMPLE 2u
#define PL_SIMPLE_PCM_MAX_CHUNK_BYTES 960u

struct pl_simple_server {
    pl_client_t *client;
    pl_session_t *session;
    pl_simple_callbacks_t callbacks;
    pthread_mutex_t lock;
    int connected;
    pl_session_t *disconnect_notified_session;
};

struct pl_simple_client {
    pl_client_t *client;
    pl_session_t *session;
    pl_simple_callbacks_t callbacks;
    char session_id[32];
    int connected;
    pl_session_t *disconnect_notified_session;
};

static void simple_session_config(pl_session_config_t *config,
                                  const char *session_id,
                                  const char *uid,
                                  const char *remote_ip,
                                  uint16_t remote_control_port,
                                  pl_frame_callback_t on_frame,
                                  pl_transfer_event_callback_t on_transfer_event,
                                  pl_session_on_remote_close_t on_remote_close,
                                  pl_session_on_signaling_disconnect_t on_signaling_disconnect,
                                  void *user_data) {
    memset(config, 0, sizeof(*config));
    config->session_id = session_id;
    config->uid = uid;
    config->remote_ip = remote_ip;
    config->remote_control_port = remote_control_port;
    config->local_transport.protocol = PL_TRANSPORT_PROTOCOL_UDP;
    config->local_transport.ip = PL_SIMPLE_DEFAULT_IP;
    config->local_transport.port = 0;
    config->local_media_port = 0;
    config->video_codec = PL_VIDEO_CODEC_H264;
    config->audio_codec = PL_AUDIO_CODEC_PCM_S16LE;
    config->pcm_sample_rate = PL_SIMPLE_PCM_SAMPLE_RATE;
    config->pcm_channels = PL_SIMPLE_PCM_CHANNELS;
    config->on_frame = on_frame;
    config->on_transfer_event = on_transfer_event;
    config->on_remote_close = on_remote_close;
    config->on_signaling_disconnect = on_signaling_disconnect;
    config->user_data = user_data;
    config->handshake_timeout_ms = PL_SIMPLE_HANDSHAKE_TIMEOUT_MS;
    config->send_mode = PL_SEND_MODE_ASYNC;
}

static void simple_server_emit_disconnect(pl_simple_server_t *server,
                                          pl_session_t *session,
                                          int reason) {
    int should_emit = 0;
    if (!server || !session) {
        return;
    }
    pthread_mutex_lock(&server->lock);
    if (server->session == session &&
        server->disconnect_notified_session != session) {
        server->connected = 0;
        server->disconnect_notified_session = session;
        should_emit = 1;
    }
    pthread_mutex_unlock(&server->lock);
    if (should_emit && server->callbacks.on_disconnected) {
        server->callbacks.on_disconnected(server->callbacks.user_data, reason);
    }
}

static void simple_client_emit_disconnect(pl_simple_client_t *client,
                                          pl_session_t *session,
                                          int reason) {
    int should_emit = 0;
    if (!client || !session) {
        return;
    }
    if (client->session == session &&
        client->disconnect_notified_session != session) {
        client->connected = 0;
        client->disconnect_notified_session = session;
        should_emit = 1;
    }
    if (should_emit && client->callbacks.on_disconnected) {
        client->callbacks.on_disconnected(client->callbacks.user_data, reason);
    }
}

static void simple_emit_frame(const pl_simple_callbacks_t *callbacks,
                              const pl_frame_t *frame) {
    pl_simple_frame_t simple_frame;
    if (!callbacks || !callbacks->on_frame || !frame) {
        return;
    }
    memset(&simple_frame, 0, sizeof(simple_frame));
    if (frame->media_type == PL_MEDIA_TYPE_VIDEO &&
        frame->codec == PL_VIDEO_CODEC_H264) {
        simple_frame.type = PL_SIMPLE_FRAME_H264;
        simple_frame.keyframe = (frame->flags & PL_FRAME_FLAG_KEYFRAME) ? 1 : 0;
    } else if (frame->media_type == PL_MEDIA_TYPE_AUDIO &&
               frame->codec == PL_AUDIO_CODEC_PCM_S16LE) {
        simple_frame.type = PL_SIMPLE_FRAME_PCM_S16LE;
    } else {
        return;
    }
    simple_frame.data = frame->data;
    simple_frame.size = frame->size;
    simple_frame.pts_us = frame->pts_us;
    callbacks->on_frame(callbacks->user_data, &simple_frame);
}

static void simple_server_on_frame(void *user_data,
                                   pl_session_t *session,
                                   const pl_frame_t *frame) {
    pl_simple_server_t *server = (pl_simple_server_t *)user_data;
    (void)session;
    simple_emit_frame(&server->callbacks, frame);
}

static void simple_client_on_frame(void *user_data,
                                   pl_session_t *session,
                                   const pl_frame_t *frame) {
    pl_simple_client_t *client = (pl_simple_client_t *)user_data;
    (void)session;
    simple_emit_frame(&client->callbacks, frame);
}

static void simple_server_on_transfer_event(void *user_data,
                                            pl_session_t *session,
                                            pl_transfer_event_type_t type,
                                            pl_result_t result,
                                            int code) {
    pl_simple_server_t *server = (pl_simple_server_t *)user_data;
    (void)code;
    if (type == PL_TRANSFER_EVENT_READY) {
        pthread_mutex_lock(&server->lock);
        if (server->session == session) {
            server->connected = 1;
            server->disconnect_notified_session = NULL;
        }
        pthread_mutex_unlock(&server->lock);
        if (server->callbacks.on_connected) {
            server->callbacks.on_connected(server->callbacks.user_data);
        }
    } else if (type == PL_TRANSFER_EVENT_MEDIA_TIMEOUT) {
        simple_server_emit_disconnect(server, session,
                                      PL_SIMPLE_DISCONNECT_MEDIA_TIMEOUT);
    } else if (type == PL_TRANSFER_EVENT_SOCKET_ERROR) {
        simple_server_emit_disconnect(server, session,
                                      PL_SIMPLE_DISCONNECT_SOCKET_ERROR);
    } else if (type == PL_TRANSFER_EVENT_PEER_CLOSED) {
        simple_server_emit_disconnect(server, session,
                                      PL_SIMPLE_DISCONNECT_PEER_CLOSED);
    }
    (void)result;
}

static void simple_client_on_transfer_event(void *user_data,
                                            pl_session_t *session,
                                            pl_transfer_event_type_t type,
                                            pl_result_t result,
                                            int code) {
    pl_simple_client_t *client = (pl_simple_client_t *)user_data;
    (void)code;
    if (type == PL_TRANSFER_EVENT_READY) {
        if (client->session == session) {
            client->connected = 1;
            client->disconnect_notified_session = NULL;
        }
        if (client->callbacks.on_connected) {
            client->callbacks.on_connected(client->callbacks.user_data);
        }
    } else if (type == PL_TRANSFER_EVENT_MEDIA_TIMEOUT) {
        simple_client_emit_disconnect(client, session,
                                      PL_SIMPLE_DISCONNECT_MEDIA_TIMEOUT);
    } else if (type == PL_TRANSFER_EVENT_SOCKET_ERROR) {
        simple_client_emit_disconnect(client, session,
                                      PL_SIMPLE_DISCONNECT_SOCKET_ERROR);
    } else if (type == PL_TRANSFER_EVENT_PEER_CLOSED) {
        simple_client_emit_disconnect(client, session,
                                      PL_SIMPLE_DISCONNECT_PEER_CLOSED);
    }
    (void)result;
}

static void simple_server_on_remote_close(void *user_data,
                                          pl_session_t *session,
                                          int reason,
                                          const pl_session_info_t *remote_info) {
    pl_simple_server_t *server = (pl_simple_server_t *)user_data;
    (void)remote_info;
    (void)reason;
    simple_server_emit_disconnect(server, session,
                                  PL_SIMPLE_DISCONNECT_REMOTE_CLOSE);
}

static void simple_client_on_remote_close(void *user_data,
                                          pl_session_t *session,
                                          int reason,
                                          const pl_session_info_t *remote_info) {
    pl_simple_client_t *client = (pl_simple_client_t *)user_data;
    (void)remote_info;
    (void)reason;
    simple_client_emit_disconnect(client, session,
                                  PL_SIMPLE_DISCONNECT_REMOTE_CLOSE);
}

static void simple_server_on_signaling_disconnect(void *user_data,
                                                  pl_session_t *session,
                                                  pl_result_t result,
                                                  int code) {
    pl_simple_server_t *server = (pl_simple_server_t *)user_data;
    (void)result;
    (void)code;
    simple_server_emit_disconnect(server, session,
                                  PL_SIMPLE_DISCONNECT_SIGNALING);
}

static void simple_client_on_signaling_disconnect(void *user_data,
                                                  pl_session_t *session,
                                                  pl_result_t result,
                                                  int code) {
    pl_simple_client_t *client = (pl_simple_client_t *)user_data;
    (void)result;
    (void)code;
    simple_client_emit_disconnect(client, session,
                                  PL_SIMPLE_DISCONNECT_SIGNALING);
}

static void simple_server_on_invite(void *user_data,
                                    pl_session_t *session,
                                    const pl_session_info_t *remote_info) {
    pl_simple_server_t *server = (pl_simple_server_t *)user_data;
    pl_session_t *old_session = NULL;
    pl_session_config_t config;
    pl_result_t rc;
    (void)remote_info;

    pthread_mutex_lock(&server->lock);
    old_session = server->session;
    server->session = NULL;
    server->connected = 0;
    server->disconnect_notified_session = NULL;
    pthread_mutex_unlock(&server->lock);
    if (old_session) {
        if (server->callbacks.on_disconnected) {
            server->callbacks.on_disconnected(server->callbacks.user_data,
                                             PL_SIMPLE_DISCONNECT_REPLACED);
        }
        pl_session_close(old_session);
        pl_session_release(old_session);
    }

    simple_session_config(&config, NULL, PL_SIMPLE_SERVER_UID, NULL, 0,
                          simple_server_on_frame,
                          simple_server_on_transfer_event,
                          simple_server_on_remote_close,
                          simple_server_on_signaling_disconnect,
                          server);
    rc = pl_session_accept(session, &config);
    if (rc != PL_OK) {
        pl_session_release(session);
        return;
    }

    pthread_mutex_lock(&server->lock);
    server->session = session;
    server->connected = 0;
    server->disconnect_notified_session = NULL;
    pthread_mutex_unlock(&server->lock);
}

static pl_result_t simple_send_h264(pl_session_t *session,
                                    const uint8_t *data,
                                    size_t size,
                                    uint64_t pts_us,
                                    int keyframe) {
    pl_video_frame_t frame;
    if (!session) {
        return PL_ERROR_NOT_READY;
    }
    memset(&frame, 0, sizeof(frame));
    frame.data = data;
    frame.size = size;
    frame.pts_us = pts_us;
    frame.flags = keyframe ? PL_FRAME_FLAG_KEYFRAME : PL_FRAME_FLAG_NONE;
    return pl_session_send_video(session, &frame);
}

static pl_result_t simple_send_pcm_s16le(pl_session_t *session,
                                         const uint8_t *data,
                                         size_t size,
                                         uint64_t pts_us) {
    pl_audio_frame_t frame;
    size_t offset = 0;
    pl_result_t rc = PL_OK;
    if (!session) {
        return PL_ERROR_NOT_READY;
    }
    if (!data || size == 0) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    while (offset < size) {
        size_t chunk = size - offset;
        uint64_t chunk_pts_us = pts_us;
        if (chunk > PL_SIMPLE_PCM_MAX_CHUNK_BYTES) {
            chunk = PL_SIMPLE_PCM_MAX_CHUNK_BYTES;
        }
        if (pts_us != 0) {
            uint64_t samples = offset / PL_SIMPLE_PCM_BYTES_PER_SAMPLE;
            chunk_pts_us = pts_us + (samples * 1000000u) / PL_SIMPLE_PCM_SAMPLE_RATE;
        }
        memset(&frame, 0, sizeof(frame));
        frame.data = data + offset;
        frame.size = chunk;
        frame.pts_us = chunk_pts_us;
        rc = pl_session_send_audio(session, &frame);
        if (rc != PL_OK) {
            return rc;
        }
        offset += chunk;
    }
    return rc;
}

pl_result_t pl_simple_server_start(uint16_t listen_port,
                                   const pl_simple_callbacks_t *callbacks,
                                   pl_simple_server_t **out_server) {
    pl_simple_server_t *server;
    pl_client_config_t config;
    pl_result_t rc;

    if (!listen_port || !out_server) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    server = (pl_simple_server_t *)calloc(1, sizeof(*server));
    if (!server) {
        return PL_ERROR_IO;
    }
    if (callbacks) {
        server->callbacks = *callbacks;
    }
    pthread_mutex_init(&server->lock, NULL);

    memset(&config, 0, sizeof(config));
    config.listen_ip = PL_SIMPLE_DEFAULT_IP;
    config.listen_port = listen_port;
    config.on_invite = simple_server_on_invite;
    config.user_data = server;
    rc = pl_client_init(&config, &server->client);
    if (rc == PL_OK) {
        rc = pl_client_start(server->client);
    }
    if (rc != PL_OK) {
        pl_client_deinit(server->client);
        pthread_mutex_destroy(&server->lock);
        free(server);
        return rc;
    }
    *out_server = server;
    return PL_OK;
}

pl_result_t pl_simple_server_send_h264(pl_simple_server_t *server,
                                       const uint8_t *data,
                                       size_t size,
                                       uint64_t pts_us,
                                       int keyframe) {
    pl_session_t *session;
    pl_result_t rc;
    if (!server) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    pthread_mutex_lock(&server->lock);
    session = server->session;
    rc = server->connected ? simple_send_h264(session, data, size, pts_us, keyframe)
                           : PL_ERROR_NOT_READY;
    pthread_mutex_unlock(&server->lock);
    return rc;
}

pl_result_t pl_simple_server_send_pcm_s16le(pl_simple_server_t *server,
                                           const uint8_t *data,
                                           size_t size,
                                           uint64_t pts_us) {
    pl_session_t *session;
    pl_result_t rc;
    if (!server) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    pthread_mutex_lock(&server->lock);
    session = server->session;
    rc = server->connected ? simple_send_pcm_s16le(session, data, size, pts_us)
                           : PL_ERROR_NOT_READY;
    pthread_mutex_unlock(&server->lock);
    return rc;
}

pl_result_t pl_simple_server_disconnect(pl_simple_server_t *server) {
    pl_session_t *session;
    if (!server) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    pthread_mutex_lock(&server->lock);
    session = server->session;
    server->session = NULL;
    server->connected = 0;
    server->disconnect_notified_session = NULL;
    pthread_mutex_unlock(&server->lock);
    if (!session) {
        return PL_ERROR_NOT_READY;
    }
    pl_session_close(session);
    pl_session_release(session);
    return PL_OK;
}

pl_result_t pl_simple_server_stop(pl_simple_server_t *server) {
    pl_session_t *session;
    if (!server) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    pthread_mutex_lock(&server->lock);
    session = server->session;
    server->session = NULL;
    server->connected = 0;
    server->disconnect_notified_session = NULL;
    pthread_mutex_unlock(&server->lock);
    if (session) {
        pl_session_close(session);
        pl_session_release(session);
    }
    pl_client_stop(server->client);
    pl_client_deinit(server->client);
    pthread_mutex_destroy(&server->lock);
    free(server);
    return PL_OK;
}

pl_result_t pl_simple_client_connect(const char *server_ip,
                                     uint16_t server_port,
                                     const pl_simple_callbacks_t *callbacks,
                                     pl_simple_client_t **out_client) {
    pl_simple_client_t *client;
    pl_client_config_t client_config;
    pl_session_config_t session_config;
    pl_result_t rc;

    if (!server_ip || !server_ip[0] || !server_port || !out_client) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    client = (pl_simple_client_t *)calloc(1, sizeof(*client));
    if (!client) {
        return PL_ERROR_IO;
    }
    if (callbacks) {
        client->callbacks = *callbacks;
    }

    memset(&client_config, 0, sizeof(client_config));
    client_config.listen_ip = PL_SIMPLE_DEFAULT_IP;
    client_config.listen_port = 0;
    rc = pl_client_init(&client_config, &client->client);
    if (rc != PL_OK) {
        pl_client_deinit(client->client);
        free(client);
        return rc;
    }

    snprintf(client->session_id, sizeof(client->session_id),
             "simple-client");
    simple_session_config(&session_config, client->session_id, PL_SIMPLE_CLIENT_UID,
                          server_ip, server_port,
                          simple_client_on_frame,
                          simple_client_on_transfer_event,
                          simple_client_on_remote_close,
                          simple_client_on_signaling_disconnect,
                          client);
    rc = pl_session_create(client->client, &session_config,
                           PL_SIMPLE_HANDSHAKE_TIMEOUT_MS,
                           &client->session);
    if (rc != PL_OK) {
        pl_client_deinit(client->client);
        free(client);
        return rc;
    }
    *out_client = client;
    return PL_OK;
}

pl_result_t pl_simple_client_send_h264(pl_simple_client_t *client,
                                       const uint8_t *data,
                                       size_t size,
                                       uint64_t pts_us,
                                       int keyframe) {
    if (!client) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    if (!client->connected) {
        return PL_ERROR_NOT_READY;
    }
    return simple_send_h264(client->session, data, size, pts_us, keyframe);
}

pl_result_t pl_simple_client_send_pcm_s16le(pl_simple_client_t *client,
                                           const uint8_t *data,
                                           size_t size,
                                           uint64_t pts_us) {
    if (!client) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    if (!client->connected) {
        return PL_ERROR_NOT_READY;
    }
    return simple_send_pcm_s16le(client->session, data, size, pts_us);
}

pl_result_t pl_simple_client_disconnect(pl_simple_client_t *client) {
    if (!client) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    if (client->session) {
        pl_session_close(client->session);
        pl_session_release(client->session);
    }
    client->connected = 0;
    client->disconnect_notified_session = NULL;
    pl_client_deinit(client->client);
    free(client);
    return PL_OK;
}
