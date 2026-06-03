#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "pulselink/pulselink_simple.h"

static volatile sig_atomic_t g_running = 1;

static void on_signal(int signum) {
    (void)signum;
    g_running = 0;
}

static void on_connected(void *user_data) {
    int *connected = (int *)user_data;
    *connected = 1;
    puts("client: connected");
}

static void on_frame(void *user_data, const pl_simple_frame_t *frame) {
    (void)user_data;
    if (frame->type == PL_SIMPLE_FRAME_H264) {
        printf("client: recv H264 size=%zu pts=%llu keyframe=%d\n",
               frame->size,
               (unsigned long long)frame->pts_us,
               frame->keyframe);
    } else if (frame->type == PL_SIMPLE_FRAME_PCM_S16LE) {
        printf("client: recv PCM_S16LE size=%zu pts=%llu\n",
               frame->size,
               (unsigned long long)frame->pts_us);
    }
}

static void on_disconnected(void *user_data, int reason) {
    int *connected = (int *)user_data;
    *connected = 0;
    printf("client: disconnected reason=%d\n", reason);
}

int main(int argc, char **argv) {
    static const uint8_t h264_frame[] = {0x65, 0x88, 0x84, 0x21};
    static const uint8_t pcm_frame[] = {0x01, 0x00, 0xff, 0x7f};
    const char *server_ip;
    uint16_t server_port;
    int connected = 0;
    uint64_t pts_us = 0;
    pl_simple_client_t *client = NULL;
    pl_simple_callbacks_t callbacks;
    pl_result_t rc;

    if (argc < 3) {
        fprintf(stderr, "usage: %s <server-ip> <server-port>\n", argv[0]);
        return 2;
    }
    server_ip = argv[1];
    server_port = (uint16_t)atoi(argv[2]);

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    callbacks.on_connected = on_connected;
    callbacks.on_frame = on_frame;
    callbacks.on_disconnected = on_disconnected;
    callbacks.user_data = &connected;

    rc = pl_simple_client_connect(server_ip, server_port, &callbacks, &client);
    if (rc != PL_OK) {
        fprintf(stderr, "client: connect failed rc=%d\n", rc);
        return 1;
    }

    printf("client: connecting to %s:%u\n", server_ip, (unsigned)server_port);
    while (g_running) {
        if (connected) {
            rc = pl_simple_client_send_h264(client, h264_frame, sizeof(h264_frame),
                                           pts_us, 1);
            if (rc == PL_OK) {
                printf("client: sent H264 pts=%llu\n", (unsigned long long)pts_us);
            }
            rc = pl_simple_client_send_pcm_s16le(client, pcm_frame, sizeof(pcm_frame),
                                                pts_us);
            if (rc == PL_OK) {
                printf("client: sent PCM_S16LE pts=%llu\n",
                       (unsigned long long)pts_us);
            }
            pts_us += 1000000;
        }
        sleep(1);
    }

    pl_simple_client_disconnect(client);
    puts("client: stopped");
    return 0;
}
