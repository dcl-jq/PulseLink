# Qt Session Demo

这个 demo 用 Qt 原生窗口模拟两个 peer：

- Caller 和 Callee 都启动 client 监听本端 TCP control port。
- Caller 手动发起连接。
- Callee 收到 incoming session 后，必须手动点击 `Accept` 或 `Reject`。
- READY 后，Caller 发送 Annex-B H264 文件。
- Callee 收到 H264 NALU 后用 FFmpeg 解码，并在 Qt 窗口显示画面。

## 依赖

macOS arm64 环境需要：

```bash
/opt/homebrew/bin/brew install qt ffmpeg pkg-config
```

## 构建

先在 SDK 根目录构建 mac-arm64 动态库：

```bash
make mac-arm64-lib
```

构建 Qt demo：

```bash
cmake -S examples/qt_session_demo -B sdk/build/mac-arm64/qt_session_demo \
  -DCMAKE_PREFIX_PATH=/opt/homebrew/opt/qt \
  -DPULSELINK_LIB_DIR=$PWD/sdk/build/mac-arm64
cmake --build sdk/build/mac-arm64/qt_session_demo
```

## 运行

```bash
sdk/build/mac-arm64/qt_session_demo/qt_session_demo
```

建议使用 `examples/media/sample.h264` 作为输入码流。
