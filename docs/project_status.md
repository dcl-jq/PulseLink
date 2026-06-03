# 项目当前状态

更新时间：2026-05-27

## 1. 项目定位

当前仓库实现的是一个早期 1 对 1 音视频传输 SDK。SDK 同时支持发送端和接收端能力：每个进程可以启动稳定 TCP control client，也可以主动 connect 对端 client，并在一次 `pl_session_t` 连接中完成双向 UDP/RTP 媒体传输。

当前 SDK 负责：

- TCP offer/answer 协商
- session 生命周期内 TCP control signaling
- incoming session accept/reject
- 主动 close 和 signaling 异常断开通知
- UDP media port 协商
- UDP media HELLO/ACK 握手
- RTP packetize / depacketize
- H264 FU-A 分片和重组
- AAC / Opus / PCM S16LE 音频帧传输
- session 状态、事件和统计

当前 SDK 不负责：

- NAT 穿透
- TLS/DTLS/SRTP 或其他加密
- 重传、拥塞控制、jitter buffer
- 音视频采集、编码、解码、渲染
- SigmaStar 媒体 SDK 直接对接

## 2. 主要文件

```text
sdk/include/pulselink/pulselink.h                         Public C API
sdk/src/pl.c                                 内部公共工具、状态和回调分发
sdk/src/pl_client.c                          client listen 生命周期
sdk/src/pl_session.c                         session 生命周期 public API
sdk/src/pl_signaling.c                       TCP signaling channel
sdk/src/pl_protocol.c                        JSON offer/answer/reject/close 编解码
sdk/src/pl_media_transport.c                 UDP media transport
sdk/src/pl_media_handshake.c                 UDP media HELLO/ACK 可用性探测
sdk/src/pl_media.c                           音视频帧发送、接收和分发
sdk/src/rtp.c                                 RTP 打包和解析
sdk/src/h264.c                                H264 RTP payload 支持
sdk/src/audio.c                               音频 RTP payload 支持
sdk/tests/test_api.c                          API 编译级检查
sdk/tests/test_rtp.c                          RTP/H264/audio 单元测试
examples/qt_session_demo/                 Qt 双端协商 + 解码渲染 demo
examples/pulselink_unitest/                     业务交付最小 SDK 调用示例
docs/libpulselink_technical_document.md         SDK 技术文档
```

## 3. Public API 状态

当前 API 以 client + session 建模：

- `pl_client_t`：本端稳定 TCP control port 的连接入口。
- `pl_session_t`：一次连接过程，包含 TCP control socket、UDP media socket、收发线程和统计。
- `pl_session_create`：主动发起 JSON OFFER，携带 `session_id`、`uid`、transport 和 codec。
- `pl_client_config_t.on_invite`：收到 OFFER 后回调业务，并直接带上 caller 信息。
- `pl_session_accept` / `pl_session_reject`：业务显式接受或拒绝。
- `pl_session_config_t.on_remote_accept` / `on_remote_reject` / `on_invite_timeout`：主动方接收 answer 和超时结果。
- `pl_session_config_t.on_remote_close`：对端正常主动关闭 session。
- `pl_session_config_t.on_signaling_disconnect`：TCP control signaling 异常断开。
- `pl_session_config_t.on_transfer_event`：通过 `PL_TRANSFER_EVENT_READY` 通知业务 TCP answer 和 UDP media handshake 已完成。
- `pl_session_send_video` / `pl_session_send_audio`：READY 后发送媒体帧。

需要注意：真实产品形态中，两端通常都应启动 client。即使某一端当前只主动呼叫，也建议保留接收连接能力，方便支持反向呼叫、重连、双向媒体和后续控制消息。

## 4. 连接流程

```text
Peer A client starts on stable TCP port
Peer B client starts on stable TCP port

Peer A connect Peer B control port
Peer A -- TCP JSON OFFER ---------------> Peer B
Peer B app decides accept/reject
Peer A <-- TCP JSON ANSWER -------------- Peer B
Peer A <------ UDP media HELLO/ACK -----> Peer B
READY
Peer A <----------- RTP/UDP ------------> Peer B
Peer A -- TCP JSON close ---------------> Peer B
```

稳定端口是 TCP control port，应该由业务提前配置或通过业务信令下发。UDP media port 可以提前指定，也可以填 `0` 由 SDK 自动分配，再通过 TCP 协商告诉对端。

## 5. 构建产物

mac-arm64/macOS：

```text
sdk/build/mac-arm64/libpulselink.dylib
sdk/build/mac-arm64/qt_session_demo_arm/qt_session_demo
```

SigmaStar：

```text
sdk/build/sigmastar/libpulselink.so
```

Android：

```text
sdk/build/android/arm/libpulselink.so
sdk/build/android/aarch64/libpulselink.so
```

## 6. mac-arm64 Demo 依赖

Apple Silicon 本机应优先使用 arm64 Homebrew：

```bash
export PATH=/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin
```

当前 Qt demo 依赖：

```text
pkg-config
ffmpeg
libavcodec
libavutil
libswscale
qt
```

Qt demo 构建使用 `/opt/homebrew` 下的 Qt 和 FFmpeg 依赖，避免误用 `/usr/local` 下的 Intel 依赖。

## 7. 常用验证命令

mac-arm64 回归：

```bash
make clean test
```

Qt demo：

```bash
make mac-arm64-lib qt-session-demo
```

SigmaStar：

```bash
./scripts/sigmastar-docker make . all
```

Android：

```bash
./scripts/build-all android --inspect
```

产物架构检查：

```bash
file sdk/build/mac-arm64/libpulselink.dylib \
     sdk/build/mac-arm64/qt_session_demo_arm/qt_session_demo \
     sdk/build/sigmastar/libpulselink.so \
     sdk/build/android/arm/libpulselink.so \
     sdk/build/android/aarch64/libpulselink.so
```

## 8. SDK 开发人员交付导出

SDK 开发人员完成构建后，通过统一脚本生成业务方交付包：

```bash
scripts/build-export release
scripts/build-export release-simple
```

`release` 输出完整业务交付包，包含原始 public headers、so、demo 和完整业务 API 文档。
`release-simple` 输出 Simple API 交付包，包含简化头文件、动态库、验证示例和 Simple API 文档，并额外包含 mac-arm64 方便本地测试。
`release` 只包含业务交付平台，不包含 mac-arm64。mac-arm64 是 SDK 开发测试产物。

也可以按需构建并导出指定平台：

```bash
scripts/build-export mac-arm64
scripts/build-export sigmastar
scripts/build-export android
scripts/build-export android-arm
scripts/build-export android-aarch64
```

如果平台产物已经存在，只需要重新生成导出目录：

```bash
scripts/build-export export-only
```

导出目录：

```text
export/<version>/doc/
export/<version>/sigmastar/
export/<version>/android/arm/
export/<version>/android/aarch64/

export/<version>_simple/doc/
export/<version>_simple/mac-arm64/
export/<version>_simple/sigmastar/
export/<version>_simple/android/arm/
export/<version>_simple/android/aarch64/
```

完整平台导出包包含：

```text
include/pulselink/
lib/libpulselink.so
examples/pulselink_unitest/
VERSION
manifest.txt
```

Simple API 平台导出包包含：

```text
include/pulselink/pulselink_simple.h
lib/libpulselink.so
examples/pulselink_simple_unittest/
examples/pulselink_simple_demo/
VERSION
manifest.txt
```

文档路径：

```text
export/<version>/doc/pulselink_api_business_guide.html
export/<version>_simple/doc/pulselink_simple_api_guide.html
```

## 9. 已知限制和后续建议

- `pl_client_t` 命名偏底层；如果产品语义更强调双端 peer，可以后续在 API 上引入 `pl_peer_t` 包装 client/session 管理。
- 当前 control protocol 是明文文本协议，只适合早期联调。
- 当前 session 关闭后不可复用，重连应创建新 session。
- 同一个 session 的 `pl_session_send_*` 按单发送线程使用，多线程并发发送不是 v1 API 保证。
- TODO：后续增加 SDK 日志回调层，支持业务设置 log level 和 log callback；默认可继续输出到 stderr，SigmaStar/Android 等平台由业务接管后写入各自平台日志系统。
- TODO：后续增加 Simple API 文件 loopback 验证工具，例如 `pulselink_simple_<platform>_loopback`，支持指定输入 H264/PCM 文件和输出 H264/PCM 文件，用于验证真实媒体文件经过 Simple API 双向传输后的落盘结果。该工具和 unittest 分离，unittest 继续用于 API 流程回归。
- macOS demo 只是验证链路，不代表最终产品 UI。
