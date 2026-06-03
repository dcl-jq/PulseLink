#include "pl_internal.h"

#include <arpa/inet.h>
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

int pl_tcp_send_all(int fd, const char *data, size_t size) {
    while (size > 0) {
        ssize_t n = send(fd, data, size, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        data += n;
        size -= (size_t)n;
    }
    return 0;
}

int pl_tcp_read_line(int fd, char *line, size_t capacity) {
    size_t used = 0;
    while (used + 1 < capacity) {
        char c;
        ssize_t n = recv(fd, &c, 1, 0);
        if (n == 0) {
            return 0;
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return -2;
            }
            return -1;
        }
        if (c == '\n') {
            line[used] = '\0';
            return 1;
        }
        line[used++] = c;
    }
    line[used] = '\0';
    return -1;
}

void pl_set_socket_timeout_ms(int fd, uint32_t timeout_ms) {
    struct timeval timeout;
    timeout.tv_sec = (time_t)(timeout_ms / 1000u);
    timeout.tv_usec = (suseconds_t)((timeout_ms % 1000u) * 1000u);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
}

pl_result_t pl_signaling_set_remote_media_from_control_peer(pl_session_t *session) {
    struct sockaddr_in peer;
    socklen_t len = sizeof(peer);
    if (getpeername(session->control_fd, (struct sockaddr *)&peer, &len) != 0) {
        return PL_ERROR_IO;
    }
    if (session->remote_transport_ip[0] &&
        strcmp(session->remote_transport_ip, "0.0.0.0") != 0 &&
        inet_pton(AF_INET, session->remote_transport_ip, &peer.sin_addr) != 1) {
        return PL_ERROR_PROTOCOL;
    }
    peer.sin_port = htons(session->remote_media_port);
    session->remote_media_addr = peer;
    return PL_OK;
}

static void handle_remote_close(pl_session_t *session, int reason) {
    pl_media_transport_stop(session);
    pl_set_closed_with_reason(session, PL_OK);
    pl_emit_remote_close(session, reason);
}

static void handle_signaling_disconnect(pl_session_t *session, pl_result_t result, int code) {
    if (pl_is_local_closing(session)) {
        return;
    }
    pl_media_transport_stop(session);
    pl_set_failure(session, result);
    pl_emit_signaling_disconnect(session, result, code);
}

static void control_read_loop(pl_session_t *session) {
    char line[PL_CONTROL_LINE_MAX];
    pl_set_socket_timeout_ms(session->control_fd, 0);
    while (!pl_is_local_closing(session)) {
        int n = pl_tcp_read_line(session->control_fd, line, sizeof(line));
        if (n > 0) {
            char type[16];
            int reason = 0;
            if (pl_protocol_get_type(line, type, sizeof(type)) != 0) {
                handle_signaling_disconnect(session, PL_ERROR_PROTOCOL, 0);
                return;
            }
            if (strcmp(type, "close") == 0) {
                if (pl_protocol_parse_close(line, session, &reason) != PL_OK) {
                    handle_signaling_disconnect(session, PL_ERROR_PROTOCOL, 0);
                    return;
                }
                handle_remote_close(session, reason);
                return;
            }
            handle_signaling_disconnect(session, PL_ERROR_PROTOCOL, 0);
            return;
        }
        if (n == 0) {
            handle_signaling_disconnect(session, PL_ERROR_IO, 0);
            return;
        }
        if (n == -2) {
            continue;
        }
        handle_signaling_disconnect(session, PL_ERROR_IO, errno);
        return;
    }
}

void *pl_signaling_lifecycle_loop(void *arg) {
    control_read_loop((pl_session_t *)arg);
    return NULL;
}

void *pl_signaling_dial_loop(void *arg) {
    pl_session_t *session = (pl_session_t *)arg;
    char line[PL_CONTROL_LINE_MAX];
    pl_result_t rc;
    uint32_t timeout = session->config.handshake_timeout_ms ? session->config.handshake_timeout_ms : 3000;
    int n;

    pl_set_socket_timeout_ms(session->control_fd, timeout);
    n = pl_tcp_read_line(session->control_fd, line, sizeof(line));
    if (n <= 0) {
        if (n == -2) {
            pl_set_failure(session, PL_ERROR_INVITE_TIMEOUT);
            pl_emit_invite_timeout(session);
        } else {
            pl_set_failure(session, PL_ERROR_IO);
            pl_emit_event(session, PL_EVENT_SOCKET_ERROR, errno);
        }
        return NULL;
    }

    rc = pl_protocol_parse_answer(line, session);
    if (rc != PL_OK) {
        if (rc == PL_ERROR_REJECTED) {
            pl_set_closed_with_reason(session, PL_ERROR_REJECTED);
        } else {
            pl_set_failure(session, rc);
        }
        if (rc == PL_ERROR_REJECTED && session->config.on_remote_reject) {
            session->config.on_remote_reject(session->config.user_data, session,
                                             session->reject_reason, &session->remote_info);
        }
        pl_emit_event(session, rc == PL_ERROR_REJECTED ? PL_EVENT_PEER_CLOSED
                                                         : PL_EVENT_PROTOCOL_MISMATCH,
                       rc);
        return NULL;
    }

    if (session->config.on_remote_accept) {
        session->config.on_remote_accept(session->config.user_data, session, &session->remote_info);
    }
    rc = pl_signaling_set_remote_media_from_control_peer(session);
    if (rc != PL_OK) {
        pl_set_failure(session, rc);
        return NULL;
    }
    rc = pl_media_start(session);
    if (rc != PL_OK) {
        pl_set_failure(session, rc);
        return NULL;
    }
    control_read_loop(session);
    return NULL;
}

void pl_signaling_handle_incoming_fd(pl_client_t *client, int fd, struct sockaddr_in peer) {
    pl_session_t *session;
    char line[PL_CONTROL_LINE_MAX];

    session = pl_session_alloc();
    if (!session) {
        close(fd);
        return;
    }
    session->control_fd = fd;
    session->role = SESSION_ROLE_ACCEPTOR;
    if (pl_tcp_read_line(fd, line, sizeof(line)) <= 0 ||
        pl_protocol_parse_offer(line, session) != PL_OK) {
        close(fd);
        session->control_fd = -1;
        pl_session_release(session);
        return;
    }
    if (session->remote_transport_ip[0] &&
        strcmp(session->remote_transport_ip, "0.0.0.0") != 0 &&
        inet_pton(AF_INET, session->remote_transport_ip, &peer.sin_addr) != 1) {
        close(fd);
        session->control_fd = -1;
        pl_session_release(session);
        return;
    }
    peer.sin_port = htons(session->remote_media_port);
    session->remote_media_addr = peer;
    if (client->config.on_invite) {
        client->config.on_invite(client->config.user_data, session, &session->remote_info);
    } else {
        pl_session_reject(session, PL_ERROR_REJECTED);
        pl_session_release(session);
    }
}
