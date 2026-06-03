#include "pl_internal.h"

#include <pthread.h>
#include <unistd.h>

void pl_media_maybe_mark_ready(pl_session_t *session) {
    int ready = 0;
    pthread_mutex_lock(&session->lock);
    ready = session->media_peer_seen && session->media_ack_seen &&
            session->state == PL_SESSION_STATE_HANDSHAKING;
    pthread_mutex_unlock(&session->lock);
    if (ready) {
        pl_set_state(session, PL_SESSION_STATE_READY);
        pl_emit_transfer_event(session, PL_TRANSFER_EVENT_READY, PL_OK, 0);
    }
}

void *pl_media_handshake_loop(void *arg) {
    pl_session_t *session = (pl_session_t *)arg;
    uint32_t start = pl_monotonic_ms();
    uint32_t timeout = session->config.handshake_timeout_ms ? session->config.handshake_timeout_ms : 3000;
    while (session->handshake_running &&
           pl_get_state_locked(session) == PL_SESSION_STATE_HANDSHAKING) {
        pl_media_transport_send_control(session, PL_MEDIA_HELLO);
        if (pl_monotonic_ms() - start > timeout) {
            pl_set_failure(session, PL_ERROR_MEDIA_TIMEOUT);
            pl_emit_transfer_event(session, PL_TRANSFER_EVENT_MEDIA_TIMEOUT,
                                    PL_ERROR_MEDIA_TIMEOUT, 0);
            pl_emit_event(session, PL_EVENT_HANDSHAKE_TIMEOUT, 0);
            break;
        }
        usleep(100000);
    }
    return NULL;
}

pl_result_t pl_media_start(pl_session_t *session) {
    session->media_running = 1;
    session->send_running = session->config.send_mode == PL_SEND_MODE_ASYNC;
    session->handshake_running = 1;
    if (session->send_running) {
        if (pthread_create(&session->send_thread, NULL, pl_media_transport_send_loop, session) != 0) {
            session->send_running = 0;
            session->media_running = 0;
            session->handshake_running = 0;
            return PL_ERROR_IO;
        }
        session->send_thread_started = 1;
    }
    if (pthread_create(&session->recv_thread, NULL, pl_media_transport_recv_loop, session) != 0) {
        pl_media_transport_stop(session);
        if (session->send_thread_started) {
            pthread_join(session->send_thread, NULL);
            session->send_thread_started = 0;
        }
        session->media_running = 0;
        return PL_ERROR_IO;
    }
    session->recv_thread_started = 1;
    if (pthread_create(&session->handshake_thread, NULL, pl_media_handshake_loop, session) != 0) {
        session->handshake_running = 0;
        session->media_running = 0;
        pl_media_transport_stop(session);
        pthread_join(session->recv_thread, NULL);
        session->recv_thread_started = 0;
        return PL_ERROR_IO;
    }
    session->handshake_thread_started = 1;
    pl_set_state(session, PL_SESSION_STATE_HANDSHAKING);
    return PL_OK;
}
