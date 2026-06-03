#include "pl_internal.h"

#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

pl_result_t pl_media_transport_bind_udp(pl_session_t *session, uint16_t port) {
    struct sockaddr_in local_addr;
    struct timeval timeout;
    int reuse = 1;

    if (pl_fill_addr(NULL, port, &local_addr) != 0) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    session->socket_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (session->socket_fd < 0) {
        return PL_ERROR_IO;
    }
    timeout.tv_sec = 0;
    timeout.tv_usec = 100000;
    setsockopt(session->socket_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    setsockopt(session->socket_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    if (bind(session->socket_fd, (struct sockaddr *)&local_addr, sizeof(local_addr)) != 0) {
        close(session->socket_fd);
        session->socket_fd = -1;
        return PL_ERROR_IO;
    }
    return PL_OK;
}

int pl_media_transport_send_packet(pl_session_t *session, const uint8_t *packet, size_t size) {
    ssize_t sent = sendto(session->socket_fd, packet, size, 0,
                          (const struct sockaddr *)&session->remote_media_addr,
                          sizeof(session->remote_media_addr));
    if (sent != (ssize_t)size) {
        pl_emit_transfer_event(session, PL_TRANSFER_EVENT_SOCKET_ERROR, PL_ERROR_IO, errno);
        pl_emit_event(session, PL_EVENT_SOCKET_ERROR, errno);
        return -1;
    }
    return 0;
}

void pl_media_transport_send_control(pl_session_t *session, const char *message) {
    (void)sendto(session->socket_fd, message, strlen(message), 0,
                 (const struct sockaddr *)&session->remote_media_addr,
                 sizeof(session->remote_media_addr));
}

pl_result_t pl_media_transport_enqueue_packets(pl_session_t *session,
                                                const uint8_t packets[][PL_MAX_RTP_PACKET_SIZE],
                                                const size_t *packet_sizes,
                                                int packet_count,
                                                uint64_t frame_count) {
    size_t tail;
    if (!session || !packets || !packet_sizes || packet_count <= 0) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    pthread_mutex_lock(&session->send_lock);
    if (!session->send_running ||
        session->send_queue_count + (size_t)packet_count > PL_SEND_QUEUE_CAPACITY) {
        pthread_mutex_unlock(&session->send_lock);
        return PL_ERROR_FRAME_DROPPED;
    }
    tail = (session->send_queue_head + session->send_queue_count) % PL_SEND_QUEUE_CAPACITY;
    for (int i = 0; i < packet_count; ++i) {
        if (packet_sizes[i] > PL_MAX_RTP_PACKET_SIZE) {
            pthread_mutex_unlock(&session->send_lock);
            return PL_ERROR_INVALID_ARGUMENT;
        }
        memcpy(session->send_queue[tail].data, packets[i], packet_sizes[i]);
        session->send_queue[tail].size = packet_sizes[i];
        session->send_queue[tail].frames = (i == 0) ? frame_count : 0;
        tail = (tail + 1) % PL_SEND_QUEUE_CAPACITY;
    }
    session->send_queue_count += (size_t)packet_count;
    pthread_cond_signal(&session->send_cond);
    pthread_mutex_unlock(&session->send_lock);
    return PL_OK;
}

void pl_media_transport_stop(pl_session_t *session) {
    session->handshake_running = 0;
    session->media_running = 0;
    pthread_mutex_lock(&session->send_lock);
    session->send_running = 0;
    session->send_queue_head = 0;
    session->send_queue_count = 0;
    pthread_cond_broadcast(&session->send_cond);
    pthread_mutex_unlock(&session->send_lock);
    if (session->socket_fd >= 0) {
        shutdown(session->socket_fd, SHUT_RDWR);
    }
}

void *pl_media_transport_send_loop(void *arg) {
    pl_session_t *session = (pl_session_t *)arg;
    for (;;) {
        pl_send_packet_t packet;
        pthread_mutex_lock(&session->send_lock);
        while (session->send_running && session->send_queue_count == 0) {
            pthread_cond_wait(&session->send_cond, &session->send_lock);
        }
        if (!session->send_running && session->send_queue_count == 0) {
            pthread_mutex_unlock(&session->send_lock);
            break;
        }
        packet = session->send_queue[session->send_queue_head];
        session->send_queue_head = (session->send_queue_head + 1) % PL_SEND_QUEUE_CAPACITY;
        session->send_queue_count--;
        pthread_mutex_unlock(&session->send_lock);

        if (pl_media_transport_send_packet(session, packet.data, packet.size) != 0) {
            continue;
        }
        pl_stats_add_sent(session, packet.size, packet.frames, 1);
    }
    return NULL;
}

void *pl_media_transport_recv_loop(void *arg) {
    pl_session_t *session = (pl_session_t *)arg;
    while (session->media_running) {
        uint8_t packet[PL_MAX_RTP_PACKET_SIZE];
        ssize_t n = recv(session->socket_fd, packet, sizeof(packet), 0);
        if (n > 0) {
            pl_media_handle_packet(session, packet, (size_t)n);
        } else if (n < 0 && errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK &&
                   session->media_running) {
            pl_emit_transfer_event(session, PL_TRANSFER_EVENT_SOCKET_ERROR, PL_ERROR_IO, errno);
            pl_emit_event(session, PL_EVENT_SOCKET_ERROR, errno);
        }
    }
    return NULL;
}
