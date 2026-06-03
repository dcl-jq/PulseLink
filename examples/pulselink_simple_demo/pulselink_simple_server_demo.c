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
    puts("server: connected");
}

static void on_frame(void *user_data, const pl_simple_frame_t *frame) {
    (void)user_data;
    if (frame->type == PL_SIMPLE_FRAME_H264) {
        printf("server: recv H264 size=%zu pts=%llu keyframe=%d\n",
               frame->size,
               (unsigned long long)frame->pts_us,
               frame->keyframe);
    } else if (frame->type == PL_SIMPLE_FRAME_PCM_S16LE) {
        printf("server: recv PCM_S16LE size=%zu pts=%llu\n",
               frame->size,
               (unsigned long long)frame->pts_us);
    }
}

static void on_disconnected(void *user_data, int reason) {
    int *connected = (int *)user_data;
    *connected = 0;
    printf("server: disconnected reason=%d\n", reason);
}

int main(int argc, char **argv) {
    static const uint8_t h264_frame[] = {0x65, 0x88, 0x84, 0x21};
    static const uint8_t pcm_frame[] = {0x01, 0x00, 0xff, 0x7f};
    uint16_t port = 9000;
    int connected = 0;
    uint64_t pts_us = 0;
    pl_simple_server_t *server = NULL;
    pl_simple_callbacks_t callbacks;
    pl_result_t rc;

    if (argc > 1) {
        port = (uint16_t)atoi(argv[1]);
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    callbacks.on_connected = on_connected;
    callbacks.on_frame = on_frame;
    callbacks.on_disconnected = on_disconnected;
    callbacks.user_data = &connected;

    rc = pl_simple_server_start(port, &callbacks, &server);
    if (rc != PL_OK) {
        fprintf(stderr, "server: start failed rc=%d\n", rc);
        return 1;
    }

    printf("server: listening on port %u\n", (unsigned)port);
    while (g_running) {
        if (connected) {
            rc = pl_simple_server_send_h264(server, h264_frame, sizeof(h264_frame),
                                           pts_us, 1);
            if (rc == PL_OK) {
                printf("server: sent H264 pts=%llu\n", (unsigned long long)pts_us);
            }
            rc = pl_simple_server_send_pcm_s16le(server, pcm_frame, sizeof(pcm_frame),
                                                pts_us);
            if (rc == PL_OK) {
                printf("server: sent PCM_S16LE pts=%llu\n",
                       (unsigned long long)pts_us);
            }
            pts_us += 1000000;
        }
        sleep(1);
    }

    pl_simple_server_stop(server);
    puts("server: stopped");
    return 0;
}
