# libpulselink 技术文档

## 1. 概述

`libpulselink` 是一个轻量级 1 对 1 音视频传输 SDK。一个 `pl_session_t` 表示一次连接过程：通过稳定 TCP 控制端口完成 offer/answer 协商，再通过 UDP/RTP 双向传输媒体。业务方负责采集和编解码，SDK 负责会话建立、RTP 打包/重组、收发线程、事件和统计。当前对外接口保持 C ABI；Qt demo 和验证工具可以使用 C++。

当前不包含 NAT 穿透、加密、重传、拥塞控制、jitter buffer、音视频编解码或 SigmaStar 媒体 SDK 对接。

## 2. 架构

```text
connector                        receiver client
  | -- TCP JSON OFFER -------------> |
  | <-- TCP JSON ANSWER ------------ |
  | <------ UDP media HELLO -------> |
  |             READY                |
  | <---------- RTP/UDP -----------> |
  | -- TCP JSON close --------------> |
```

- `pl_client_t` 监听稳定 TCP control port。
- `pl_session_t` 是一次双向媒体 session，关闭后不可重新 start。
- TCP control 在 session 生命周期内保持为 signaling channel，用于正常 close 和异常断开感知。
- UDP media port 可由调用方指定，也可填 `0` 让 SDK 自动分配并通过 TCP 协商给对端。
- `pl_session_send_*` 只能在 `READY` 后调用，否则返回 `PL_ERROR_NOT_READY`。

## 3. Public API

头文件：

```c
#include "pulselink/pulselink.h"
```

Client：

```c
pl_result_t pl_client_init(const pl_client_config_t *config,
                             pl_client_t **out);
pl_result_t pl_client_start(pl_client_t *client);
pl_result_t pl_client_stop(pl_client_t *client);
void pl_client_deinit(pl_client_t *client);
```

Session：

```c
pl_result_t pl_session_create(pl_client_t *client,
                                const pl_session_config_t *config,
                                uint32_t timeout_ms,
                                pl_session_t **out);
pl_result_t pl_session_accept(pl_session_t *session,
                                const pl_session_config_t *config);
pl_result_t pl_session_reject(pl_session_t *session, int reason);
pl_session_state_t pl_session_get_state(pl_session_t *session);
pl_result_t pl_session_send_video(pl_session_t *session,
                                  const pl_video_frame_t *frame);
pl_result_t pl_session_send_audio(pl_session_t *session,
                                  const pl_audio_frame_t *frame);
pl_result_t pl_session_get_stats(pl_session_t *session,
                                   pl_stats_t *out);
pl_result_t pl_session_close(pl_session_t *session);
void pl_session_release(pl_session_t *session);
```

常用结果码：

```c
PL_OK
PL_ERROR_INVALID_ARGUMENT
PL_ERROR_UNSUPPORTED
PL_ERROR_IO
PL_ERROR_NOT_READY
PL_ERROR_INVITE_TIMEOUT
PL_ERROR_PROTOCOL
PL_ERROR_REJECTED
PL_ERROR_CLOSED
```

## 4. 配置和生命周期

接收连接端：

```c
static void on_invite(void *user_data,
                       pl_session_t *session,
                       const pl_session_info_t *remote_info) {
    pl_session_config_t config = {0};
    config.session_id = remote_info->session_id;
    config.uid = "callee-uid";
    config.local_transport.protocol = PL_TRANSPORT_PROTOCOL_UDP;
    config.local_transport.ip = "0.0.0.0";
    config.local_transport.port = 0;
    config.video_codec = PL_VIDEO_CODEC_H264;
    config.audio_codec = PL_AUDIO_CODEC_OPUS;
    config.on_frame = on_frame;
    config.on_event = on_event;
    config.user_data = user_data;
    config.handshake_timeout_ms = 3000;
    pl_session_accept(session, &config);
}

pl_client_config_t client_config = {0};
client_config.listen_ip = "0.0.0.0";
client_config.listen_port = 9000;
client_config.on_invite = on_invite;
pl_client_init(&client_config, &client);
pl_client_start(client);
```

主动连接端：

```c
pl_session_config_t config = {0};
config.session_id = "task-001";
config.uid = "caller-uid";
config.remote_ip = "192.168.1.20";
config.remote_control_port = 9000;
config.local_transport.protocol = PL_TRANSPORT_PROTOCOL_UDP;
config.local_transport.ip = "0.0.0.0";
config.local_transport.port = 0;
config.video_codec = PL_VIDEO_CODEC_H264;
config.audio_codec = PL_AUDIO_CODEC_OPUS;
config.on_frame = on_frame;
config.on_remote_accept = on_remote_accept;
config.on_remote_reject = on_remote_reject;
config.on_invite_timeout = on_invite_timeout;
config.on_transfer_event = on_transfer_event;
config.on_event = on_event;
config.handshake_timeout_ms = 3000;

pl_session_create(client, &config, 3000, &session);
/* on_transfer_event 收到 PL_TRANSFER_EVENT_READY 后再发送媒体。 */
pl_video_frame_t video = {
    .data = h264_access_unit,
    .size = h264_size,
    .pts_us = 0,
    .flags = PL_FRAME_FLAG_KEYFRAME,
};
pl_session_send_video(session, &video);
/* 对端正常关闭走 on_remote_close；control TCP 异常断开走 on_signaling_disconnect。 */
pl_session_close(session);
pl_session_release(session);
```

## 5. 媒体数据约定

- H264 输入为完整 access unit，推荐 Annex-B 格式；简单单 slice 场景兼容单个裸 NALU。
- H264 小 NALU 使用 single NALU RTP 包，大 NALU 使用 FU-A 分片；接收端按 RTP timestamp/marker 聚合为 Annex-B access unit 后回调。
- 音频输入为完整 AAC / Opus / PCM S16LE 帧。
- `PL_VIDEO_CODEC_H265` 当前只声明，发送返回 `PL_ERROR_UNSUPPORTED`。
- `PL_AUDIO_CODEC_NONE` 表示该 session 不发送音频。
- Simple API 固定 PCM S16LE 48 kHz、单声道。业务可按 10 ms 或 20 ms 传入；Simple 层会把超过 960 bytes 的 PCM 数据拆成 960-byte、10 ms RTP payload。
- Opus/AAC 当前由业务传入已经编码好的完整帧，SDK 不做 Opus/AAC 编码或解码，也不做平台 codec 集成。
- `on_frame` 的 `data` 只在回调期间有效；业务方需要跨线程或异步处理时必须复制。

## 6. 线程和事件

- client 内部有 TCP accept 线程；Simple client 使用 dial-only client，`listen_port=0` 时不会启动无意义监听线程。
- session 内部有 TCP control 线程、UDP receive 线程和 media handshake 线程。
- `pl_session_config_t.send_mode` 默认为 `PL_SEND_MODE_DIRECT`，发送接口在调用线程内 packetize 并直接 `sendto`。
- `PL_SEND_MODE_ASYNC` 会在 session 内启动 send 线程；发送接口仍在调用线程内完成 packetize，但把 RTP packet 入队后返回，由 send 线程执行 `sendto`。
- Simple API 默认使用 `PL_SEND_MODE_ASYNC`。
- 回调由 SDK 内部线程触发，业务方应快速返回。
- SDK 会串行化同一 session 的 packetize/sequence 更新；异步发送队列满时发送接口返回 `PL_ERROR_FRAME_DROPPED`。
- 状态变化、握手超时、协议不匹配、peer ready、socket 错误、帧丢弃通过 `pl_event_callback_t` 通知。
- 当前视频发送路径每帧会申请临时 RTP packet buffer，并在异步入队时复制 packet；这是后续性能优化重点。音频路径开销较小，但仍会经历 RTP 打包和队列复制。

## 7. 构建和测试

本机测试：

```bash
make clean test
```

Qt Simple demo：

```bash
make mac-arm64-lib qt-simple-demo
sdk/build/mac-arm64/qt_simple_demo/qt_simple_demo
```

Qt Simple demo 使用 `pulselink_simple.h`，在一个窗口内启动本地 server/client，默认加载 `examples/media/1080p30fps.h264` 和两段 PCM 测试文件。Demo 自己通过 FFmpeg 解码 H264 并显示分辨率；SDK 层不解码，也不知道视频分辨率。

SigmaStar 构建：

```bash
./scripts/sigmastar-docker make . all
```

Android 构建：

```bash
./scripts/build-all android --inspect
```
