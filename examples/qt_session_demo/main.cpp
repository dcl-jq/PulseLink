#include "pulselink/pulselink.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QPlainTextEdit>
#include <QPixmap>
#include <QPushButton>
#include <QSizePolicy>
#include <QSpinBox>
#include <QString>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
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
        rgbFrame_ = av_frame_alloc();
        packet_ = av_packet_alloc();
        if (context_ == nullptr || parser_ == nullptr || frame_ == nullptr || rgbFrame_ == nullptr || packet_ == nullptr) {
            return;
        }
        ready_ = avcodec_open2(context_, codec, nullptr) == 0;
    }

    ~H264Decoder() {
        if (sws_ != nullptr) {
            sws_freeContext(sws_);
        }
        av_packet_free(&packet_);
        av_frame_free(&rgbFrame_);
        av_frame_free(&frame_);
        if (parser_ != nullptr) {
            av_parser_close(parser_);
        }
        avcodec_free_context(&context_);
    }

    bool decodeNalu(const uint8_t *data, size_t size, QImage *out) {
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
    AVFrame *rgbFrame_ = nullptr;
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
    if (parser == nullptr) {
        return frames;
    }
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    AVCodecContext *context = codec ? avcodec_alloc_context3(codec) : nullptr;
    if (context == nullptr) {
        av_parser_close(parser);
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

struct PeerState {
    pl_client_t *client = nullptr;
    pl_session_t *session = nullptr;
    pl_session_t *pending = nullptr;
    QString remoteInfo = "-";
    bool ready = false;
    bool remoteClosed = false;
    bool signalingDisconnected = false;
    uint64_t frames = 0;
    uint64_t bytes = 0;
};

class MainWindow : public QWidget {
public:
    MainWindow() {
        setWindowTitle("PulseLink Qt Session Demo");
        resize(1180, 760);
        buildUi();
        wireUi();
        decoder_ = std::make_unique<H264Decoder>();
    }

    ~MainWindow() override {
        closePeer(caller_);
        closePeer(callee_);
    }

private:
    void buildUi() {
        auto *root = new QGridLayout(this);

        callerBox_ = new QGroupBox("Caller");
        calleeBox_ = new QGroupBox("Callee");
        videoBox_ = new QGroupBox("Callee Decoded Video");
        logBox_ = new QGroupBox("Log");
        callerBox_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        calleeBox_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

        auto *callerLayout = new QGridLayout(callerBox_);
        callerPort_ = new QSpinBox();
        callerPort_->setRange(10000, 65000);
        callerPort_->setValue(46010);
        callerStatus_ = new QLabel("idle");
        callerStart_ = new QPushButton("Start Client");
        callerStop_ = new QPushButton("Stop Client");
        callerConnect_ = new QPushButton("Connect");
        callerSend_ = new QPushButton("Send H264");
        callerClose_ = new QPushButton("Close Session");
        QString defaultSample = QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../../../examples/media/sample.h264");
        if (!QFile::exists(defaultSample)) {
            defaultSample = "examples/media/sample.h264";
        }
        h264Path_ = new QLineEdit(defaultSample);
        browseH264_ = new QPushButton("Browse");
        callerStats_ = new QLabel("sent=0 bytes=0");
        callerPeerInfo_ = new QLabel("-");
        callerPeerInfo_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        callerPeerInfo_->setWordWrap(true);
        callerLayout->addWidget(new QLabel("Listen port"), 0, 0);
        callerLayout->addWidget(callerPort_, 0, 1);
        callerLayout->addWidget(new QLabel("Status"), 1, 0);
        callerLayout->addWidget(callerStatus_, 1, 1);
        callerLayout->addWidget(callerStart_, 2, 0);
        callerLayout->addWidget(callerStop_, 2, 1);
        callerLayout->addWidget(callerConnect_, 2, 2);
        callerLayout->addWidget(callerSend_, 3, 0);
        callerLayout->addWidget(callerClose_, 3, 1);
        callerLayout->addWidget(new QLabel("H264 file"), 4, 0);
        callerLayout->addWidget(h264Path_, 4, 1);
        callerLayout->addWidget(browseH264_, 4, 2);
        callerLayout->addWidget(callerStats_, 5, 0, 1, 3);
        callerLayout->addWidget(new QLabel("Remote"), 6, 0);
        callerLayout->addWidget(callerPeerInfo_, 6, 1, 1, 2);

        auto *calleeLayout = new QGridLayout(calleeBox_);
        calleePort_ = new QSpinBox();
        calleePort_->setRange(10000, 65000);
        calleePort_->setValue(46020);
        calleeStatus_ = new QLabel("idle");
        calleeStart_ = new QPushButton("Start Client");
        calleeStop_ = new QPushButton("Stop Client");
        calleeAccept_ = new QPushButton("Accept");
        calleeReject_ = new QPushButton("Reject");
        calleeClose_ = new QPushButton("Close Session");
        calleeStats_ = new QLabel("received=0 bytes=0 decoded=0");
        calleePeerInfo_ = new QLabel("-");
        calleePeerInfo_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        calleePeerInfo_->setWordWrap(true);
        calleeLayout->addWidget(new QLabel("Listen port"), 0, 0);
        calleeLayout->addWidget(calleePort_, 0, 1);
        calleeLayout->addWidget(new QLabel("Status"), 1, 0);
        calleeLayout->addWidget(calleeStatus_, 1, 1);
        calleeLayout->addWidget(calleeStart_, 2, 0);
        calleeLayout->addWidget(calleeStop_, 2, 1);
        calleeLayout->addWidget(calleeAccept_, 3, 0);
        calleeLayout->addWidget(calleeReject_, 3, 1);
        calleeLayout->addWidget(calleeClose_, 3, 2);
        calleeLayout->addWidget(calleeStats_, 4, 0, 1, 3);
        calleeLayout->addWidget(new QLabel("Remote"), 5, 0);
        calleeLayout->addWidget(calleePeerInfo_, 5, 1, 1, 2);

        auto *videoLayout = new QVBoxLayout(videoBox_);
        videoLabel_ = new QLabel("No decoded frame");
        videoLabel_->setMinimumSize(640, 360);
        videoLabel_->setAlignment(Qt::AlignCenter);
        videoLabel_->setStyleSheet("background: #101827; color: #d8e0eb;");
        videoLayout->addWidget(videoLabel_);

        auto *logLayout = new QVBoxLayout(logBox_);
        log_ = new QPlainTextEdit();
        log_->setReadOnly(true);
        logLayout->addWidget(log_);

        root->addWidget(callerBox_, 0, 0);
        root->addWidget(calleeBox_, 0, 1);
        root->addWidget(videoBox_, 1, 0, 1, 2);
        root->addWidget(logBox_, 2, 0, 1, 2);
        root->setColumnStretch(0, 1);
        root->setColumnStretch(1, 1);

        calleeAccept_->setEnabled(false);
        calleeReject_->setEnabled(false);
        callerStop_->setEnabled(false);
        calleeStop_->setEnabled(false);
        callerClose_->setEnabled(false);
        calleeClose_->setEnabled(false);
        callerConnect_->setEnabled(false);
        callerSend_->setEnabled(false);
    }

    void wireUi() {
        connect(callerStart_, &QPushButton::clicked, this, [this] { startCallerClient(); });
        connect(calleeStart_, &QPushButton::clicked, this, [this] { startCalleeClient(); });
        connect(callerStop_, &QPushButton::clicked, this, [this] { stopClient(caller_, "caller"); updateUi(); });
        connect(calleeStop_, &QPushButton::clicked, this, [this] { stopClient(callee_, "callee"); updateUi(); });
        connect(callerConnect_, &QPushButton::clicked, this, [this] { connectCaller(); });
        connect(calleeAccept_, &QPushButton::clicked, this, [this] { acceptCallee(); });
        connect(calleeReject_, &QPushButton::clicked, this, [this] { rejectCallee(); });
        connect(callerSend_, &QPushButton::clicked, this, [this] { sendH264(); });
        connect(callerClose_, &QPushButton::clicked, this, [this] { closePeer(caller_); updateUi(); });
        connect(calleeClose_, &QPushButton::clicked, this, [this] { closePeer(callee_); updateUi(); });
        connect(browseH264_, &QPushButton::clicked, this, [this] {
            QString path = QFileDialog::getOpenFileName(this, "Select Annex-B H264", QString(), "H264 (*.h264 *.264);;All Files (*)");
            if (!path.isEmpty()) {
                h264Path_->setText(path);
            }
        });
    }

    static void onCallerInvite(void *userData, pl_session_t *session, const pl_session_info_t *remoteInfo) {
        auto *self = static_cast<MainWindow *>(userData);
        Q_UNUSED(remoteInfo);
        QMetaObject::invokeMethod(self, [self, session] {
            self->appendLog("caller client received unexpected incoming session; rejecting");
            pl_session_reject(session, 99);
            pl_session_release(session);
        }, Qt::QueuedConnection);
    }

    static void onCalleeInvite(void *userData, pl_session_t *session, const pl_session_info_t *remoteInfo) {
        auto *self = static_cast<MainWindow *>(userData);
        QString info = formatSessionInfo(remoteInfo);
        QMetaObject::invokeMethod(self, [self, session, info] {
            if (self->callee_.pending != nullptr) {
                self->appendLog("callee already has pending session; rejecting new one");
                pl_session_reject(session, 98);
                pl_session_release(session);
                return;
            }
            self->callee_.pending = session;
            self->callee_.remoteInfo = info;
            self->calleeStatus_->setText("incoming pending");
            self->calleeAccept_->setEnabled(true);
            self->calleeReject_->setEnabled(true);
            self->appendLog("callee received incoming session: " + info);
            self->appendLog("click Accept or Reject");
            self->updateUi();
        }, Qt::QueuedConnection);
    }

    static void onCallerEvent(void *userData, pl_event_type_t type, int code) {
        auto *self = static_cast<MainWindow *>(userData);
        QMetaObject::invokeMethod(self, [self, type, code] {
            self->appendLog("caller event " + formatEvent(type, code));
        }, Qt::QueuedConnection);
    }

    static void onCalleeEvent(void *userData, pl_event_type_t type, int code) {
        auto *self = static_cast<MainWindow *>(userData);
        QMetaObject::invokeMethod(self, [self, type, code] {
            self->appendLog("callee event " + formatEvent(type, code));
        }, Qt::QueuedConnection);
    }

    static void onCalleeFrame(void *userData, pl_session_t *session, const pl_frame_t *frame) {
        auto *self = static_cast<MainWindow *>(userData);
        (void)session;
        if (frame == nullptr || frame->media_type != PL_MEDIA_TYPE_VIDEO ||
            frame->codec != PL_VIDEO_CODEC_H264 || frame->data == nullptr || frame->size == 0) {
            return;
        }
        QByteArray copy(reinterpret_cast<const char *>(frame->data), static_cast<qsizetype>(frame->size));
        QMetaObject::invokeMethod(self, [self, copy] {
            self->callee_.frames++;
            self->callee_.bytes += static_cast<uint64_t>(copy.size());
            QImage image;
            if (self->decoder_->decodeNalu(reinterpret_cast<const uint8_t *>(copy.constData()),
                                           static_cast<size_t>(copy.size()),
                                           &image)) {
                self->decodedFrames_++;
                self->videoLabel_->setPixmap(QPixmap::fromImage(image).scaled(self->videoLabel_->size(),
                                                                              Qt::KeepAspectRatio,
                                                                              Qt::SmoothTransformation));
            }
            self->updateUi();
        }, Qt::QueuedConnection);
    }

    static QString protocolName(pl_transport_protocol_t protocol) {
        return protocol == PL_TRANSPORT_PROTOCOL_TCP ? "tcp" : "udp";
    }

    static QString codecName(pl_video_codec_t codec) {
        switch (codec) {
        case PL_VIDEO_CODEC_H264:
            return "h264";
        case PL_VIDEO_CODEC_H265:
            return "h265";
        default:
            return "none";
        }
    }

    static QString eventName(pl_event_type_t type) {
        switch (type) {
        case PL_EVENT_STATE_CHANGED:
            return "STATE_CHANGED";
        case PL_EVENT_HANDSHAKE_TIMEOUT:
            return "HANDSHAKE_TIMEOUT";
        case PL_EVENT_PROTOCOL_MISMATCH:
            return "PROTOCOL_MISMATCH";
        case PL_EVENT_PEER_READY:
            return "PEER_READY";
        case PL_EVENT_PEER_CLOSED:
            return "PEER_CLOSED";
        case PL_EVENT_PACKET_LOSS:
            return "PACKET_LOSS";
        case PL_EVENT_SOCKET_ERROR:
            return "SOCKET_ERROR";
        case PL_EVENT_FRAME_DROPPED:
            return "FRAME_DROPPED";
        default:
            return QString("UNKNOWN(%1)").arg(static_cast<int>(type));
        }
    }

    static QString stateName(int state) {
        switch (state) {
        case PL_SESSION_STATE_PENDING:
            return "PENDING";
        case PL_SESSION_STATE_STARTING:
            return "STARTING";
        case PL_SESSION_STATE_HANDSHAKING:
            return "HANDSHAKING";
        case PL_SESSION_STATE_READY:
            return "READY";
        case PL_SESSION_STATE_CLOSING:
            return "CLOSING";
        case PL_SESSION_STATE_CLOSED:
            return "CLOSED";
        case PL_SESSION_STATE_FAILED:
            return "FAILED";
        default:
            return QString("UNKNOWN(%1)").arg(state);
        }
    }

    static QString formatEvent(pl_event_type_t type, int code) {
        if (type == PL_EVENT_STATE_CHANGED) {
            return QString("%1 %2").arg(eventName(type), stateName(code));
        }
        if (type == PL_EVENT_SOCKET_ERROR) {
            return QString("%1 errno=%2").arg(eventName(type)).arg(code);
        }
        if (code != 0) {
            return QString("%1 code=%2").arg(eventName(type)).arg(code);
        }
        return eventName(type);
    }

    static QString formatSessionInfo(const pl_session_info_t *info) {
        if (info == nullptr) {
            return "-";
        }
        return QString("session=%1 uid=%2 media=%3://%4:%5 video=%6")
            .arg(info->session_id && info->session_id[0] ? info->session_id : "-")
            .arg(info->uid && info->uid[0] ? info->uid : "-")
            .arg(protocolName(info->transport.protocol))
            .arg(info->transport.ip && info->transport.ip[0] ? info->transport.ip : "0.0.0.0")
            .arg(info->transport.port)
            .arg(codecName(info->video_codec));
    }

    static void onCallerAccept(void *userData, pl_session_t *session, const pl_session_info_t *remoteInfo) {
        auto *self = static_cast<MainWindow *>(userData);
        QString info = formatSessionInfo(remoteInfo);
        QMetaObject::invokeMethod(self, [self, session, info] {
            if (self->caller_.session == session) {
                self->caller_.remoteInfo = info;
            }
            self->appendLog("caller received accept: " + info);
            self->updateUi();
        }, Qt::QueuedConnection);
    }

    static void onCallerReject(void *userData, pl_session_t *session, int reason, const pl_session_info_t *remoteInfo) {
        auto *self = static_cast<MainWindow *>(userData);
        QString info = formatSessionInfo(remoteInfo);
        QMetaObject::invokeMethod(self, [self, session, reason, info] {
            if (self->caller_.session == session) {
                self->caller_.remoteInfo = info;
            }
            self->appendLog(QString("caller received reject reason=%1 info=%2").arg(reason).arg(info));
            self->updateUi();
        }, Qt::QueuedConnection);
    }

    static void onCallerTimeout(void *userData, pl_session_t *session) {
        auto *self = static_cast<MainWindow *>(userData);
        QMetaObject::invokeMethod(self, [self, session] {
            if (self->caller_.session == session) {
                self->caller_.ready = false;
            }
            self->appendLog("caller session timeout");
            self->updateUi();
        }, Qt::QueuedConnection);
    }

    static void onRemoteClose(void *userData, pl_session_t *session, int reason, const pl_session_info_t *remoteInfo) {
        auto *self = static_cast<MainWindow *>(userData);
        QString info = formatSessionInfo(remoteInfo);
        QMetaObject::invokeMethod(self, [self, session, reason, info] {
            PeerState *peer = self->peerForSession(session);
            if (peer != nullptr) {
                peer->ready = false;
                peer->remoteClosed = true;
                peer->remoteInfo = info;
            }
            self->appendLog(QString("remote close reason=%1 info=%2").arg(reason).arg(info));
            self->updateUi();
        }, Qt::QueuedConnection);
    }

    static void onSignalingDisconnect(void *userData, pl_session_t *session, pl_result_t result, int code) {
        auto *self = static_cast<MainWindow *>(userData);
        QMetaObject::invokeMethod(self, [self, session, result, code] {
            PeerState *peer = self->peerForSession(session);
            if (peer != nullptr) {
                peer->ready = false;
                peer->signalingDisconnected = true;
            }
            self->appendLog(QString("signaling disconnected result=%1 code=%2")
                                .arg(static_cast<int>(result))
                                .arg(code));
            self->updateUi();
        }, Qt::QueuedConnection);
    }

    static QString transferEventName(pl_transfer_event_type_t type) {
        switch (type) {
        case PL_TRANSFER_EVENT_READY:
            return "READY";
        case PL_TRANSFER_EVENT_MEDIA_TIMEOUT:
            return "MEDIA_TIMEOUT";
        case PL_TRANSFER_EVENT_SOCKET_ERROR:
            return "SOCKET_ERROR";
        case PL_TRANSFER_EVENT_PACKET_LOSS:
            return "PACKET_LOSS";
        case PL_TRANSFER_EVENT_FRAME_DROPPED:
            return "FRAME_DROPPED";
        case PL_TRANSFER_EVENT_PEER_CLOSED:
            return "PEER_CLOSED";
        default:
            return QString("UNKNOWN(%1)").arg(static_cast<int>(type));
        }
    }

    static void onTransferEvent(void *userData,
                                pl_session_t *session,
                                pl_transfer_event_type_t type,
                                pl_result_t reason,
                                int code) {
        auto *self = static_cast<MainWindow *>(userData);
        QMetaObject::invokeMethod(self, [self, session, type, reason, code] {
            QString side = session == self->caller_.session ? "caller" : "callee";
            self->appendLog(QString("%1 transfer event %2 result=%3 code=%4")
                                .arg(side)
                                .arg(transferEventName(type))
                                .arg(static_cast<int>(reason))
                                .arg(code));
            if (type == PL_TRANSFER_EVENT_READY) {
                if (session == self->caller_.session) {
                    self->caller_.ready = true;
                } else if (session == self->callee_.session) {
                    self->callee_.ready = true;
                }
            }
            self->updateUi();
        }, Qt::QueuedConnection);
    }

    bool startClient(PeerState &peer, uint16_t port, pl_client_on_invite_t onInvite, pl_event_callback_t onEvent) {
        pl_client_config_t config{};
        config.listen_ip = "127.0.0.1";
        config.listen_port = port;
        config.on_invite = onInvite;
        config.on_event = onEvent;
        config.user_data = this;
        pl_result_t rc = pl_client_init(&config, &peer.client);
        if (rc != PL_OK) {
            appendLog(QString("pl_client_init failed rc=%1").arg(rc));
            return false;
        }
        rc = pl_client_start(peer.client);
        if (rc != PL_OK) {
            appendLog(QString("pl_client_start failed rc=%1").arg(rc));
            pl_client_deinit(peer.client);
            peer.client = nullptr;
            return false;
        }
        return true;
    }

    void startCallerClient() {
        if (caller_.client != nullptr) {
            return;
        }
        if (startClient(caller_, static_cast<uint16_t>(callerPort_->value()), onCallerInvite, onCallerEvent)) {
            appendLog("caller client started");
            callerConnect_->setEnabled(callee_.client != nullptr);
            updateUi();
        }
    }

    void startCalleeClient() {
        if (callee_.client != nullptr) {
            return;
        }
        if (startClient(callee_, static_cast<uint16_t>(calleePort_->value()), onCalleeInvite, onCalleeEvent)) {
            appendLog("callee client started");
            callerConnect_->setEnabled(caller_.client != nullptr);
            updateUi();
        }
    }

    void connectCaller() {
        if (caller_.session != nullptr) {
            return;
        }
        pl_session_config_t config{};
        config.session_id = "qt-demo-session";
        config.uid = "caller";
        config.remote_ip = "127.0.0.1";
        config.remote_control_port = static_cast<uint16_t>(calleePort_->value());
        config.local_transport.protocol = PL_TRANSPORT_PROTOCOL_UDP;
        config.local_transport.ip = "127.0.0.1";
        config.local_transport.port = 0;
        config.video_codec = PL_VIDEO_CODEC_H264;
        config.audio_codec = PL_AUDIO_CODEC_NONE;
        config.on_remote_accept = onCallerAccept;
        config.on_remote_reject = onCallerReject;
        config.on_invite_timeout = onCallerTimeout;
        config.on_remote_close = onRemoteClose;
        config.on_signaling_disconnect = onSignalingDisconnect;
        config.on_transfer_event = onTransferEvent;
        config.on_event = onCallerEvent;
        config.user_data = this;
        config.handshake_timeout_ms = 5000;
        pl_result_t rc = pl_session_create(caller_.client, &config, 5000, &caller_.session);
        if (rc != PL_OK) {
            appendLog(QString("caller connect failed rc=%1").arg(rc));
            return;
        }
        appendLog("caller connect sent; waiting for callee Accept");
        updateUi();
    }

    void acceptCallee() {
        if (callee_.pending == nullptr) {
            return;
        }
        pl_session_config_t config{};
        config.uid = "callee";
        config.local_transport.protocol = PL_TRANSPORT_PROTOCOL_UDP;
        config.local_transport.ip = "127.0.0.1";
        config.local_transport.port = 0;
        config.video_codec = PL_VIDEO_CODEC_H264;
        config.audio_codec = PL_AUDIO_CODEC_NONE;
        config.on_frame = onCalleeFrame;
        config.on_remote_close = onRemoteClose;
        config.on_signaling_disconnect = onSignalingDisconnect;
        config.on_transfer_event = onTransferEvent;
        config.on_event = onCalleeEvent;
        config.user_data = this;
        config.handshake_timeout_ms = 5000;
        pl_result_t rc = pl_session_accept(callee_.pending, &config);
        if (rc != PL_OK) {
            appendLog(QString("callee accept failed rc=%1").arg(rc));
            pl_session_release(callee_.pending);
            callee_.pending = nullptr;
            updateUi();
            return;
        }
        callee_.session = callee_.pending;
        callee_.pending = nullptr;
        calleeAccept_->setEnabled(false);
        calleeReject_->setEnabled(false);
        appendLog("callee accepted session");
        updateUi();
    }

    void rejectCallee() {
        if (callee_.pending == nullptr) {
            return;
        }
        pl_session_reject(callee_.pending, 1);
        pl_session_release(callee_.pending);
        callee_.pending = nullptr;
        calleeAccept_->setEnabled(false);
        calleeReject_->setEnabled(false);
        appendLog("callee rejected session");
        updateUi();
    }

    void sendH264() {
        if (!caller_.ready || caller_.session == nullptr) {
            appendLog("caller is not ready");
            return;
        }
        QFile file(h264Path_->text());
        if (!file.open(QIODevice::ReadOnly)) {
            appendLog("failed to open H264 file");
            return;
        }
        auto frames = splitAnnexBAccessUnits(file.readAll());
        if (frames.empty()) {
            appendLog("no Annex-B H264 frame found");
            return;
        }
        appendLog(QString("sending %1 H264 frames").arg(frames.size()));
        for (const auto &frame : frames) {
            pl_video_frame_t videoFrame{};
            videoFrame.data = frame.data();
            videoFrame.size = frame.size();
            videoFrame.flags = isKeyframeFrame(frame.data(), frame.size())
                                 ? PL_FRAME_FLAG_KEYFRAME
                                 : PL_FRAME_FLAG_NONE;
            pl_result_t rc = pl_session_send_video(caller_.session, &videoFrame);
            if (rc != PL_OK) {
                appendLog(QString("send_video failed rc=%1").arg(rc));
                break;
            }
            caller_.frames++;
            caller_.bytes += static_cast<uint64_t>(frame.size());
            QApplication::processEvents();
            QThread::msleep(40);
        }
        updateUi();
    }

    void closeSession(PeerState &peer) {
        peer.ready = false;
        peer.remoteClosed = false;
        peer.signalingDisconnected = false;
        peer.remoteInfo = "-";
        if (peer.pending != nullptr) {
            pl_session_reject(peer.pending, 2);
            pl_session_release(peer.pending);
            peer.pending = nullptr;
        }
        if (peer.session != nullptr) {
            pl_session_close(peer.session);
            pl_session_release(peer.session);
            peer.session = nullptr;
        }
    }

    void stopClient(PeerState &peer, const QString &name) {
        closeSession(peer);
        if (peer.client != nullptr) {
            pl_client_stop(peer.client);
            pl_client_deinit(peer.client);
            peer.client = nullptr;
            appendLog(name + " client stopped");
        }
    }

    void closePeer(PeerState &peer) {
        closeSession(peer);
    }

    void updateUi() {
        callerStatus_->setText(peerStatus(caller_, "connecting"));
        calleeStatus_->setText(callee_.ready ? "READY" : (callee_.pending != nullptr ? "incoming pending" : peerStatus(callee_, "accepted")));
        callerStats_->setText(QString("sent=%1 bytes=%2").arg(caller_.frames).arg(caller_.bytes));
        calleeStats_->setText(QString("received=%1 bytes=%2 decoded=%3").arg(callee_.frames).arg(callee_.bytes).arg(decodedFrames_));
        callerPeerInfo_->setText(caller_.remoteInfo);
        calleePeerInfo_->setText(callee_.remoteInfo);
        callerStart_->setEnabled(caller_.client == nullptr);
        calleeStart_->setEnabled(callee_.client == nullptr);
        callerStop_->setEnabled(caller_.client != nullptr);
        calleeStop_->setEnabled(callee_.client != nullptr);
        callerClose_->setEnabled(caller_.session != nullptr || caller_.pending != nullptr);
        calleeClose_->setEnabled(callee_.session != nullptr || callee_.pending != nullptr);
        callerConnect_->setEnabled(caller_.client != nullptr && callee_.client != nullptr && caller_.session == nullptr);
        callerSend_->setEnabled(caller_.ready);
    }

    PeerState *peerForSession(pl_session_t *session) {
        if (session == caller_.session) {
            return &caller_;
        }
        if (session == callee_.session) {
            return &callee_;
        }
        return nullptr;
    }

    QString peerStatus(const PeerState &peer, const QString &activeText) const {
        if (peer.ready) {
            return "READY";
        }
        if (peer.remoteClosed) {
            return "remote closed";
        }
        if (peer.signalingDisconnected) {
            return "signaling disconnected";
        }
        if (peer.session != nullptr) {
            return activeText;
        }
        return peer.client != nullptr ? "listening" : "idle";
    }

    void appendLog(const QString &line) {
        log_->appendPlainText(line);
    }

    PeerState caller_;
    PeerState callee_;
    uint64_t decodedFrames_ = 0;
    std::unique_ptr<H264Decoder> decoder_;

    QGroupBox *callerBox_ = nullptr;
    QGroupBox *calleeBox_ = nullptr;
    QGroupBox *videoBox_ = nullptr;
    QGroupBox *logBox_ = nullptr;
    QSpinBox *callerPort_ = nullptr;
    QSpinBox *calleePort_ = nullptr;
    QLabel *callerStatus_ = nullptr;
    QLabel *calleeStatus_ = nullptr;
    QLabel *callerStats_ = nullptr;
    QLabel *calleeStats_ = nullptr;
    QLabel *callerPeerInfo_ = nullptr;
    QLabel *calleePeerInfo_ = nullptr;
    QPushButton *callerStart_ = nullptr;
    QPushButton *callerStop_ = nullptr;
    QPushButton *callerConnect_ = nullptr;
    QPushButton *callerSend_ = nullptr;
    QPushButton *callerClose_ = nullptr;
    QPushButton *calleeStart_ = nullptr;
    QPushButton *calleeStop_ = nullptr;
    QPushButton *calleeAccept_ = nullptr;
    QPushButton *calleeReject_ = nullptr;
    QPushButton *calleeClose_ = nullptr;
    QPushButton *browseH264_ = nullptr;
    QLineEdit *h264Path_ = nullptr;
    QLabel *videoLabel_ = nullptr;
    QPlainTextEdit *log_ = nullptr;
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    MainWindow window;
    window.show();
    return app.exec();
}
