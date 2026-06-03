# H264 Stream SDK Demo

这个目录是给业务接入前验证 SDK 用的轻量 demo。它只依赖已经编译产出的动态库和头文件，不依赖 SDK 源码参与编译。

## 内容

```text
pulselink_unitest.c     demo 源码
Makefile               demo 编译脚本
sample.h264            交付包内附带的 Annex-B H264 示例码流
```

## 构建前提

先在 SDK 根目录构建动态库：

```bash
make mac-arm64-lib
```

默认 Makefile 使用：

```text
SDK_ROOT=../..
include: $(SDK_ROOT)/include
  如果不存在，则回退到 $(SDK_ROOT)/sdk/include
library:
  优先使用 $(SDK_ROOT)/lib/libpulselink.dylib 或 libpulselink.so
  如果不存在，则回退到 $(SDK_ROOT)/sdk/build/mac-arm64/libpulselink.dylib 或 libpulselink.so
```

业务方移植到自己的平台时，只需要调整：

```bash
make SDK_ROOT=/path/to/pl_sdk \
     SDK_LIB_DIR=/path/to/pl_sdk/lib
```

在导出的 SDK 包内构建时，`SDK_ROOT` 可以直接指向包根目录；如果动态库不在包根 `lib/` 下，再用 `SDK_LIB_DIR` 指向对应平台的库目录。

如果目标平台不支持 rpath，可以把 `-Wl,-rpath,...` 去掉，并通过系统动态库搜索路径或部署脚本加载 `libpulselink.so`。

## 编译

```bash
make
```

## 运行

```bash
./build/mac-arm64/pulselink_mac_arm64_unitest sample.h264
```

在源码仓库中，测试码流统一放在 `examples/media/`，可以运行 `make run` 使用 `../media/sample.h264`。在导出包中，`sample.h264` 会被复制到 `examples/pulselink_unitest/`，业务方需要显式传入测试文件路径。

demo 会在同一进程内模拟两个 peer：

1. 启动接收端 client。
2. 发送端 connect 接收端。
3. 接收端 accept。
4. 双方通过 `on_transfer_event` 等待 `PL_TRANSFER_EVENT_READY`。
5. 读取 Annex-B H264 文件。
6. 按 `00 00 01` 或 `00 00 00 01` 读取 Annex-B H264 码流。
7. 调用 `pl_session_send_video` 发送。
8. 接收端通过 `on_frame` 收到 Annex-B H264 access unit。
9. 打印发送、接收和 SDK stats。

这个 demo 不做解码和渲染，只验证业务最小 SDK 调用链路。
