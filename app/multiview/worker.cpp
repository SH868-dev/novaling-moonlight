#include "worker.h"
#include "backend/nvcomputer.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <openssl/rand.h>
#include <cstdio>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif

namespace MultiView {

// moonlight-common-c has process-global connection state. Only this headless
// child calls LiStartConnection. Never mix diagnostics into stdout.
static QMutex outputLock;

static int submitFrame(PDECODE_UNIT unit)
{
    const quint32 size = unit->fullLength;
    if (!size || size > MaxFrameBytes) {
        return DR_NEED_IDR;
    }

    QMutexLocker lock(&outputLock);
    if (fwrite(&size, sizeof(size), 1, stdout) != 1) {
        return DR_NEED_IDR;
    }
    for (auto entry = unit->bufferList; entry; entry = entry->next) {
        if (fwrite(entry->data, entry->length, 1, stdout) != 1) {
            return DR_NEED_IDR;
        }
    }
    return fflush(stdout) == 0 ? DR_OK : DR_NEED_IDR;
}

static void terminated(int)
{
    // The reader closes stdin in response, unblocking the main thread
    // so that LiStopConnection is never called from a library callback.
    QMutexLocker lock(&outputLock);
    const quint32 end = 0;
    fwrite(&end, sizeof(end), 1, stdout);
    fflush(stdout);
}

static void readCommands()
{
    Command cmd;
    while (fread(&cmd, sizeof(cmd), 1, stdin) == 1) {
        switch (cmd.type) {
        case Command::Move:
            LiSendMousePositionEvent(cmd.a, cmd.b, Width, Height);
            break;
        case Command::Button:
            LiSendMouseButtonEvent(cmd.b ? BUTTON_ACTION_PRESS : BUTTON_ACTION_RELEASE, cmd.a);
            break;
        case Command::Key:
            LiSendKeyboardEvent(0x8000 | cmd.a, cmd.b ? KEY_ACTION_DOWN : KEY_ACTION_UP, cmd.c);
            break;
        case Command::Scroll:
            if (cmd.a) LiSendHighResScrollEvent(cmd.a);
            if (cmd.b) LiSendHighResHScrollEvent(cmd.b);
            break;
        case Command::RequestIdr:
            LiRequestIdrFrame();
            break;
        }
    }
}

static int stream(NvHTTP& http, const NvComputer& host)
{
    // Resume the current session without cancelling or replacing a running app.
    int appId = host.currentGameId;
    if (!appId) {
        const auto apps = http.getAppList();
        for (const auto& app : apps) {
            if (!app.name.compare("Desktop", Qt::CaseInsensitive)) {
                appId = app.id;
                break;
            }
        }
        if (!appId) return NoDesktop;
    }

    STREAM_CONFIGURATION config;
    LiInitializeStreamConfiguration(&config);
    config.width = Width;
    config.height = Height;
    config.fps = 30;
    config.bitrate = 4000;
    config.supportedVideoFormats = VIDEO_FORMAT_H264;
    config.colorSpace = COLORSPACE_REC_709;
    config.audioConfiguration = AUDIO_CONFIGURATION_STEREO;
    config.encryptionFlags = ENCFLG_ALL;
    config.streamingRemotely = STREAM_CFG_AUTO;
    config.packetSize = 1392;
    if (RAND_bytes(reinterpret_cast<unsigned char*>(config.remoteInputAesKey),
                   sizeof(config.remoteInputAesKey)) != 1 ||
        RAND_bytes(reinterpret_cast<unsigned char*>(config.remoteInputAesIv), 4) != 1) {
        return LaunchFailed;
    }

    QString url;
    http.startApp(host.currentGameId ? "resume" : "launch", false, appId,
                  &config, false, true, 0, false, url);
    const auto address = host.activeAddress.address().toUtf8();
    const auto version = host.appVersion.toUtf8();
    const auto gfe = host.gfeVersion.toUtf8();
    const auto rtsp = url.toUtf8();
    SERVER_INFORMATION info;
    LiInitializeServerInformation(&info);
    info.address = address.constData();
    info.serverInfoAppVersion = version.constData();
    info.serverInfoGfeVersion = gfe.isEmpty() ? nullptr : gfe.constData();
    info.rtspSessionUrl = rtsp.isEmpty() ? nullptr : rtsp.constData();
    info.serverCodecModeSupport = host.serverCodecModeSupport;

    CONNECTION_LISTENER_CALLBACKS listener = {};
    listener.connectionTerminated = terminated;
    DECODER_RENDERER_CALLBACKS video = {};
    video.submitDecodeUnit = submitFrame;
    // No local audio playback in the grid.
    if (LiStartConnection(&info, &config, &listener, &video, nullptr,
                          nullptr, 0, nullptr, 0) != 0) {
        return StreamFailed;
    }

    readCommands();
    LiStopConnection();
    return Success;
}

int runWorker()
{
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    char line[16384];
    if (!fgets(line, sizeof(line), stdin)) return InvalidHost;
    const auto target = QJsonDocument::fromJson(line).object();
    const NvAddress address(target["address"].toString(), target["port"].toInt());
    const auto https = target["https"].toInt();
    const auto uuid = target["uuid"].toString();
    const QSslCertificate cert(QByteArray::fromBase64(target["cert"].toString().toLatin1()), QSsl::Der);
    if (address.isNull() || !address.port() || !https || uuid.isEmpty() || cert.isNull()) {
        return InvalidHost;
    }

    try {
        NvHTTP http(address, https, cert, true);
        const NvComputer host(http, http.getServerInfo(NvHTTP::NVLL_NONE));
        if (host.uuid != uuid || host.pairState != NvComputer::PS_PAIRED ||
            host.isNvidiaServerSoftware || !host.isSupportedServerVersion) {
            return InvalidHost;
        }
        return stream(http, host);
    }
    catch (const std::exception&) {
        return LaunchFailed;
    }
}

}
