#include <arpa/inet.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "pulselink/pulselink_simple.h"

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        return 1; \
    } \
} while (0)

typedef struct test_state {
    pthread_mutex_t lock;
    int connected;
    int disconnected;
    int last_disconnect_reason;
    int h264_frames;
    int pcm_frames;
} test_state_t;

static uint16_t pick_port(void) {
    int fd;
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    uint16_t port = 0;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return 0;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0 &&
        getsockname(fd, (struct sockaddr *)&addr, &len) == 0) {
        port = ntohs(addr.sin_port);
    }
    close(fd);
    return port;
}

static void on_connected(void *user_data) {
    test_state_t *state = (test_state_t *)user_data;
    pthread_mutex_lock(&state->lock);
    state->connected++;
    pthread_mutex_unlock(&state->lock);
}

static void on_frame(void *user_data, const pl_simple_frame_t *frame) {
    test_state_t *state = (test_state_t *)user_data;
    pthread_mutex_lock(&state->lock);
    if (frame->type == PL_SIMPLE_FRAME_H264) {
        state->h264_frames++;
    } else if (frame->type == PL_SIMPLE_FRAME_PCM_S16LE) {
        state->pcm_frames++;
    }
    pthread_mutex_unlock(&state->lock);
}

static void on_disconnected(void *user_data, int reason) {
    test_state_t *state = (test_state_t *)user_data;
    pthread_mutex_lock(&state->lock);
    state->disconnected++;
    state->last_disconnect_reason = reason;
    pthread_mutex_unlock(&state->lock);
}

static int wait_for_counts(test_state_t *state,
                           int connected,
                           int h264_frames,
                           int pcm_frames) {
    for (int i = 0; i < 200; ++i) {
        int ok;
        pthread_mutex_lock(&state->lock);
        ok = state->connected >= connected &&
             state->h264_frames >= h264_frames &&
             state->pcm_frames >= pcm_frames;
        pthread_mutex_unlock(&state->lock);
        if (ok) {
            return 0;
        }
        usleep(20000);
    }
    return -1;
}

static int wait_for_disconnect(test_state_t *state,
                               int disconnected,
                               int reason) {
    for (int i = 0; i < 200; ++i) {
        int ok;
        pthread_mutex_lock(&state->lock);
        ok = state->disconnected >= disconnected &&
             state->last_disconnect_reason == reason;
        pthread_mutex_unlock(&state->lock);
        if (ok) {
            return 0;
        }
        usleep(20000);
    }
    return -1;
}

static int run_bidirectional_media_test(uint16_t port,
                                        const uint8_t *h264_frame,
                                        size_t h264_size,
                                        const uint8_t *pcm_frame,
                                        size_t pcm_size) {
    test_state_t server_state;
    test_state_t client_state;
    pl_simple_callbacks_t server_callbacks;
    pl_simple_callbacks_t client_callbacks;
    pl_simple_server_t *server = NULL;
    pl_simple_client_t *client = NULL;

    memset(&server_state, 0, sizeof(server_state));
    memset(&client_state, 0, sizeof(client_state));
    pthread_mutex_init(&server_state.lock, NULL);
    pthread_mutex_init(&client_state.lock, NULL);

    memset(&server_callbacks, 0, sizeof(server_callbacks));
    server_callbacks.on_connected = on_connected;
    server_callbacks.on_frame = on_frame;
    server_callbacks.on_disconnected = on_disconnected;
    server_callbacks.user_data = &server_state;

    memset(&client_callbacks, 0, sizeof(client_callbacks));
    client_callbacks.on_connected = on_connected;
    client_callbacks.on_frame = on_frame;
    client_callbacks.on_disconnected = on_disconnected;
    client_callbacks.user_data = &client_state;

    CHECK(pl_simple_server_start(port, &server_callbacks, &server) == PL_OK);
    CHECK(pl_simple_client_connect("127.0.0.1", port, &client_callbacks, &client) == PL_OK);
    CHECK(wait_for_counts(&server_state, 1, 0, 0) == 0);
    CHECK(wait_for_counts(&client_state, 1, 0, 0) == 0);

    CHECK(pl_simple_client_send_pcm_s16le(client, pcm_frame, pcm_size, 1000) == PL_OK);
    CHECK(pl_simple_server_send_pcm_s16le(server, pcm_frame, pcm_size, 2000) == PL_OK);
    CHECK(pl_simple_client_send_h264(client, h264_frame, h264_size, 3000, 1) == PL_OK);
    CHECK(pl_simple_server_send_h264(server, h264_frame, h264_size, 4000, 1) == PL_OK);

    CHECK(wait_for_counts(&server_state, 1, 1, 1) == 0);
    CHECK(wait_for_counts(&client_state, 1, 1, 1) == 0);

    CHECK(pl_simple_client_disconnect(client) == PL_OK);
    CHECK(pl_simple_server_stop(server) == PL_OK);
    pthread_mutex_destroy(&server_state.lock);
    pthread_mutex_destroy(&client_state.lock);
    return 0;
}

static int run_server_disconnect_reconnect_test(uint16_t port) {
    test_state_t server_state;
    test_state_t client_state;
    pl_simple_callbacks_t server_callbacks;
    pl_simple_callbacks_t client_callbacks;
    pl_simple_server_t *server = NULL;
    pl_simple_client_t *client = NULL;

    memset(&server_state, 0, sizeof(server_state));
    memset(&client_state, 0, sizeof(client_state));
    pthread_mutex_init(&server_state.lock, NULL);
    pthread_mutex_init(&client_state.lock, NULL);

    memset(&server_callbacks, 0, sizeof(server_callbacks));
    server_callbacks.on_connected = on_connected;
    server_callbacks.on_frame = on_frame;
    server_callbacks.on_disconnected = on_disconnected;
    server_callbacks.user_data = &server_state;

    memset(&client_callbacks, 0, sizeof(client_callbacks));
    client_callbacks.on_connected = on_connected;
    client_callbacks.on_frame = on_frame;
    client_callbacks.on_disconnected = on_disconnected;
    client_callbacks.user_data = &client_state;

    CHECK(pl_simple_server_start(port, &server_callbacks, &server) == PL_OK);
    CHECK(pl_simple_client_connect("127.0.0.1", port, &client_callbacks, &client) == PL_OK);
    CHECK(wait_for_counts(&server_state, 1, 0, 0) == 0);
    CHECK(wait_for_counts(&client_state, 1, 0, 0) == 0);

    CHECK(pl_simple_server_disconnect(server) == PL_OK);
    CHECK(wait_for_disconnect(&client_state, 1,
                              PL_SIMPLE_DISCONNECT_REMOTE_CLOSE) == 0);
    CHECK(pl_simple_client_disconnect(client) == PL_OK);
    client = NULL;

    CHECK(pl_simple_client_connect("127.0.0.1", port, &client_callbacks, &client) == PL_OK);
    CHECK(wait_for_counts(&server_state, 2, 0, 0) == 0);
    CHECK(wait_for_counts(&client_state, 2, 0, 0) == 0);

    CHECK(pl_simple_client_disconnect(client) == PL_OK);
    CHECK(pl_simple_server_stop(server) == PL_OK);
    pthread_mutex_destroy(&server_state.lock);
    pthread_mutex_destroy(&client_state.lock);
    return 0;
}

int main(void) {
    static const uint8_t h264_frame[] = {0x65, 0x88, 0x84, 0x21};
    static const uint8_t pcm_frame[] = {0x01, 0x00, 0xff, 0x7f};
    static const uint8_t pcm_20ms_frame[1920] = {0};
    uint16_t port = pick_port();

    CHECK(port != 0);
    CHECK(run_bidirectional_media_test(port, h264_frame, sizeof(h264_frame),
                                       pcm_frame, sizeof(pcm_frame)) == 0);

    port = pick_port();
    CHECK(port != 0);
    CHECK(run_bidirectional_media_test(port, h264_frame, sizeof(h264_frame),
                                       pcm_20ms_frame,
                                       sizeof(pcm_20ms_frame)) == 0);

    port = pick_port();
    CHECK(port != 0);
    CHECK(run_server_disconnect_reconnect_test(port) == 0);

    puts("pulselink_simple_unittest: all tests passed");
    return 0;
}
