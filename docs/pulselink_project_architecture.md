# PulseLink SDK 整体项目架构设计

更新时间：2026-05-27

## 1. 设计目标

本项目实现一个轻量级 1 对 1 音视频传输 SDK。SDK 面向嵌入式设备、Android 端和 macOS arm64 验证环境，提供统一 C API，让业务侧可以创建连接、协商媒体能力、发送编码后音视频帧，并接收对端媒体帧。

核心目标：

- SDK 同时具备发送端和接收端能力。
- 一次 `pl_session_t` 表示一次明确的连接过程。
- 通过稳定 TCP control port 完成连接协商和 accept/reject。
- 通过 UDP/RTP 传输实时媒体数据。
- 业务侧负责采集、编码、解码、渲染；SDK 只处理传输层和封包。
- mac-arm64/Qt demo 能完整验证双端协商、H264 输入、SDK 传输、解码和窗口渲染。

当前非目标：

- 不做 NAT 穿透。
- 不做 TLS/DTLS/SRTP 加密。
- 不做重传、拥塞控制和 jitter buffer。
- 不内置音视频 codec。
- 不直接绑定 SigmaStar 媒体 SDK。

## 2. 总体架构

```text
Business App
  |
  |  pl_client_* / pl_session_* public C API
  v
+--------------------------------------------------+
| libpulselink                                           |
|                                                  |
|  Client Module                                  |
|    - stable TCP control listen port              |
|    - accept incoming TCP control connection      |
|    - parse JSON OFFER                            |
|    - notify app by on_invite callback           |
|                                                  |
|  Session Module                                  |
|    - connect / accept / reject                  |
|    - TCP control offer-answer                    |
|    - UDP media socket bind                       |
|    - UDP media HELLO/ACK handshake               |
|    - session state machine                       |
|    - stats and events                            |
|                                                  |
|  Media Transport Module                          |
|    - RTP packetization                           |
|    - RTP parsing                                 |
|    - H264 single NALU and FU-A                   |
|    - audio frame packetization                   |
|    - frame reassembly                            |
+--------------------------------------------------+
  |
  | TCP control + UDP/RTP media
  v
Peer libpulselink
```

## 3. 模块划分

### 3.1 Public API

文件：

```text
sdk/include/pulselink/pulselink.h
```

职责：

- 暴露 opaque handle：`pl_client_t`、`pl_session_t`。
- 暴露 client/session 生命周期 API。
- 暴露 codec、frame type、event、state、stats 等类型。
- 保持 C ABI，便于被 C/C++/JNI/其他语言绑定。

### 3.2 Client 模块

主要实现位置：

```text
sdk/src/pl_client.c
sdk/src/pl_signaling.c
```

职责：

- 绑定本地稳定 TCP control port。
- 运行 accept thread。
- 接收对端 JSON `OFFER`。
- 为每个 incoming connection 创建 `pl_session_t`。
- 通过 `pl_client_on_invite_t` 把 session 和 caller 信息交给业务。
- 由业务决定 `pl_session_accept` 或 `pl_session_reject`。

设计原则：

- client 是长期存在的 peer 能力，不等同于某一次媒体连接。
- 两端都建议启动 client。这样可以支持任意一端发起连接、后续反向连接和重连。
- client 只负责 control connection 入口，不直接处理媒体帧。

### 3.3 Session 模块

主要实现位置：

```text
sdk/src/pl_session.c
sdk/src/pl_signaling.c
sdk/src/pl_protocol.c
sdk/src/pl_media_transport.c
sdk/src/pl_media_handshake.c
sdk/src/pl_media.c
```

职责：

- 表示一次连接过程。
- connect 侧主动连接对端 TCP control port 并发送 JSON `OFFER`，携带 `session_id`、`uid`、transport 和 codec。
- accept 侧根据业务配置回复 JSON `ANSWER`，表达 accepted/rejected 以及 callee 信息。
- 创建和绑定 UDP media socket。
- 协商本端和对端 UDP media port。
- 完成 media HELLO/ACK。
- READY 后允许发送音视频帧。
- 维护 session 状态、事件、统计和关闭流程。
- TCP control 在 READY 后继续作为 signaling channel 存活，用于 remote close 和 signaling disconnect。

生命周期：

```text
PENDING
  -> STARTING
  -> HANDSHAKING
  -> READY
  -> CLOSING
  -> CLOSED

异常路径：
  STARTING/HANDSHAKING/READY -> FAILED/CLOSED
```

### 3.4 Signaling 协议模块

当前 signaling 协议使用 TCP 明文 JSON 消息，适合早期联调和可观察性。

消息方向：

```text
connector  -- JSON OFFER  --> client
connector  <-- JSON ANSWER -- client
peer       -- JSON close  --> peer
```

典型字段：

- session id
- video codec
- audio codec
- PCM sample rate
- PCM channels
- local media port
- close reason

稳定端口是 TCP control port，由业务提前约定、配置或通过外部业务信令下发。UDP media port 可以指定，也可以填 `0` 让 SDK 自动分配。

### 3.5 Media 模块

主要文件：

```text
sdk/src/pl_media_transport.c
sdk/src/pl_media_handshake.c
sdk/src/pl_media.c
sdk/src/rtp.c
sdk/src/h264.c
sdk/src/audio.c
```

职责：

- `pl_media_transport.c` 负责 UDP socket、send/recv loop 和 socket error。
- `pl_media_handshake.c` 负责 HELLO/ACK 媒体通道可用性探测和 READY。
- `pl_media.c` 负责音视频帧发送、RTP payload 分发、H264 重组和 frame callback。
- RTP header 编解码。
- H264 RTP payload 打包和重组。
- 小 H264 NALU 使用 single NALU packet。
- 大 H264 NALU 使用 FU-A 分片。
- 音频帧以完整 frame 为输入进行 RTP payload 打包。
- 接收端重组完整 frame 后通过 `on_frame` 回调给业务。

当前支持：

- H264 video send/receive。
- AAC audio send/receive。
- Opus audio send/receive。
- PCM S16LE audio send/receive。

当前声明但不支持发送：

- H265。`PL_VIDEO_CODEC_H265` 保留枚举，发送返回 `PL_ERROR_UNSUPPORTED`。

### 3.6 Event 和 Stats 模块

事件通过 `pl_event_callback_t` 回调：

- state changed
- handshake timeout
- protocol mismatch
- peer ready
- peer closed
- packet loss
- socket error
- frame dropped

统计通过 `pl_session_get_stats` 获取：

- packets sent / received
- frames sent / received
- packets lost
- frames dropped
- bytes sent / received

## 4. 连接时序

### 4.1 双端启动监听

```text
Peer A:
  pl_client_init(listen_ip=A_IP, listen_port=A_CONTROL_PORT)
  pl_client_start()

Peer B:
  pl_client_init(listen_ip=B_IP, listen_port=B_CONTROL_PORT)
  pl_client_start()
```

两端都监听不是因为媒体收发必须对称，而是因为产品形态中的 peer 应具备双向发起连接能力。某次连接中可以只有 A connect B，但 B 后续也可以 connect A。

### 4.2 发起连接

```text
Peer A:
  pl_session_create(remote_ip=B_IP, remote_control_port=B_CONTROL_PORT)
```

SDK 行为：

```text
A TCP connect B_CONTROL_PORT
A send JSON OFFER
B client receive JSON OFFER
B on_invite(session, caller_info)
```

### 4.3 接受或拒绝

业务在 B 的 `on_invite` 回调中决定：

```text
accept:
  pl_session_accept(session, config)

reject:
  pl_session_reject(session, reason)
```

如果 accept，SDK 继续 UDP media handshake。如果 reject，connect 侧进入 closed/rejected 结果。

### 4.4 Ready 后发送媒体

```text
A <------ UDP HELLO/ACK ------> B
A state = READY
B state = READY
```

READY 后：

```text
pl_session_send_video(session, &video_frame)
pl_session_send_audio(session, &audio_frame)
```

READY 前发送会返回：

```text
PL_ERROR_NOT_READY
```

## 5. 线程模型

SDK 内部线程：

- client accept thread
- session TCP control thread
- session UDP receive thread
- media handshake thread

业务回调线程约束：

- `on_invite` 由 client 内部线程调用。
- `on_frame` 由 session 内部接收线程调用。
- `on_event` 由 SDK 内部线程调用。
- 回调中不要做耗时解码、渲染或阻塞 IO。
- 跨线程处理时，业务应复制 frame 数据后放入自己的队列。

Qt demo 采用的模式：

```text
sender thread:
  ffmpeg stdout -> Annex-B byte stream -> split NALU -> pl_session_send_video

SDK receive thread:
  receive RTP -> reassemble NALU -> on_frame -> copy to decoder queue

main thread:
  Qt event loop + render decoded frame
```

## 6. 数据流设计

### 6.1 H264 发送路径

```text
业务编码器 / ffmpeg
  -> 完整 H264 NALU
  -> pl_session_send_video
  -> RTP packetizer
  -> UDP socket
  -> peer UDP socket
  -> RTP parser
  -> H264 NALU reassembler
  -> H264 access unit reassembler
  -> on_frame(PL_VIDEO_CODEC_H264)
```

SDK 要求业务传入完整 encoded video frame。对 H264 来说就是 access unit，可能包含 SPS/PPS/SEI/AUD 和一个或多个 slice NALU；接收端 `on_frame` 输出 Annex-B access unit。

### 6.2 音频发送路径

```text
业务音频编码器
  -> AAC / Opus / PCM S16LE 完整帧
  -> pl_session_send_audio
  -> RTP packetizer
  -> UDP socket
  -> peer on_frame(audio type)
```

### 6.3 Qt 文件视频 demo 路径

```text
Annex-B H264 file
  -> Qt demo parser
  -> Annex-B H264 stdout
  -> demo split start code
  -> access unit
  -> libpulselink send
  -> libpulselink receive
  -> FFmpeg libavcodec decode
  -> Qt render
```

## 7. 构建架构

Makefile 支持多平台产物：

```text
mac-arm64:
  sdk/build/mac-arm64/libpulselink.dylib
  sdk/build/mac-arm64/qt_session_demo_arm/qt_session_demo

sigmastar:
  sdk/build/sigmastar/libpulselink.so

android:
  sdk/build/android/arm/libpulselink.so
  sdk/build/android/aarch64/libpulselink.so
```

mac-arm64/Qt demo 使用动态库链接方式验证真实 SDK 集成形态。SigmaStar 和 Android 保持输出 `libpulselink.so`。

## 8. 示例和测试设计

### 8.1 单元测试

```text
sdk/tests/test_rtp.c
sdk/tests/test_api.c
```

覆盖：

- RTP header 编解码。
- H264 packetize/reassemble。
- audio payload round-trip。
- public API 类型和声明编译检查。

### 8.2 Qt 双端视频 demo

```text
examples/qt_session_demo/
```

覆盖：

- mac-arm64 dylib 动态链接。
- caller/callee 双端 listen、invite、accept。
- SDK 传输。
- FFmpeg 解码。
- Qt 窗口渲染。
- UI 按钮操作连接和发送。

## 9. 关键设计取舍

### 9.1 为什么需要 TCP control port？

UDP 媒体传输本身不适合承载完整连接语义。稳定 TCP control port 让业务可以明确表达：

- 谁发起连接。
- 对端是否同意。
- 双方媒体端口是什么。
- 协商失败原因是什么。

### 9.2 为什么 session 是一次连接过程？

一次连接拥有自己的 control socket、media socket、状态和统计。关闭后复用同一个对象会让状态机和错误恢复复杂化。当前设计要求重连时创建新的 `pl_session_t`。

### 9.3 为什么两端都建议启动 client？

SDK 的角色不是固定 caller 或 callee，而是 peer。两端都启动 client 后，业务可以：

- 任意一端主动发起连接。
- 支持反向呼叫。
- 支持断线后由任意一端重连。
- 支持未来扩展双向控制消息。

### 9.4 为什么 SDK 不做 codec？

不同平台采集、硬编、硬解、渲染路径差异很大。SDK 保持在传输层，可以同时适配 SigmaStar、Android、macOS arm64 和后续更多平台。

## 10. 后续演进建议

- 将 `pl_client_t` 上层封装为 `pl_peer_t`，更符合双端 peer 语义。
- 引入明确的 capability negotiation 结构，替代简单 codec 枚举字段。
- 增加 session id / peer id / app metadata。
- 增加鉴权和加密。
- 增加网络质量事件和更细粒度统计。
- 增加 jitter buffer 和可选重传。
- 增加正式的 C++/JNI 封装。
