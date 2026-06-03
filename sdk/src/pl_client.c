#include "pl_internal.h"

#include <errno.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

static void *listener_loop(void *arg) {
    pl_client_t *client = (pl_client_t *)arg;
    while (client->running) {
        struct sockaddr_in peer;
        socklen_t peer_len = sizeof(peer);
        int fd = accept(client->listen_fd, (struct sockaddr *)&peer, &peer_len);
        if (fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (client->running && client->config.on_event) {
                client->config.on_event(client->config.user_data, PL_EVENT_SOCKET_ERROR, errno);
            }
            continue;
        }
        pl_signaling_handle_incoming_fd(client, fd, peer);
    }
    return NULL;
}

pl_result_t pl_client_init(const pl_client_config_t *config, pl_client_t **out) {
    pl_client_t *client;
    if (!config || !out) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    client = (pl_client_t *)calloc(1, sizeof(*client));
    if (!client) {
        return PL_ERROR_IO;
    }
    client->config = *config;
    client->listen_fd = -1;
    *out = client;
    return PL_OK;
}

pl_result_t pl_client_start(pl_client_t *client) {
    struct sockaddr_in addr;
    int reuse = 1;
    if (!client || client->running || !client->config.listen_port) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    if (pl_fill_addr(client->config.listen_ip, client->config.listen_port, &addr) != 0) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    client->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (client->listen_fd < 0) {
        return PL_ERROR_IO;
    }
    setsockopt(client->listen_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    if (bind(client->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(client->listen_fd, 8) != 0) {
        close(client->listen_fd);
        client->listen_fd = -1;
        return PL_ERROR_IO;
    }
    client->running = 1;
    if (pthread_create(&client->thread, NULL, listener_loop, client) != 0) {
        client->running = 0;
        close(client->listen_fd);
        client->listen_fd = -1;
        return PL_ERROR_IO;
    }
    return PL_OK;
}

pl_result_t pl_client_stop(pl_client_t *client) {
    if (!client || !client->running) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    client->running = 0;
    shutdown(client->listen_fd, SHUT_RDWR);
    close(client->listen_fd);
    client->listen_fd = -1;
    pthread_join(client->thread, NULL);
    return PL_OK;
}

void pl_client_deinit(pl_client_t *client) {
    if (!client) {
        return;
    }
    if (client->running) {
        pl_client_stop(client);
    }
    if (client->listen_fd >= 0) {
        close(client->listen_fd);
    }
    free(client);
}
