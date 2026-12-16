#include "gridstream.h"

#include <QCoreApplication>
#include <QProcess>
#include <QTimer>
#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

using namespace MultiView;

namespace {

class Decoder
{
public:
    ~Decoder()
    {
        sws_freeContext(m_Scaler);
        avcodec_free_context(&m_Context);
        av_frame_free(&m_Frame);
        av_packet_free(&m_Packet);
    }

    bool open()
    {
        const auto codec = avcodec_find_decoder(AV_CODEC_ID_H264);
        if (!codec || !m_Packet || !m_Frame) return false;
        m_Context = avcodec_alloc_context3(codec);
        if (!m_Context) return false;
        m_Context->thread_count = 1;
        m_Context->flags |= AV_CODEC_FLAG_LOW_DELAY;
        m_Context->max_pixels = 1920 * 1088;
        return avcodec_open2(m_Context, codec, nullptr) == 0;
    }

    bool decode(const char* data, int length, QImage& image)
    {
        if (av_new_packet(m_Packet, length) < 0) return false;
        memcpy(m_Packet->data, data, length);
        int result = avcodec_send_packet(m_Context, m_Packet);
        av_packet_unref(m_Packet);
        if (result < 0) return false;
        while ((result = avcodec_receive_frame(m_Context, m_Frame)) == 0) {
            const int w = m_Frame->width, h = m_Frame->height;
            m_Scaler = sws_getCachedContext(m_Scaler, w, h, AVPixelFormat(m_Frame->format),
                                            w, h, AV_PIX_FMT_BGRA, SWS_BILINEAR,
                                            nullptr, nullptr, nullptr);
            if (!m_Scaler) return false;
            const auto matrix = sws_getCoefficients(SWS_CS_ITU709);
            sws_setColorspaceDetails(m_Scaler, matrix, m_Frame->color_range == AVCOL_RANGE_JPEG,
                                     matrix, 1, 0, 1 << 16, 1 << 16);
            image = QImage(w, h, QImage::Format_RGB32);
            if (image.isNull()) return false;
            uint8_t* dst[] = {image.bits(), nullptr, nullptr, nullptr};
            int stride[] = {int(image.bytesPerLine()), 0, 0, 0};
            if (sws_scale(m_Scaler, m_Frame->data, m_Frame->linesize, 0, h, dst, stride) != h) {
                return false;
            }
        }
        return result == AVERROR(EAGAIN);
    }

private:
    AVCodecContext* m_Context = nullptr;
    AVFrame* m_Frame = av_frame_alloc();
    AVPacket* m_Packet = av_packet_alloc();
    SwsContext* m_Scaler = nullptr;
};

QString failureMessage(int code)
{
    switch (code) {
    case InvalidHost: return QObject::tr("Sunshine 연결과 페어링 상태를 확인하세요.");
    case NoDesktop: return QObject::tr("Sunshine 앱 목록에 Desktop이 없습니다.");
    case LaunchFailed: return QObject::tr("호스트에 접속하거나 앱을 시작할 수 없습니다.");
    case StreamFailed: return QObject::tr("스트리밍을 시작할 수 없습니다. 네트워크와 포트를 확인하세요.");
    default: return QObject::tr("호스트와 연결이 끊어졌습니다.");
    }
}

}

GridStream::GridStream(QByteArray target) : m_Target(std::move(target)) {}

GridStream::~GridStream()
{
    stop();
    wait();
}

void GridStream::stop()
{
    requestInterruption();
    emit shutdown();
}

void GridStream::send(Command command)
{
    emit writeCommand(QByteArray(reinterpret_cast<const char*>(&command), sizeof(command)));
}

QImage GridStream::takeFrame()
{
    QMutexLocker lock(&m_Lock);
    return std::exchange(m_Frame, QImage());
}

void GridStream::run()
{
    Decoder decoder;
    if (!decoder.open()) {
        emit failed(tr("H.264 디코더를 열 수 없습니다."));
        return;
    }

    QProcess child;
    child.setStandardErrorFile(QProcess::nullDevice());
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QByteArray buffer;
    QString error;
    bool closing = false;
    auto closeStream = [&]() {
        if (closing) return;
        closing = true;
        child.closeWriteChannel();
        watchdog.start(1200);
    };
    connect(this, &GridStream::shutdown, &child, closeStream);
    connect(this, &GridStream::writeCommand, &child, [&](const QByteArray& data) {
        if (!closing) child.write(data);
    });
    connect(&watchdog, &QTimer::timeout, &child, [&]() {
        if (!closing) error = tr("영상 수신 시간이 초과되었습니다.");
        child.kill();
    });
    connect(&child, &QProcess::started, &child, [&]() {
        if (!closing) child.write(m_Target);
    });
    connect(&child, &QProcess::readyReadStandardOutput, &child, [&]() {
        buffer += child.readAllStandardOutput();
        while (!closing && buffer.size() >= int(sizeof(quint32))) {
            quint32 length;
            memcpy(&length, buffer.constData(), sizeof(length));
            if (!length || length > MaxFrameBytes) {
                error = failureMessage(Disconnected);
                closeStream();
                break;
            }
            const int total = int(sizeof(length) + length);
            if (buffer.size() < total) break;
            QImage image;
            if (!decoder.decode(buffer.constData() + sizeof(length), length, image)) {
                send({Command::RequestIdr, 0, 0, 0});
            }
            buffer.remove(0, total);
            if (!image.isNull()) {
                watchdog.start(10000);
                // At most one undelivered frame per host, including when minimized.
                QMutexLocker lock(&m_Lock);
                bool notify = m_Frame.isNull();
                m_Frame = std::move(image);
                if (notify) emit frameReady();
            }
        }
        if (closing) buffer.clear();
    });
    connect(&child, &QProcess::errorOccurred, &child, [&](QProcess::ProcessError reason) {
        if (reason == QProcess::FailedToStart) {
            error = tr("스트리밍 프로세스를 시작할 수 없습니다.");
            quit();
        }
    });
    connect(&child, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), &child,
            [&](int code, QProcess::ExitStatus status) {
        if (error.isEmpty()) error = failureMessage(status == QProcess::NormalExit ? code : Disconnected);
        quit();
    });

    if (isInterruptionRequested()) return;
    watchdog.start(35000);
    child.start(QCoreApplication::applicationFilePath(), QStringList{"--multiview-worker"});
    if (child.state() != QProcess::NotRunning) exec();
    if (!isInterruptionRequested()) emit failed(error);
}
