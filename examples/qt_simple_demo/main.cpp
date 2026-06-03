#include "pulselink/pulselink_simple.h"

#include <QApplication>
#include <QAudioFormat>
#include <QAudioSink>
#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImage>
#include <QIODevice>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QFontMetrics>
#include <QPlainTextEdit>
#include <QPixmap>
#include <QPushButton>
#include <QSizePolicy>
#include <QSpinBox>
#include <QString>
#include <QThread>
#include <QElapsedTimer>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

class H264Decoder {
public:
    H264Decoder() {
        const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
        if (codec == nullptr) {
            return;
        }
        context_ = avcodec_alloc_context3(codec);
        parser_ = av_parser_init(AV_CODEC_ID_H264);
        frame_ = av_frame_alloc();
        packet_ = av_packet_alloc();
        if (context_ == nullptr || parser_ == nullptr || frame_ == nullptr || packet_ == nullptr) {
            return;
        }
        ready_ = avcodec_open2(context_, codec, nullptr) == 0;
    }

    ~H264Decoder() {
        if (sws_ != nullptr) {
            sws_freeContext(sws_);
        }
        av_packet_free(&packet_);
        av_frame_free(&frame_);
        if (parser_ != nullptr) {
            av_parser_close(parser_);
        }
        avcodec_free_context(&context_);
    }

    bool decodeFrame(const uint8_t *data, size_t size, QImage *out) {
        if (!ready_ || data == nullptr || size == 0 || out == nullptr) {
            return false;
        }

        std::vector<uint8_t> annexb;
        if ((size >= 3 && data[0] == 0x00 && data[1] == 0x00 && data[2] == 0x01) ||
            (size >= 4 && data[0] == 0x00 && data[1] == 0x00 && data[2] == 0x00 && data[3] == 0x01)) {
            annexb.assign(data, data + size);
        } else {
            annexb = {0x00, 0x00, 0x00, 0x01};
            annexb.insert(annexb.end(), data, data + size);
        }

        const uint8_t *input = annexb.data();
        int inputSize = static_cast<int>(annexb.size());
        bool produced = false;
        while (inputSize > 0) {
            uint8_t *parsedData = nullptr;
            int parsedSize = 0;
            int used = av_parser_parse2(parser_,
                                        context_,
                                        &parsedData,
                                        &parsedSize,
                                        input,
                                        inputSize,
                                        AV_NOPTS_VALUE,
                                        AV_NOPTS_VALUE,
                                        0);
            if (used < 0) {
                return false;
            }
            input += used;
            inputSize -= used;
            if (parsedSize > 0 && decodePacket(parsedData, parsedSize, out)) {
                produced = true;
            }
        }
        return produced;
    }

private:
    bool decodePacket(const uint8_t *data, int size, QImage *out) {
        av_packet_unref(packet_);
        if (av_new_packet(packet_, size) != 0) {
            return false;
        }
        std::memcpy(packet_->data, data, static_cast<size_t>(size));
        if (avcodec_send_packet(context_, packet_) != 0) {
            return false;
        }

        bool produced = false;
        while (avcodec_receive_frame(context_, frame_) == 0) {
            QImage image(frame_->width, frame_->height, QImage::Format_RGB888);
            if (image.isNull()) {
                av_frame_unref(frame_);
                continue;
            }

            sws_ = sws_getCachedContext(sws_,
                                        frame_->width,
                                        frame_->height,
                                        static_cast<AVPixelFormat>(frame_->format),
                                        frame_->width,
                                        frame_->height,
                                        AV_PIX_FMT_RGB24,
                                        SWS_BILINEAR,
                                        nullptr,
                                        nullptr,
                                        nullptr);
            if (sws_ == nullptr) {
                av_frame_unref(frame_);
                continue;
            }

            uint8_t *dst[] = {image.bits(), nullptr, nullptr, nullptr};
            int dstStride[] = {static_cast<int>(image.bytesPerLine()), 0, 0, 0};
            sws_scale(sws_, frame_->data, frame_->linesize, 0, frame_->height, dst, dstStride);
            *out = image.copy();
            produced = true;
            av_frame_unref(frame_);
        }
        return produced;
    }

    AVCodecContext *context_ = nullptr;
    AVCodecParserContext *parser_ = nullptr;
    AVFrame *frame_ = nullptr;
    AVPacket *packet_ = nullptr;
    SwsContext *sws_ = nullptr;
    bool ready_ = false;
};

static size_t startCodeSizeAt(const uint8_t *data, size_t size, size_t pos) {
    if (pos + 3 <= size && data[pos] == 0x00 && data[pos + 1] == 0x00 && data[pos + 2] == 0x01) {
        return 3;
    }
    if (pos + 4 <= size && data[pos] == 0x00 && data[pos + 1] == 0x00 &&
        data[pos + 2] == 0x00 && data[pos + 3] == 0x01) {
        return 4;
    }
    return 0;
}

static size_t findStartCode(const uint8_t *data, size_t size, size_t from, size_t *codeSize) {
    for (size_t i = from; i + 3 <= size; ++i) {
        size_t found = startCodeSizeAt(data, size, i);
        if (found != 0) {
            *codeSize = found;
            return i;
        }
    }
    *codeSize = 0;
    return size;
}

static bool isKeyframeFrame(const uint8_t *data, size_t size) {
    if (data == nullptr || size == 0) {
        return false;
    }
    size_t codeSize = 0;
    size_t start = findStartCode(data, size, 0, &codeSize);
    if (start >= size || codeSize == 0) {
        uint8_t type = data[0] & 0x1f;
        return type == 5 || type == 7 || type == 8;
    }
    while (start < size && codeSize != 0) {
        size_t naluStart = start + codeSize;
        if (naluStart < size) {
            uint8_t type = data[naluStart] & 0x1f;
            if (type == 5 || type == 7 || type == 8) {
                return true;
            }
        }
        size_t nextCodeSize = 0;
        start = findStartCode(data, size, naluStart, &nextCodeSize);
        codeSize = nextCodeSize;
    }
    return false;
}

static std::vector<std::vector<uint8_t>> splitAnnexBAccessUnits(const QByteArray &input) {
    std::vector<std::vector<uint8_t>> frames;
    AVCodecParserContext *parser = av_parser_init(AV_CODEC_ID_H264);
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    AVCodecContext *context = codec ? avcodec_alloc_context3(codec) : nullptr;
    if (parser == nullptr || context == nullptr) {
        if (parser != nullptr) {
            av_parser_close(parser);
        }
        avcodec_free_context(&context);
        return frames;
    }

    const auto *data = reinterpret_cast<const uint8_t *>(input.constData());
    int size = input.size();
    while (size > 0) {
        uint8_t *parsedData = nullptr;
        int parsedSize = 0;
        int used = av_parser_parse2(parser,
                                    context,
                                    &parsedData,
                                    &parsedSize,
                                    data,
                                    size,
                                    AV_NOPTS_VALUE,
                                    AV_NOPTS_VALUE,
                                    0);
        if (used < 0) {
            frames.clear();
            break;
        }
        data += used;
        size -= used;
        if (parsedSize > 0) {
            frames.emplace_back(parsedData, parsedData + parsedSize);
        }
    }
    avcodec_free_context(&context);
    av_parser_close(parser);
    return frames;
}

struct EndpointState {
    bool started = false;
    bool connected = false;
    uint64_t sentFrames = 0;
    uint64_t sentBytes = 0;
    uint64_t sentVideoFrames = 0;
    uint64_t sentVideoBytes = 0;
    uint64_t sentAudioFrames = 0;
    uint64_t sentAudioBytes = 0;
    uint64_t recvFrames = 0;
    uint64_t recvBytes = 0;
    uint64_t recvVideoFrames = 0;
    uint64_t recvVideoBytes = 0;
    uint64_t recvAudioFrames = 0;
    uint64_t recvAudioBytes = 0;
    uint64_t decodedFrames = 0;
    uint64_t windowSentVideoFrames = 0;
    uint64_t windowSentVideoBytes = 0;
    uint64_t windowRecvVideoFrames = 0;
    uint64_t windowRecvVideoBytes = 0;
    uint64_t windowSentAudioFrames = 0;
    uint64_t windowSentAudioBytes = 0;
    uint64_t windowRecvAudioFrames = 0;
    uint64_t windowRecvAudioBytes = 0;
    double sentVideoFps = 0.0;
    double recvVideoFps = 0.0;
    double sentVideoKbps = 0.0;
    double recvVideoKbps = 0.0;
    double sentAudioPacketsPerSecond = 0.0;
    double recvAudioPacketsPerSecond = 0.0;
    double sentAudioKbps = 0.0;
    double recvAudioKbps = 0.0;
    QString videoResolution = "-";
    QString lastFrame = "-";
    QString lastDisconnect = "-";
};

class MainWindow : public QWidget {
public:
    MainWindow() {
        setWindowTitle("PulseLink Qt Simple Demo");
        resize(1180, 760);
        serverDecoder_ = std::make_unique<H264Decoder>();
        clientDecoder_ = std::make_unique<H264Decoder>();
        buildUi();
        wireUi();
        uiTimer_ = new QTimer(this);
        connect(uiTimer_, &QTimer::timeout, this, [this] { updateUi(); });
        uiTimer_->start(200);
        statsTimer_.start();
        updateUi();
    }

    ~MainWindow() override {
        stopStreams();
        closeClient();
        stopServer();
    }

private:
    void buildUi() {
        auto *root = new QGridLayout(this);

        serverStart_ = new QPushButton("Server Start");
        serverDisconnect_ = new QPushButton("Server Disconnect");
        serverStop_ = new QPushButton("Server Stop");
        clientConnect_ = new QPushButton("Client Connect");
        clientDisconnect_ = new QPushButton("Client Disconnect");

        auto *serverControlBox = new QGroupBox("Server");
        auto *serverControlLayout = new QGridLayout(serverControlBox);
        listenPort_ = new QSpinBox();
        listenPort_->setRange(10000, 65000);
        listenPort_->setValue(9000);
        serverH264Path_ = new QLineEdit(defaultMediaPath("1080p30fps.h264"));
        serverPcmPath_ = new QLineEdit(defaultMediaPath("server_to_client_numbers_10s.pcm"));
        serverPcmPath_->setPlaceholderText("optional PCM S16LE file");
        browseServerH264_ = new QPushButton("Browse H264");
        browseServerPcm_ = new QPushButton("Browse PCM");
        serverSendVideo_ = new QPushButton("Server Send Video");
        serverSendAudio_ = new QPushButton("Server Send Audio");
        reserveButtonWidth(serverSendVideo_, "Stop Send Video");
        reserveButtonWidth(serverSendAudio_, "Stop Send Audio");
        serverControlLayout->addWidget(new QLabel("Listen Port"), 0, 0);
        serverControlLayout->addWidget(listenPort_, 0, 1);
        serverControlLayout->addWidget(serverStart_, 0, 2);
        serverControlLayout->addWidget(serverDisconnect_, 0, 3);
        serverControlLayout->addWidget(serverStop_, 0, 4);
        serverControlLayout->addWidget(new QLabel("H264"), 1, 0);
        serverControlLayout->addWidget(serverH264Path_, 1, 1, 1, 2);
        serverControlLayout->addWidget(browseServerH264_, 1, 3);
        serverControlLayout->addWidget(serverSendVideo_, 1, 4);
        serverControlLayout->addWidget(new QLabel("PCM"), 2, 0);
        serverControlLayout->addWidget(serverPcmPath_, 2, 1, 1, 2);
        serverControlLayout->addWidget(browseServerPcm_, 2, 3);
        serverControlLayout->addWidget(serverSendAudio_, 2, 4);

        auto *clientControlBox = new QGroupBox("Client");
        auto *clientControlLayout = new QGridLayout(clientControlBox);
        connectIp_ = new QLineEdit("127.0.0.1");
        connectPort_ = new QSpinBox();
        connectPort_->setRange(10000, 65000);
        connectPort_->setValue(9000);
        clientH264Path_ = new QLineEdit(defaultMediaPath("1080p30fps.h264"));
        clientPcmPath_ = new QLineEdit(defaultMediaPath("client_to_server_pcm_audio_testing_10s.pcm"));
        clientPcmPath_->setPlaceholderText("optional PCM S16LE file");
        browseClientH264_ = new QPushButton("Browse H264");
        browseClientPcm_ = new QPushButton("Browse PCM");
        clientSendVideo_ = new QPushButton("Client Send Video");
        clientSendAudio_ = new QPushButton("Client Send Audio");
        reserveButtonWidth(clientSendVideo_, "Stop Send Video");
        reserveButtonWidth(clientSendAudio_, "Stop Send Audio");
        clientControlLayout->addWidget(new QLabel("Connect IP"), 0, 0);
        clientControlLayout->addWidget(connectIp_, 0, 1);
        clientControlLayout->addWidget(new QLabel("Port"), 0, 2);
        clientControlLayout->addWidget(connectPort_, 0, 3);
        clientControlLayout->addWidget(clientConnect_, 0, 4);
        clientControlLayout->addWidget(clientDisconnect_, 0, 5);
        clientControlLayout->addWidget(new QLabel("H264"), 1, 0);
        clientControlLayout->addWidget(clientH264Path_, 1, 1, 1, 3);
        clientControlLayout->addWidget(browseClientH264_, 1, 4);
        clientControlLayout->addWidget(clientSendVideo_, 1, 5);
        clientControlLayout->addWidget(new QLabel("PCM"), 2, 0);
        clientControlLayout->addWidget(clientPcmPath_, 2, 1, 1, 3);
        clientControlLayout->addWidget(browseClientPcm_, 2, 4);
        clientControlLayout->addWidget(clientSendAudio_, 2, 5);

        serverBox_ = new QGroupBox("Server");
        clientBox_ = new QGroupBox("Client");
        auto *serverLayout = new QVBoxLayout(serverBox_);
        auto *clientLayout = new QVBoxLayout(clientBox_);
        serverStatus_ = new QLabel();
        clientStatus_ = new QLabel();
        serverStatus_->setFixedHeight(86);
        clientStatus_->setFixedHeight(86);
        serverStatus_->setWordWrap(false);
        clientStatus_->setWordWrap(false);
        serverStatus_->setMinimumWidth(0);
        clientStatus_->setMinimumWidth(0);
        serverStatus_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        clientStatus_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        serverVideo_ = createVideoLabel("Server decoded video");
        clientVideo_ = createVideoLabel("Client decoded video");
        serverLayout->addWidget(serverStatus_);
        serverLayout->addWidget(serverVideo_);
        clientLayout->addWidget(clientStatus_);
        clientLayout->addWidget(clientVideo_);

        auto *logBox = new QGroupBox("Log");
        auto *logLayout = new QVBoxLayout(logBox);
        log_ = new QPlainTextEdit();
        log_->setReadOnly(true);
        logLayout->addWidget(log_);

        root->addWidget(serverControlBox, 0, 0);
        root->addWidget(clientControlBox, 0, 1);
        root->addWidget(serverBox_, 1, 0);
        root->addWidget(clientBox_, 1, 1);
        root->addWidget(logBox, 2, 0, 1, 2);
        root->setColumnStretch(0, 1);
        root->setColumnStretch(1, 1);
        root->setRowStretch(1, 1);
    }

    void wireUi() {
        connect(serverStart_, &QPushButton::clicked, this, [this] { startServer(); });
        connect(serverDisconnect_, &QPushButton::clicked, this, [this] { disconnectServer(); });
        connect(serverStop_, &QPushButton::clicked, this, [this] {
            stopStreams();
            stopServer();
            updateUi();
        });
        connect(clientConnect_, &QPushButton::clicked, this, [this] { connectClient(); });
        connect(clientDisconnect_, &QPushButton::clicked, this, [this] {
            stopStreams();
            closeClient();
            updateUi();
        });
        connect(clientSendVideo_, &QPushButton::clicked, this, [this] {
            toggleStream(Direction::ClientToServer);
        });
        connect(serverSendVideo_, &QPushButton::clicked, this, [this] {
            toggleStream(Direction::ServerToClient);
        });
        connect(clientSendAudio_, &QPushButton::clicked, this, [this] { toggleClientAudioStream(); });
        connect(serverSendAudio_, &QPushButton::clicked, this, [this] { toggleServerAudioStream(); });
        connect(browseServerH264_, &QPushButton::clicked, this, [this] { browseFile(serverH264Path_, "Select Server H264", "H264 (*.h264 *.264);;All Files (*)"); });
        connect(browseClientH264_, &QPushButton::clicked, this, [this] { browseFile(clientH264Path_, "Select Client H264", "H264 (*.h264 *.264);;All Files (*)"); });
        connect(browseServerPcm_, &QPushButton::clicked, this, [this] { browseFile(serverPcmPath_, "Select Server PCM", "PCM (*.pcm *.raw);;All Files (*)"); });
        connect(browseClientPcm_, &QPushButton::clicked, this, [this] { browseFile(clientPcmPath_, "Select Client PCM", "PCM (*.pcm *.raw);;All Files (*)"); });
    }

    static QLabel *createVideoLabel(const QString &text) {
        auto *label = new QLabel(text);
        label->setMinimumSize(520, 292);
        label->setAlignment(Qt::AlignCenter);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        label->setStyleSheet("background: #101827; color: #d8e0eb;");
        return label;
    }

    static void reserveButtonWidth(QPushButton *button, const QString &widestText) {
        if (button == nullptr) {
            return;
        }
        QFontMetrics metrics(button->font());
        button->setMinimumWidth(metrics.horizontalAdvance(widestText) + 32);
    }

    QString defaultMediaPath(const QString &fileName) const {
#ifdef PULSELINK_MEDIA_DIR
        QString path = QDir(QStringLiteral(PULSELINK_MEDIA_DIR)).absoluteFilePath(fileName);
        if (QFile::exists(path)) {
            return path;
        }
#endif
        path = QDir::current().absoluteFilePath(QString("examples/media/%1").arg(fileName));
        if (QFile::exists(path)) {
            return path;
        }
        return QString("examples/media/%1").arg(fileName);
    }

    void browseFile(QLineEdit *target, const QString &title, const QString &filter) {
        QString path = QFileDialog::getOpenFileName(this, title, QString(), filter);
        if (!path.isEmpty() && target != nullptr) {
            target->setText(path);
        }
    }

    static void onServerConnected(void *userData) {
        auto *self = static_cast<MainWindow *>(userData);
        QMetaObject::invokeMethod(self, [self] {
            self->server_.connected = true;
            self->appendLog("server connected");
            self->updateUi();
        }, Qt::QueuedConnection);
    }

    static void onClientConnected(void *userData) {
        auto *self = static_cast<MainWindow *>(userData);
        QMetaObject::invokeMethod(self, [self] {
            self->client_.connected = true;
            self->appendLog("client connected");
            self->updateUi();
        }, Qt::QueuedConnection);
    }

    static void onServerFrame(void *userData, const pl_simple_frame_t *frame) {
        auto *self = static_cast<MainWindow *>(userData);
        if (frame == nullptr || frame->data == nullptr || frame->size == 0) {
            return;
        }
        QByteArray copy(reinterpret_cast<const char *>(frame->data), static_cast<qsizetype>(frame->size));
        uint64_t pts = frame->pts_us;
        int keyframe = frame->keyframe;
        pl_simple_frame_type_t type = frame->type;
        QMetaObject::invokeMethod(self, [self, copy, pts, keyframe, type] {
            self->handleFrame(self->server_,
                              self->serverDecoder_.get(),
                              self->serverVideo_,
                              self->serverAudioSink_,
                              self->serverAudioDevice_,
                              copy,
                              pts,
                              keyframe,
                              type);
        }, Qt::QueuedConnection);
    }

    static void onClientFrame(void *userData, const pl_simple_frame_t *frame) {
        auto *self = static_cast<MainWindow *>(userData);
        if (frame == nullptr || frame->data == nullptr || frame->size == 0) {
            return;
        }
        QByteArray copy(reinterpret_cast<const char *>(frame->data), static_cast<qsizetype>(frame->size));
        uint64_t pts = frame->pts_us;
        int keyframe = frame->keyframe;
        pl_simple_frame_type_t type = frame->type;
        QMetaObject::invokeMethod(self, [self, copy, pts, keyframe, type] {
            self->handleFrame(self->client_,
                              self->clientDecoder_.get(),
                              self->clientVideo_,
                              self->clientAudioSink_,
                              self->clientAudioDevice_,
                              copy,
                              pts,
                              keyframe,
                              type);
        }, Qt::QueuedConnection);
    }

    static void onServerDisconnected(void *userData, int reason) {
        auto *self = static_cast<MainWindow *>(userData);
        QMetaObject::invokeMethod(self, [self, reason] {
            self->server_.connected = false;
            self->server_.lastDisconnect = QString::number(reason);
            self->stopStreams();
            self->resetAudio(self->serverAudioSink_, self->serverAudioDevice_);
            self->appendLog(QString("server disconnected reason=%1").arg(reason));
            self->updateUi();
        }, Qt::QueuedConnection);
    }

    static void onClientDisconnected(void *userData, int reason) {
        auto *self = static_cast<MainWindow *>(userData);
        QMetaObject::invokeMethod(self, [self, reason] {
            self->client_.connected = false;
            self->client_.lastDisconnect = QString::number(reason);
            self->stopStreams();
            self->releaseClientAfterDisconnect();
            self->appendLog(QString("client disconnected reason=%1").arg(reason));
            self->updateUi();
        }, Qt::QueuedConnection);
    }

    void startServer() {
        if (serverHandle_ != nullptr) {
            return;
        }
        pl_simple_callbacks_t callbacks{};
        callbacks.on_connected = onServerConnected;
        callbacks.on_frame = onServerFrame;
        callbacks.on_disconnected = onServerDisconnected;
        callbacks.user_data = this;
        pl_result_t rc = pl_simple_server_start(static_cast<uint16_t>(listenPort_->value()), &callbacks, &serverHandle_);
        if (rc != PL_OK) {
            appendLog(QString("pl_simple_server_start failed rc=%1").arg(static_cast<int>(rc)));
            return;
        }
        server_ = EndpointState{};
        server_.started = true;
        appendLog(QString("server listening on 127.0.0.1:%1").arg(listenPort_->value()));
        updateUi();
    }

    void disconnectServer() {
        if (serverHandle_ == nullptr) {
            return;
        }
        stopStreams();
        pl_result_t rc = pl_simple_server_disconnect(serverHandle_);
        if (rc == PL_OK) {
            server_.connected = false;
            releaseClientAfterDisconnect();
            appendLog("server disconnected current client");
        } else {
            appendLog(QString("pl_simple_server_disconnect failed rc=%1").arg(static_cast<int>(rc)));
        }
        updateUi();
    }

    void connectClient() {
        if (clientHandle_ != nullptr) {
            return;
        }
        pl_simple_callbacks_t callbacks{};
        callbacks.on_connected = onClientConnected;
        callbacks.on_frame = onClientFrame;
        callbacks.on_disconnected = onClientDisconnected;
        callbacks.user_data = this;
        QByteArray connectIp = connectIp_->text().trimmed().toUtf8();
        if (connectIp.isEmpty()) {
            appendLog("connect IP is empty");
            return;
        }
        pl_result_t rc = pl_simple_client_connect(connectIp.constData(),
                                                  static_cast<uint16_t>(connectPort_->value()),
                                                  &callbacks,
                                                  &clientHandle_);
        if (rc != PL_OK) {
            appendLog(QString("pl_simple_client_connect failed rc=%1").arg(static_cast<int>(rc)));
            return;
        }
        client_ = EndpointState{};
        client_.started = true;
        appendLog(QString("client connecting to %1:%2")
                      .arg(QString::fromUtf8(connectIp))
                      .arg(connectPort_->value()));
        updateUi();
    }

    enum class Direction {
        ClientToServer,
        ServerToClient
    };

    void toggleStream(Direction direction) {
        if (direction == Direction::ClientToServer && clientToServerRunning_.load()) {
            stopClientToServerStream();
            updateUi();
            return;
        }
        if (direction == Direction::ServerToClient && serverToClientRunning_.load()) {
            stopServerToClientStream();
            updateUi();
            return;
        }
        if (!server_.connected || !client_.connected) {
            appendLog("wait for both endpoints to connect before sending");
            return;
        }
        if (direction == Direction::ClientToServer) {
            startClientToServerStream();
        }
        if (direction == Direction::ServerToClient) {
            startServerToClientStream();
        }
    }

    std::vector<std::vector<uint8_t>> loadH264Frames(QLineEdit *pathEdit) {
        QFile file(pathEdit != nullptr ? pathEdit->text() : QString());
        if (!file.open(QIODevice::ReadOnly)) {
            appendLog("failed to open H264 file");
            return {};
        }
        auto frames = splitAnnexBAccessUnits(file.readAll());
        if (frames.empty()) {
            appendLog("no Annex-B H264 frame found");
        }
        return frames;
    }

    void startClientToServerStream() {
        auto frames = loadH264Frames(clientH264Path_);
        if (frames.empty()) {
            return;
        }
        stopClientToServerStream();
        stopClientToServer_.store(false);
        clientToServerRunning_.store(true);
        clientToServerThread_ = std::thread([this, frames = std::move(frames)] {
            uint64_t ptsUs = 0;
            while (!stopClientToServer_.load()) {
                for (const auto &frame : frames) {
                    if (stopClientToServer_.load()) {
                        break;
                    }
                    sendClientFrame(frame, ptsUs);
                    ptsUs += 33333;
                    QThread::msleep(33);
                }
            }
            clientToServerRunning_.store(false);
            QMetaObject::invokeMethod(this, [this] {
                appendLog("client -> server H264 stream stopped");
                updateUi();
            }, Qt::QueuedConnection);
        });
        appendLog("client -> server H264 stream started");
        updateUi();
    }

    void startServerToClientStream() {
        auto frames = loadH264Frames(serverH264Path_);
        if (frames.empty()) {
            return;
        }
        stopServerToClientStream();
        stopServerToClient_.store(false);
        serverToClientRunning_.store(true);
        serverToClientThread_ = std::thread([this, frames = std::move(frames)] {
            uint64_t ptsUs = 0;
            while (!stopServerToClient_.load()) {
                for (const auto &frame : frames) {
                    if (stopServerToClient_.load()) {
                        break;
                    }
                    sendServerFrame(frame, ptsUs);
                    ptsUs += 33333;
                    QThread::msleep(33);
                }
            }
            serverToClientRunning_.store(false);
            QMetaObject::invokeMethod(this, [this] {
                appendLog("server -> client H264 stream stopped");
                updateUi();
            }, Qt::QueuedConnection);
        });
        appendLog("server -> client H264 stream started");
        updateUi();
    }

    void sendClientFrame(const std::vector<uint8_t> &frame, uint64_t ptsUs) {
        if (clientHandle_ == nullptr) {
            return;
        }
        pl_result_t rc = pl_simple_client_send_h264(clientHandle_,
                                                    frame.data(),
                                                    frame.size(),
                                                    ptsUs,
                                                    isKeyframeFrame(frame.data(), frame.size()) ? 1 : 0);
        QMetaObject::invokeMethod(this, [this, rc, size = frame.size()] {
            if (rc == PL_OK) {
                client_.sentFrames++;
                client_.sentBytes += static_cast<uint64_t>(size);
                client_.sentVideoFrames++;
                client_.sentVideoBytes += static_cast<uint64_t>(size);
                client_.windowSentVideoFrames++;
                client_.windowSentVideoBytes += static_cast<uint64_t>(size);
            } else {
                stopClientToServer_.store(true);
                clientToServerRunning_.store(false);
                appendLog(QString("client send H264 failed rc=%1").arg(static_cast<int>(rc)));
            }
            updateUi();
        }, Qt::QueuedConnection);
    }

    void sendServerFrame(const std::vector<uint8_t> &frame, uint64_t ptsUs) {
        if (serverHandle_ == nullptr) {
            return;
        }
        pl_result_t rc = pl_simple_server_send_h264(serverHandle_,
                                                    frame.data(),
                                                    frame.size(),
                                                    ptsUs,
                                                    isKeyframeFrame(frame.data(), frame.size()) ? 1 : 0);
        QMetaObject::invokeMethod(this, [this, rc, size = frame.size()] {
            if (rc == PL_OK) {
                server_.sentFrames++;
                server_.sentBytes += static_cast<uint64_t>(size);
                server_.sentVideoFrames++;
                server_.sentVideoBytes += static_cast<uint64_t>(size);
                server_.windowSentVideoFrames++;
                server_.windowSentVideoBytes += static_cast<uint64_t>(size);
            } else {
                stopServerToClient_.store(true);
                serverToClientRunning_.store(false);
                appendLog(QString("server send H264 failed rc=%1").arg(static_cast<int>(rc)));
            }
            updateUi();
        }, Qt::QueuedConnection);
    }

    void toggleClientAudioStream() {
        if (clientAudioRunning_.load()) {
            stopClientAudioStream();
            updateUi();
            return;
        }
        startClientAudioStream();
    }

    void toggleServerAudioStream() {
        if (serverAudioRunning_.load()) {
            stopServerAudioStream();
            updateUi();
            return;
        }
        startServerAudioStream();
    }

    std::vector<QByteArray> loadPcmFrames(QLineEdit *pathEdit) {
        static const char silence[1920] = {0};
        if (pathEdit == nullptr || pathEdit->text().isEmpty()) {
            return {QByteArray(silence, static_cast<qsizetype>(sizeof(silence)))};
        }
        QFile file(pathEdit->text());
        if (!file.open(QIODevice::ReadOnly)) {
            appendLog("failed to open PCM file; sending silence");
            return {QByteArray(silence, static_cast<qsizetype>(sizeof(silence)))};
        }
        QByteArray data = file.readAll();
        if (data.isEmpty()) {
            appendLog("empty PCM file; sending silence");
            return {QByteArray(silence, static_cast<qsizetype>(sizeof(silence)))};
        }
        std::vector<QByteArray> frames;
        for (qsizetype offset = 0; offset < data.size(); offset += 1920) {
            QByteArray frame = data.mid(offset, 1920);
            if ((frame.size() % 2) != 0) {
                frame.append('\0');
            }
            frames.push_back(std::move(frame));
        }
        return frames;
    }

    void startClientAudioStream() {
        if (clientHandle_ == nullptr || !client_.connected) {
            appendLog("client is not connected");
            return;
        }
        auto frames = loadPcmFrames(clientPcmPath_);
        if (frames.empty()) {
            return;
        }
        stopClientAudioStream();
        stopClientAudio_.store(false);
        clientAudioRunning_.store(true);
        clientAudioThread_ = std::thread([this, frames = std::move(frames)] {
            uint64_t ptsUs = 0;
            auto nextSendTime = std::chrono::steady_clock::now();
            while (!stopClientAudio_.load()) {
                for (const auto &frame : frames) {
                    if (stopClientAudio_.load()) {
                        break;
                    }
                    sendClientPcmFrame(frame, ptsUs);
                    const uint64_t durationUs = pcmDurationUs(frame);
                    ptsUs += durationUs;
                    nextSendTime += std::chrono::microseconds(durationUs);
                    std::this_thread::sleep_until(nextSendTime);
                }
            }
            clientAudioRunning_.store(false);
            QMetaObject::invokeMethod(this, [this] {
                appendLog("client -> server PCM stream stopped");
                updateUi();
            }, Qt::QueuedConnection);
        });
        appendLog("client -> server PCM stream started");
        updateUi();
    }

    void startServerAudioStream() {
        if (serverHandle_ == nullptr || !server_.connected) {
            appendLog("server is not connected");
            return;
        }
        auto frames = loadPcmFrames(serverPcmPath_);
        if (frames.empty()) {
            return;
        }
        stopServerAudioStream();
        stopServerAudio_.store(false);
        serverAudioRunning_.store(true);
        serverAudioThread_ = std::thread([this, frames = std::move(frames)] {
            uint64_t ptsUs = 0;
            auto nextSendTime = std::chrono::steady_clock::now();
            while (!stopServerAudio_.load()) {
                for (const auto &frame : frames) {
                    if (stopServerAudio_.load()) {
                        break;
                    }
                    sendServerPcmFrame(frame, ptsUs);
                    const uint64_t durationUs = pcmDurationUs(frame);
                    ptsUs += durationUs;
                    nextSendTime += std::chrono::microseconds(durationUs);
                    std::this_thread::sleep_until(nextSendTime);
                }
            }
            serverAudioRunning_.store(false);
            QMetaObject::invokeMethod(this, [this] {
                appendLog("server -> client PCM stream stopped");
                updateUi();
            }, Qt::QueuedConnection);
        });
        appendLog("server -> client PCM stream started");
        updateUi();
    }

    void sendClientPcmFrame(const QByteArray &pcm, uint64_t ptsUs) {
        if (clientHandle_ == nullptr) {
            return;
        }
        pl_result_t rc = pl_simple_client_send_pcm_s16le(clientHandle_,
                                                         reinterpret_cast<const uint8_t *>(pcm.constData()),
                                                         static_cast<size_t>(pcm.size()),
                                                         ptsUs);
        QMetaObject::invokeMethod(this, [this, rc, size = pcm.size()] {
            if (rc == PL_OK) {
                client_.sentFrames++;
                client_.sentBytes += static_cast<uint64_t>(size);
                client_.sentAudioFrames++;
                client_.sentAudioBytes += static_cast<uint64_t>(size);
                client_.windowSentAudioFrames++;
                client_.windowSentAudioBytes += static_cast<uint64_t>(size);
            } else {
                stopClientAudio_.store(true);
                clientAudioRunning_.store(false);
                appendLog(QString("client send PCM failed rc=%1").arg(static_cast<int>(rc)));
            }
            updateUi();
        }, Qt::QueuedConnection);
    }

    void sendServerPcmFrame(const QByteArray &pcm, uint64_t ptsUs) {
        if (serverHandle_ == nullptr) {
            return;
        }
        pl_result_t rc = pl_simple_server_send_pcm_s16le(serverHandle_,
                                                         reinterpret_cast<const uint8_t *>(pcm.constData()),
                                                         static_cast<size_t>(pcm.size()),
                                                         ptsUs);
        QMetaObject::invokeMethod(this, [this, rc, size = pcm.size()] {
            if (rc == PL_OK) {
                server_.sentFrames++;
                server_.sentBytes += static_cast<uint64_t>(size);
                server_.sentAudioFrames++;
                server_.sentAudioBytes += static_cast<uint64_t>(size);
                server_.windowSentAudioFrames++;
                server_.windowSentAudioBytes += static_cast<uint64_t>(size);
            } else {
                stopServerAudio_.store(true);
                serverAudioRunning_.store(false);
                appendLog(QString("server send PCM failed rc=%1").arg(static_cast<int>(rc)));
            }
            updateUi();
        }, Qt::QueuedConnection);
    }

    static uint64_t pcmDurationUs(const QByteArray &pcm) {
        return (static_cast<uint64_t>(pcm.size()) / 2u) * 1000000u / 48000u;
    }

    void handleFrame(EndpointState &endpoint,
                     H264Decoder *decoder,
                     QLabel *video,
                     QAudioSink *&audioSink,
                     QIODevice *&audioDevice,
                     const QByteArray &data,
                     uint64_t ptsUs,
                     int keyframe,
                     pl_simple_frame_type_t type) {
        endpoint.recvFrames++;
        endpoint.recvBytes += static_cast<uint64_t>(data.size());
        if (type == PL_SIMPLE_FRAME_H264) {
            endpoint.recvVideoFrames++;
            endpoint.recvVideoBytes += static_cast<uint64_t>(data.size());
            endpoint.windowRecvVideoFrames++;
            endpoint.windowRecvVideoBytes += static_cast<uint64_t>(data.size());
            endpoint.lastFrame = QString("H264 size=%1 pts=%2 keyframe=%3")
                                     .arg(data.size())
                                     .arg(ptsUs)
                                     .arg(keyframe);
            QImage image;
            if (decoder != nullptr &&
                decoder->decodeFrame(reinterpret_cast<const uint8_t *>(data.constData()),
                                     static_cast<size_t>(data.size()),
                                     &image)) {
                endpoint.decodedFrames++;
                endpoint.videoResolution = QString("%1x%2").arg(image.width()).arg(image.height());
                video->setPixmap(QPixmap::fromImage(image).scaled(video->size(),
                                                                   Qt::KeepAspectRatio,
                                                                   Qt::SmoothTransformation));
            }
        } else if (type == PL_SIMPLE_FRAME_PCM_S16LE) {
            endpoint.recvAudioFrames++;
            endpoint.recvAudioBytes += static_cast<uint64_t>(data.size());
            endpoint.windowRecvAudioFrames++;
            endpoint.windowRecvAudioBytes += static_cast<uint64_t>(data.size());
            endpoint.lastFrame = QString("PCM_S16LE size=%1 pts=%2").arg(data.size()).arg(ptsUs);
            playPcm(audioSink, audioDevice, data);
        }
    }

    void playPcm(QAudioSink *&sink, QIODevice *&device, const QByteArray &data) {
        if (data.isEmpty()) {
            return;
        }
        if (sink == nullptr || device == nullptr) {
            QAudioFormat format;
            format.setSampleRate(48000);
            format.setChannelCount(1);
            format.setSampleFormat(QAudioFormat::Int16);
            sink = new QAudioSink(format, this);
            sink->setBufferSize(48000);
            device = sink->start();
            if (device == nullptr) {
                appendLog("failed to start PCM audio output");
                resetAudio(sink, device);
                return;
            }
        }
        qint64 written = device->write(data.constData(), data.size());
        if (written < 0) {
            appendLog("failed to write PCM audio output");
            resetAudio(sink, device);
        }
    }

    void resetAudio(QAudioSink *&sink, QIODevice *&device) {
        device = nullptr;
        if (sink != nullptr) {
            sink->stop();
            sink->deleteLater();
            sink = nullptr;
        }
    }

    void closeClient() {
        releaseClientAfterDisconnect();
    }

    void releaseClientAfterDisconnect() {
        pl_simple_client_t *client = clientHandle_;
        clientHandle_ = nullptr;
        if (client != nullptr) {
            pl_simple_client_disconnect(client);
        }
        resetAudio(clientAudioSink_, clientAudioDevice_);
        client_.started = false;
        client_.connected = false;
    }

    void stopServer() {
        if (serverHandle_ != nullptr) {
            pl_simple_server_stop(serverHandle_);
            serverHandle_ = nullptr;
        }
        resetAudio(serverAudioSink_, serverAudioDevice_);
        server_.started = false;
        server_.connected = false;
        client_.connected = false;
    }

    void stopStreams() {
        stopClientToServerStream();
        stopServerToClientStream();
        stopClientAudioStream();
        stopServerAudioStream();
    }

    void stopClientToServerStream() {
        stopClientToServer_.store(true);
        if (clientToServerThread_.joinable()) {
            clientToServerThread_.join();
        }
        clientToServerRunning_.store(false);
    }

    void stopServerToClientStream() {
        stopServerToClient_.store(true);
        if (serverToClientThread_.joinable()) {
            serverToClientThread_.join();
        }
        serverToClientRunning_.store(false);
    }

    void stopClientAudioStream() {
        stopClientAudio_.store(true);
        if (clientAudioThread_.joinable()) {
            clientAudioThread_.join();
        }
        clientAudioRunning_.store(false);
    }

    void stopServerAudioStream() {
        stopServerAudio_.store(true);
        if (serverAudioThread_.joinable()) {
            serverAudioThread_.join();
        }
        serverAudioRunning_.store(false);
    }

    void updateUi() {
        updateRateStats();
        setLabelTextIfChanged(serverStatus_, formatStatus("server", server_));
        setLabelTextIfChanged(clientStatus_, formatStatus("client", client_));
        serverStart_->setEnabled(serverHandle_ == nullptr);
        serverDisconnect_->setEnabled(serverHandle_ != nullptr && server_.connected);
        serverStop_->setEnabled(serverHandle_ != nullptr);
        clientConnect_->setEnabled(serverHandle_ != nullptr && clientHandle_ == nullptr);
        clientDisconnect_->setEnabled(clientHandle_ != nullptr);
        bool connected = server_.connected && client_.connected;
        clientSendVideo_->setEnabled(connected);
        clientSendAudio_->setEnabled(connected);
        serverSendVideo_->setEnabled(connected);
        serverSendAudio_->setEnabled(connected);
        clientSendVideo_->setText(clientToServerRunning_.load() ? "Stop Send Video" : "Client Send Video");
        clientSendAudio_->setText(clientAudioRunning_.load() ? "Stop Send Audio" : "Client Send Audio");
        serverSendVideo_->setText(serverToClientRunning_.load() ? "Stop Send Video" : "Server Send Video");
        serverSendAudio_->setText(serverAudioRunning_.load() ? "Stop Send Audio" : "Server Send Audio");
    }

    static QString formatStatus(const QString &name, const EndpointState &state) {
        return QString("%1  started:%2  connected:%3  decoded:%4\n"
                       "Total  sent:%5/%6  recv:%7/%8\n"
                       "Video  H264 %9  sent:%10 fps %11  recv:%12 fps %13\n"
                       "Audio  PCM 48k mono S16LE  sent:%14 pkt/s %15  recv:%16 pkt/s %17")
            .arg(name)
            .arg(state.started ? "yes" : "no")
            .arg(state.connected ? "yes" : "no")
            .arg(state.decodedFrames)
            .arg(state.sentFrames)
            .arg(formatBytes(state.sentBytes))
            .arg(state.recvFrames)
            .arg(formatBytes(state.recvBytes))
            .arg(state.videoResolution)
            .arg(formatRate(state.sentVideoFps))
            .arg(formatKbps(state.sentVideoKbps))
            .arg(formatRate(state.recvVideoFps))
            .arg(formatKbps(state.recvVideoKbps))
            .arg(formatRate(state.sentAudioPacketsPerSecond))
            .arg(formatKbps(state.sentAudioKbps))
            .arg(formatRate(state.recvAudioPacketsPerSecond))
            .arg(formatKbps(state.recvAudioKbps));
    }

    static QString formatBytes(uint64_t bytes) {
        const double value = static_cast<double>(bytes);
        if (bytes >= 1024ull * 1024ull) {
            return QString::number(value / (1024.0 * 1024.0), 'f', 2) + " MB";
        }
        if (bytes >= 1024ull) {
            return QString::number(value / 1024.0, 'f', 1) + " KB";
        }
        return QString::number(bytes) + " B";
    }

    static QString formatRate(double value) {
        return QString::number(value, 'f', 1);
    }

    static QString formatKbps(double value) {
        return QString::number(value, 'f', 1) + " kbps";
    }

    static void updateEndpointRates(EndpointState &state, double seconds) {
        if (seconds <= 0.0) {
            return;
        }
        state.sentVideoFps = static_cast<double>(state.windowSentVideoFrames) / seconds;
        state.recvVideoFps = static_cast<double>(state.windowRecvVideoFrames) / seconds;
        state.sentVideoKbps = static_cast<double>(state.windowSentVideoBytes) * 8.0 / seconds / 1000.0;
        state.recvVideoKbps = static_cast<double>(state.windowRecvVideoBytes) * 8.0 / seconds / 1000.0;
        state.sentAudioPacketsPerSecond = static_cast<double>(state.windowSentAudioFrames) / seconds;
        state.recvAudioPacketsPerSecond = static_cast<double>(state.windowRecvAudioFrames) / seconds;
        state.sentAudioKbps = static_cast<double>(state.windowSentAudioBytes) * 8.0 / seconds / 1000.0;
        state.recvAudioKbps = static_cast<double>(state.windowRecvAudioBytes) * 8.0 / seconds / 1000.0;
        state.windowSentVideoFrames = 0;
        state.windowRecvVideoFrames = 0;
        state.windowSentVideoBytes = 0;
        state.windowRecvVideoBytes = 0;
        state.windowSentAudioFrames = 0;
        state.windowRecvAudioFrames = 0;
        state.windowSentAudioBytes = 0;
        state.windowRecvAudioBytes = 0;
    }

    void updateRateStats() {
        if (!statsTimer_.isValid() || statsTimer_.elapsed() < 1000) {
            return;
        }
        double seconds = static_cast<double>(statsTimer_.restart()) / 1000.0;
        updateEndpointRates(server_, seconds);
        updateEndpointRates(client_, seconds);
    }

    static void setLabelTextIfChanged(QLabel *label, const QString &text) {
        if (label != nullptr && label->text() != text) {
            label->setText(text);
        }
    }

    void appendLog(const QString &line) {
        log_->appendPlainText(line);
    }

    pl_simple_server_t *serverHandle_ = nullptr;
    pl_simple_client_t *clientHandle_ = nullptr;
    EndpointState server_;
    EndpointState client_;
    std::unique_ptr<H264Decoder> serverDecoder_;
    std::unique_ptr<H264Decoder> clientDecoder_;
    QAudioSink *serverAudioSink_ = nullptr;
    QAudioSink *clientAudioSink_ = nullptr;
    QIODevice *serverAudioDevice_ = nullptr;
    QIODevice *clientAudioDevice_ = nullptr;
    std::thread clientToServerThread_;
    std::thread serverToClientThread_;
    std::thread clientAudioThread_;
    std::thread serverAudioThread_;
    std::atomic<bool> stopClientToServer_{false};
    std::atomic<bool> stopServerToClient_{false};
    std::atomic<bool> stopClientAudio_{false};
    std::atomic<bool> stopServerAudio_{false};
    std::atomic<bool> clientToServerRunning_{false};
    std::atomic<bool> serverToClientRunning_{false};
    std::atomic<bool> clientAudioRunning_{false};
    std::atomic<bool> serverAudioRunning_{false};
    QTimer *uiTimer_ = nullptr;
    QElapsedTimer statsTimer_;

    QGroupBox *serverBox_ = nullptr;
    QGroupBox *clientBox_ = nullptr;
    QSpinBox *listenPort_ = nullptr;
    QLineEdit *connectIp_ = nullptr;
    QSpinBox *connectPort_ = nullptr;
    QLineEdit *serverH264Path_ = nullptr;
    QLineEdit *serverPcmPath_ = nullptr;
    QLineEdit *clientH264Path_ = nullptr;
    QLineEdit *clientPcmPath_ = nullptr;
    QPushButton *browseServerH264_ = nullptr;
    QPushButton *browseServerPcm_ = nullptr;
    QPushButton *browseClientH264_ = nullptr;
    QPushButton *browseClientPcm_ = nullptr;
    QPushButton *serverStart_ = nullptr;
    QPushButton *serverDisconnect_ = nullptr;
    QPushButton *serverStop_ = nullptr;
    QPushButton *clientConnect_ = nullptr;
    QPushButton *clientDisconnect_ = nullptr;
    QPushButton *serverSendVideo_ = nullptr;
    QPushButton *serverSendAudio_ = nullptr;
    QPushButton *clientSendVideo_ = nullptr;
    QPushButton *clientSendAudio_ = nullptr;
    QLabel *serverStatus_ = nullptr;
    QLabel *clientStatus_ = nullptr;
    QLabel *serverVideo_ = nullptr;
    QLabel *clientVideo_ = nullptr;
    QPlainTextEdit *log_ = nullptr;
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    MainWindow window;
    window.show();
    return app.exec();
}
