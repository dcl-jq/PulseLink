#include "pl_internal.h"

#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

pl_result_t pl_session_create(pl_client_t *client,
                                const pl_session_config_t *config,
                                uint32_t timeout_ms,
                                pl_session_t **out) {
    pl_session_t *session;
    struct sockaddr_in addr;
    pl_result_t rc;
    if (!client || !out) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    rc = pl_validate_session_config(config, 1);
    if (rc != PL_OK) {
        return rc;
    }
    session = pl_session_alloc();
    if (!session) {
        return PL_ERROR_IO;
    }
    session->config = *config;
    session->config.handshake_timeout_ms = timeout_ms ? timeout_ms : config->handshake_timeout_ms;
    session->role = SESSION_ROLE_DIALER;
    pl_set_state(session, PL_SESSION_STATE_STARTING);
    rc = pl_media_transport_bind_udp(session, pl_config_media_port(config));
    if (rc != PL_OK) {
        pl_session_release(session);
        return rc;
    }
    if (pl_fill_addr(config->remote_ip, config->remote_control_port, &addr) != 0) {
        pl_session_release(session);
        return PL_ERROR_INVALID_ARGUMENT;
    }
    session->control_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (session->control_fd < 0 ||
        connect(session->control_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        pl_session_release(session);
        return PL_ERROR_IO;
    }
    if (pl_signaling_send_offer(session) != PL_OK) {
        pl_session_release(session);
        return PL_ERROR_IO;
    }
    if (pthread_create(&session->control_thread, NULL, pl_signaling_dial_loop, session) != 0) {
        pl_session_release(session);
        return PL_ERROR_IO;
    }
    session->control_thread_started = 1;
    *out = session;
    return PL_OK;
}

pl_result_t pl_session_accept(pl_session_t *session, const pl_session_config_t *config) {
    pl_result_t rc;
    if (!session || session->role != SESSION_ROLE_ACCEPTOR ||
        pl_get_state_locked(session) != PL_SESSION_STATE_PENDING) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    rc = pl_validate_session_config(config, 0);
    if (rc != PL_OK) {
        return rc;
    }
    session->config = *config;
    pl_set_state(session, PL_SESSION_STATE_STARTING);
    rc = pl_media_transport_bind_udp(session, pl_config_media_port(config));
    if (rc != PL_OK) {
        pl_set_failure(session, rc);
        return rc;
    }
    if (pl_signaling_send_answer(session) != PL_OK) {
        pl_set_failure(session, PL_ERROR_IO);
        return PL_ERROR_IO;
    }
    rc = pl_media_start(session);
    if (rc != PL_OK) {
        pl_set_failure(session, rc);
        return rc;
    }
    if (pthread_create(&session->control_thread, NULL, pl_signaling_lifecycle_loop, session) != 0) {
        pl_media_transport_stop(session);
        pl_set_failure(session, PL_ERROR_IO);
        return PL_ERROR_IO;
    }
    session->control_thread_started = 1;
    return rc;
}

pl_result_t pl_session_reject(pl_session_t *session, int reason) {
    if (!session || session->control_fd < 0) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    if (pl_signaling_send_reject(session, reason) != PL_OK) {
        return PL_ERROR_IO;
    }
    pl_set_state(session, PL_SESSION_STATE_CLOSED);
    return PL_OK;
}

pl_session_state_t pl_session_get_state(pl_session_t *session) {
    if (!session) {
        return PL_SESSION_STATE_FAILED;
    }
    return pl_get_state_locked(session);
}

pl_result_t pl_session_get_stats(pl_session_t *session, pl_stats_t *out) {
    if (!session || !out) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    pthread_mutex_lock(&session->lock);
    *out = session->stats;
    pthread_mutex_unlock(&session->lock);
    return PL_OK;
}

pl_result_t pl_session_close(pl_session_t *session) {
    if (!session) {
        return PL_ERROR_INVALID_ARGUMENT;
    }
    pl_set_state(session, PL_SESSION_STATE_CLOSING);
    if (session->control_fd >= 0) {
        (void)pl_signaling_send_close(session, 0);
    }
    pl_media_transport_stop(session);
    if (session->control_fd >= 0) {
        shutdown(session->control_fd, SHUT_RDWR);
    }
    if (session->control_thread_started) {
        pthread_join(session->control_thread, NULL);
        session->control_thread_started = 0;
    }
    if (session->handshake_thread_started) {
        pthread_join(session->handshake_thread, NULL);
        session->handshake_thread_started = 0;
    }
    if (session->recv_thread_started) {
        pthread_join(session->recv_thread, NULL);
        session->recv_thread_started = 0;
    }
    if (session->send_thread_started) {
        pthread_join(session->send_thread, NULL);
        session->send_thread_started = 0;
    }
    if (session->control_fd >= 0) {
        close(session->control_fd);
        session->control_fd = -1;
    }
    if (session->socket_fd >= 0) {
        close(session->socket_fd);
        session->socket_fd = -1;
    }
    pl_set_state(session, PL_SESSION_STATE_CLOSED);
    return PL_OK;
}

void pl_session_release(pl_session_t *session) {
    if (!session) {
        return;
    }
    if (pl_get_state_locked(session) != PL_SESSION_STATE_CLOSED) {
        pl_session_close(session);
    }
    pthread_cond_destroy(&session->cond);
    pthread_cond_destroy(&session->send_cond);
    pthread_mutex_destroy(&session->send_lock);
    pthread_mutex_destroy(&session->send_api_lock);
    pthread_mutex_destroy(&session->control_lock);
    pthread_mutex_destroy(&session->lock);
    free(session);
}
