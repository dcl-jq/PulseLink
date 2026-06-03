#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "pulselink/pulselink.h"
#include "pulselink/pulselink_simple.h"

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        return 1; \
    } \
} while (0)

int main(void) {
    char expected_version[32];
    pl_session_config_t config;
    pl_client_config_t client_config;
    pl_client_config_t dial_only_config;
    pl_simple_callbacks_t callbacks;
    pl_simple_frame_t simple_frame;
    pl_client_t *dial_only_client = NULL;
    memset(&config, 0, sizeof(config));
    memset(&client_config, 0, sizeof(client_config));
    memset(&dial_only_config, 0, sizeof(dial_only_config));
    memset(&callbacks, 0, sizeof(callbacks));
    memset(&simple_frame, 0, sizeof(simple_frame));

    config.remote_ip = "127.0.0.1";
    config.remote_control_port = 9000;
    config.session_id = "task-001";
    config.uid = "uid-a";
    config.local_transport.protocol = PL_TRANSPORT_PROTOCOL_UDP;
    config.local_transport.ip = "127.0.0.1";
    config.local_transport.port = 0;
    config.local_media_port = 0;
    config.video_codec = PL_VIDEO_CODEC_H264;
    config.audio_codec = PL_AUDIO_CODEC_NONE;
    config.handshake_timeout_ms = 3000;

    client_config.listen_ip = "127.0.0.1";
    client_config.listen_port = 9000;
    dial_only_config.listen_ip = "127.0.0.1";
    dial_only_config.listen_port = 0;

    CHECK(PL_OK == 0);
    CHECK(PL_ERROR_NOT_READY == -4);
    CHECK(PL_ERROR_INVITE_TIMEOUT == -5);
    CHECK(PL_ERROR_REJECTED == -7);
    CHECK(PL_VIDEO_CODEC_NONE == 0);
    CHECK(PL_AUDIO_CODEC_NONE == 0);
    CHECK(config.video_codec == PL_VIDEO_CODEC_H264);
    CHECK(config.audio_codec == PL_AUDIO_CODEC_NONE);
    CHECK(config.local_media_port == 0);
    CHECK(client_config.listen_port == 9000);
    CHECK(PL_VIDEO_CODEC_H265 == 2);
    CHECK(PL_ERROR_UNSUPPORTED == -2);
    CHECK(PL_FRAME_FLAG_KEYFRAME == 1u);
    CHECK(PL_TRANSPORT_PROTOCOL_UDP == 1);
    CHECK(PL_TRANSPORT_PROTOCOL_TCP == 2);
    CHECK(PL_SEND_MODE_DIRECT == 0);
    CHECK(PL_SEND_MODE_ASYNC == 1);
    CHECK(config.local_transport.protocol == PL_TRANSPORT_PROTOCOL_UDP);
    CHECK(config.send_mode == PL_SEND_MODE_DIRECT);
    CHECK(strcmp(config.session_id, "task-001") == 0);
    snprintf(expected_version, sizeof(expected_version), "%d.%d.%d",
             PULSELINK_VERSION_MAJOR,
             PULSELINK_VERSION_MINOR,
             PULSELINK_VERSION_PATCH);
    CHECK(strcmp(pl_get_version(), PULSELINK_VERSION) == 0);
    CHECK(strcmp(PULSELINK_VERSION, expected_version) == 0);
    CHECK(PL_SIMPLE_FRAME_H264 == 1);
    CHECK(PL_SIMPLE_FRAME_PCM_S16LE == 2);
    CHECK(simple_frame.type == 0);
    CHECK(callbacks.user_data == NULL);
    CHECK(pl_simple_server_start(0, NULL, NULL) == PL_ERROR_INVALID_ARGUMENT);
    CHECK(pl_simple_server_send_h264(NULL, (const uint8_t *)"x", 1, 0, 1) ==
          PL_ERROR_INVALID_ARGUMENT);
    CHECK(pl_simple_server_send_pcm_s16le(NULL, (const uint8_t *)"x", 1, 0) ==
          PL_ERROR_INVALID_ARGUMENT);
    CHECK(pl_simple_server_stop(NULL) == PL_ERROR_INVALID_ARGUMENT);
    CHECK(pl_simple_client_connect(NULL, 9000, NULL, NULL) ==
          PL_ERROR_INVALID_ARGUMENT);
    CHECK(pl_simple_client_send_h264(NULL, (const uint8_t *)"x", 1, 0, 1) ==
          PL_ERROR_INVALID_ARGUMENT);
    CHECK(pl_simple_client_send_pcm_s16le(NULL, (const uint8_t *)"x", 1, 0) ==
          PL_ERROR_INVALID_ARGUMENT);
    CHECK(pl_simple_client_disconnect(NULL) == PL_ERROR_INVALID_ARGUMENT);
    CHECK(pl_client_init(&dial_only_config, &dial_only_client) == PL_OK);
    CHECK(dial_only_client != NULL);
    CHECK(pl_client_start(dial_only_client) == PL_ERROR_INVALID_ARGUMENT);
    pl_client_deinit(dial_only_client);

    puts("test_api: all tests passed");
    return 0;
}
