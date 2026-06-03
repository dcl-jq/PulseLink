#ifndef PL_INTERNAL_H
#define PL_INTERNAL_H

#include <netinet/in.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include "pulselink/pulselink.h"

#define PL_RTP_HEADER_SIZE 12
#define PL_MAX_RTP_PACKET_SIZE 1500
#define PL_DEFAULT_PAYLOAD_MTU 1400
#define PL_MAX_FRAME_SIZE (2 * 1024 * 1024)
#define PL_SEND_QUEUE_CAPACITY 1024

#define PL_RTP_PT_H264 96
#define PL_RTP_PT_AAC 97
#define PL_RTP_PT_OPUS 98
#define PL_RTP_PT_PCM_S16LE 99

#define PL_CONTROL_LINE_MAX 1024
#define PL_ID_MAX 96
#define PL_IP_MAX 64
#define PL_MEDIA_HELLO "RTCMH1"
#define PL_MEDIA_ACK "RTCMA1"

typedef struct pl_rtp_header {
    uint8_t payload_type;
    uint8_t marker;
    uint16_t sequence;
    uint32_t timestamp;
    uint32_t ssrc;
} pl_rtp_header_t;

typedef enum pl_reassembler_result {
    PL_REASSEMBLER_ERROR = -1,
    PL_REASSEMBLER_WAITING = 0,
    PL_REASSEMBLER_FRAME_READY = 1,
    PL_REASSEMBLER_DROPPED = 2
} pl_reassembler_result_t;

typedef enum session_role {
    SESSION_ROLE_DIALER = 1,
    SESSION_ROLE_ACCEPTOR = 2
} session_role_t;

typedef struct pl_h264_reassembler {
    uint8_t buffer[PL_MAX_FRAME_SIZE];
    uint8_t au_buffer[PL_MAX_FRAME_SIZE];
    size_t size;
    size_t au_size;
    uint16_t expected_sequence;
    uint32_t timestamp;
    int started;
    int dropping;
    int au_started;
} pl_h264_reassembler_t;

typedef struct pl_send_packet {
    uint8_t data[PL_MAX_RTP_PACKET_SIZE];
    size_t size;
    uint64_t frames;
} pl_send_packet_t;

struct pl_client {
    pl_client_config_t config;
    int listen_fd;
    int running;
    pthread_t thread;
};

struct pl_session {
    pl_session_config_t config;
    pl_session_info_t remote_info;
    int control_fd;
    int socket_fd;
    struct sockaddr_in remote_media_addr;
    pthread_t recv_thread;
    pthread_t send_thread;
    pthread_t control_thread;
    pthread_t handshake_thread;
    int recv_thread_started;
    int send_thread_started;
    int control_thread_started;
    int handshake_thread_started;
    int media_running;
    int send_running;
    int handshake_running;
    int media_peer_seen;
    int media_ack_seen;
    int timeout_emitted;
    int close_sent;
    int remote_close_emitted;
    int signaling_disconnect_emitted;
    pl_result_t failure_reason;
    session_role_t role;
    uint32_t session_id;
    char local_session_id[PL_ID_MAX];
    char local_uid[PL_ID_MAX];
    char local_transport_ip[PL_IP_MAX];
    char remote_session_id[PL_ID_MAX];
    char remote_uid[PL_ID_MAX];
    char remote_transport_ip[PL_IP_MAX];
    int reject_reason;
    uint16_t remote_media_port;
    pl_video_codec_t peer_video_codec;
    pl_audio_codec_t peer_audio_codec;
    uint16_t video_sequence;
    uint16_t audio_sequence;
    uint32_t video_timestamp;
    uint32_t audio_timestamp;
    uint32_t video_ssrc;
    uint32_t audio_ssrc;
    pl_h264_reassembler_t h264_rx;
    uint8_t h264_frame[PL_MAX_FRAME_SIZE];
    pl_send_packet_t send_queue[PL_SEND_QUEUE_CAPACITY];
    size_t send_queue_head;
    size_t send_queue_count;
    pthread_mutex_t lock;
    pthread_mutex_t control_lock;
    pthread_mutex_t send_api_lock;
    pthread_mutex_t send_lock;
    pthread_cond_t cond;
    pthread_cond_t send_cond;
    pl_session_state_t state;
    pl_stats_t stats;
};

size_t pl_rtp_write_header(uint8_t *packet, size_t capacity, const pl_rtp_header_t *header);
int pl_rtp_parse_header(const uint8_t *packet, size_t size, pl_rtp_header_t *out);
uint8_t pl_audio_payload_type(pl_audio_codec_t codec);
pl_audio_codec_t pl_audio_codec_for_payload(uint8_t payload_type);

int pl_h264_packetize(const uint8_t *nalu,
                       size_t nalu_size,
                       size_t payload_mtu,
                       uint16_t sequence_start,
                       uint32_t timestamp,
                       uint32_t ssrc,
                       uint8_t packets[][PL_MAX_RTP_PACKET_SIZE],
                       size_t *packet_sizes,
                       int max_packets);
void pl_h264_reassembler_init(pl_h264_reassembler_t *rx);
int pl_h264_reassembler_push(pl_h264_reassembler_t *rx,
                              const uint8_t *packet,
                              size_t packet_size,
                              uint8_t *out,
                              size_t out_capacity,
                              size_t *out_size);

int pl_audio_packetize(pl_audio_codec_t codec,
                        const uint8_t *payload,
                        size_t payload_size,
                        uint16_t sequence,
                        uint32_t timestamp,
                        uint32_t ssrc,
                        uint8_t *packet,
                        size_t packet_capacity);
int pl_audio_parse(const uint8_t *packet,
                    size_t packet_size,
                    pl_rtp_header_t *header,
                    const uint8_t **payload,
                    size_t *payload_size);

uint32_t pl_monotonic_ms(void);
uint32_t pl_make_ssrc(uint32_t salt);
uint32_t pl_make_session_id(void);
void pl_copy_string(char *dst, size_t capacity, const char *src);
int pl_fill_addr(const char *ip, uint16_t port, struct sockaddr_in *addr);
uint16_t pl_socket_port(int fd);
pl_transport_protocol_t pl_config_protocol(const pl_session_config_t *config);
uint16_t pl_config_media_port(const pl_session_config_t *config);
const char *pl_config_transport_ip(const pl_session_config_t *config);
const char *pl_protocol_name(pl_transport_protocol_t protocol);
pl_transport_protocol_t pl_parse_protocol_name(const char *protocol);

pl_session_t *pl_session_alloc(void);
pl_result_t pl_validate_session_config(const pl_session_config_t *config, int dialer);
void pl_set_local_identity(pl_session_t *session, const pl_session_config_t *config);
void pl_update_remote_info(pl_session_t *session);
void pl_set_state(pl_session_t *session, pl_session_state_t state);
void pl_set_failure(pl_session_t *session, pl_result_t reason);
void pl_set_closed_with_reason(pl_session_t *session, pl_result_t reason);
pl_session_state_t pl_get_state_locked(pl_session_t *session);
int pl_is_local_closing(pl_session_t *session);
void pl_emit_event(pl_session_t *session, pl_event_type_t type, int code);
void pl_emit_transfer_event(pl_session_t *session,
                             pl_transfer_event_type_t type,
                             pl_result_t reason,
                             int code);
void pl_emit_invite_timeout(pl_session_t *session);
void pl_emit_remote_close(pl_session_t *session, int reason);
void pl_emit_signaling_disconnect(pl_session_t *session, pl_result_t result, int code);
void pl_stats_add_sent(pl_session_t *session, size_t bytes, uint64_t frames, uint64_t packets);
void pl_stats_add_received(pl_session_t *session, size_t bytes, int frame_ready);
void pl_stats_add_drop(pl_session_t *session);

int pl_tcp_send_all(int fd, const char *data, size_t size);
int pl_tcp_read_line(int fd, char *line, size_t capacity);
void pl_set_socket_timeout_ms(int fd, uint32_t timeout_ms);
pl_result_t pl_signaling_send_offer(pl_session_t *session);
pl_result_t pl_signaling_send_answer(pl_session_t *session);
pl_result_t pl_signaling_send_reject(pl_session_t *session, int reason);
pl_result_t pl_signaling_send_close(pl_session_t *session, int reason);
pl_result_t pl_protocol_parse_offer(const char *line, pl_session_t *session);
pl_result_t pl_protocol_parse_answer(const char *line, pl_session_t *session);
pl_result_t pl_protocol_parse_close(const char *line, pl_session_t *session, int *reason_out);
int pl_protocol_get_type(const char *line, char *type, size_t type_size);
pl_result_t pl_signaling_set_remote_media_from_control_peer(pl_session_t *session);
void *pl_signaling_dial_loop(void *arg);
void *pl_signaling_lifecycle_loop(void *arg);
void pl_signaling_handle_incoming_fd(pl_client_t *client, int fd, struct sockaddr_in peer);

pl_result_t pl_media_transport_bind_udp(pl_session_t *session, uint16_t port);
int pl_media_transport_send_packet(pl_session_t *session, const uint8_t *packet, size_t size);
void pl_media_transport_send_control(pl_session_t *session, const char *message);
pl_result_t pl_media_transport_enqueue_packets(pl_session_t *session,
                                                const uint8_t packets[][PL_MAX_RTP_PACKET_SIZE],
                                                const size_t *packet_sizes,
                                                int packet_count,
                                                uint64_t frame_count);
void pl_media_transport_stop(pl_session_t *session);
void *pl_media_transport_recv_loop(void *arg);
void *pl_media_transport_send_loop(void *arg);
void pl_media_handle_packet(pl_session_t *session, const uint8_t *packet, size_t size);

pl_result_t pl_media_start(pl_session_t *session);
void *pl_media_handshake_loop(void *arg);
void pl_media_maybe_mark_ready(pl_session_t *session);

#endif
