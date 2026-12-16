#include "gridtile.h"
#include "gridstream.h"
#include "backend/computermanager.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>

using namespace MultiView;

GridTile::GridTile(QQuickItem* parent) : QQuickPaintedItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton | Qt::MiddleButton |
                            Qt::BackButton | Qt::ForwardButton);
    setAcceptHoverEvents(true);
    setFillColor(Qt::black);
    setOpaquePainting(true);
}

GridTile::~GridTile()
{
    stop();
}

void GridTile::start(ComputerManager* manager, const QString& uuid)
{
    stop();
    const auto hosts = manager->getComputers();
    for (auto host : hosts) {
        QReadLocker lock(&host->lock);
        if (host->uuid != uuid || host->state != NvComputer::CS_ONLINE ||
            host->pairState != NvComputer::PS_PAIRED || host->serverCert.isNull() ||
            !host->isSupportedServerVersion || host->isNvidiaServerSoftware) continue;

        const QJsonObject target {
            {"uuid", uuid}, {"address", host->activeAddress.address()},
            {"port", host->activeAddress.port()}, {"https", host->activeHttpsPort},
            {"cert", QString::fromLatin1(host->serverCert.toDer().toBase64())}
        };
        auto stream = new GridStream(QJsonDocument(target).toJson(QJsonDocument::Compact) + '\n');
        stream->setParent(this);
        m_Stream = stream;
        connect(stream, &GridStream::frameReady, this, [this, stream]() {
            if (stream != m_Stream) return;
            const bool first = !live();
            m_Image = stream->takeFrame();
            update();
            if (first) emit statusChanged();
        });
        connect(stream, &GridStream::failed, this, [this, stream](QString error) {
            if (stream != m_Stream) return;
            stop();
            m_Error = error;
            emit statusChanged();
        });
        stream->start();
        return;
    }
    m_Error = tr("온라인 상태로 페어링된 Sunshine PC를 선택하세요.");
    emit statusChanged();
}

void GridTile::stop()
{
    releaseInput();
    setFocus(false);
    if (m_Stream) {
        auto stream = std::exchange(m_Stream, nullptr);
        disconnect(stream, nullptr, this, nullptr);
        connect(stream, &QThread::finished, stream, &QObject::deleteLater);
        stream->stop();
        if (stream->isFinished()) stream->deleteLater();
    }
    m_Image = {};
    m_Error.clear();
    update();
    emit statusChanged();
}

QRectF GridTile::videoRect() const
{
    QSizeF size = QSizeF(m_Image.size()).scaled(width(), height(), Qt::KeepAspectRatio);
    return QRectF((width() - size.width()) / 2, (height() - size.height()) / 2,
                  size.width(), size.height());
}

void GridTile::paint(QPainter* painter)
{
    if (live()) {
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawImage(videoRect(), m_Image);
    }
}

bool GridTile::movePointer(QPointF point)
{
    if (!live() || !hasActiveFocus()) return false;
    const QRectF area = videoRect();
    if (area.isEmpty() || (!area.contains(point) && m_Buttons.isEmpty())) return false;
    const auto x = qBound(0, int((point.x() - area.x()) * Width / area.width()), Width - 1);
    const auto y = qBound(0, int((point.y() - area.y()) * Height / area.height()), Height - 1);
    m_Stream->send({Command::Move, qint16(x), qint16(y), 0});
    return true;
}

static qint16 mouseCode(Qt::MouseButton button)
{
    switch (button) {
    case Qt::LeftButton: return BUTTON_LEFT;
    case Qt::MiddleButton: return BUTTON_MIDDLE;
    case Qt::RightButton: return BUTTON_RIGHT;
    case Qt::BackButton: return BUTTON_X1;
    case Qt::ForwardButton: return BUTTON_X2;
    default: return 0;
    }
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
static QPointF positionOf(QSinglePointEvent* event) { return event->position(); }
#else
static QPointF positionOf(QMouseEvent* event) { return event->localPos(); }
static QPointF positionOf(QHoverEvent* event) { return event->posF(); }
static QPointF positionOf(QWheelEvent* event) { return event->posF(); }
#endif

void GridTile::mousePressEvent(QMouseEvent* event)
{
    if (!live() || !videoRect().contains(positionOf(event))) return;
    if (!hasActiveFocus()) {
        // The first click only selects a host, never acts on the remote desktop.
        forceActiveFocus(Qt::MouseFocusReason);
        return;
    }
    auto code = mouseCode(event->button());
    if (code && movePointer(positionOf(event))) {
        m_Buttons.insert(code);
        m_Stream->send({Command::Button, code, 1, 0});
    }
}

void GridTile::mouseDoubleClickEvent(QMouseEvent* event) { mousePressEvent(event); }
void GridTile::mouseMoveEvent(QMouseEvent* event) { movePointer(positionOf(event)); }
void GridTile::hoverMoveEvent(QHoverEvent* event) { movePointer(positionOf(event)); }

void GridTile::mouseReleaseEvent(QMouseEvent* event)
{
    auto code = mouseCode(event->button());
    if (m_Buttons.remove(code)) m_Stream->send({Command::Button, code, 0, 0});
}

void GridTile::wheelEvent(QWheelEvent* event)
{
    if (movePointer(positionOf(event))) {
        auto delta = event->angleDelta();
        m_Stream->send({Command::Scroll, qint16(delta.y()), qint16(delta.x()), 0});
    }
}

void GridTile::mouseUngrabEvent()
{
    for (auto code : std::as_const(m_Buttons)) m_Stream->send({Command::Button, code, 0, 0});
    m_Buttons.clear();
}

void GridTile::releaseInput()
{
    mouseUngrabEvent();
    for (auto key : std::as_const(m_Keys)) m_Stream->send({Command::Key, key, 0, 0});
    m_Keys.clear();
}

void GridTile::focusOutEvent(QFocusEvent* event)
{
    releaseInput();
    QQuickPaintedItem::focusOutEvent(event);
}

// Moonlight's protocol uses Windows virtual keys on every platform.
static qint16 virtualKey(QKeyEvent* event)
{
#ifdef Q_OS_WIN
    if (event->nativeVirtualKey() && event->nativeVirtualKey() < 256)
        return qint16(event->nativeVirtualKey());
#endif
    int k = event->key();
    if ((k >= Qt::Key_A && k <= Qt::Key_Z) || (k >= Qt::Key_0 && k <= Qt::Key_9)) return k;
    if (k >= Qt::Key_F1 && k <= Qt::Key_F24) return 0x70 + k - Qt::Key_F1;
    switch (k) {
    case Qt::Key_Backspace: return 0x08;
    case Qt::Key_Backtab: case Qt::Key_Tab: return 0x09;
    case Qt::Key_Return: case Qt::Key_Enter: return 0x0D;
    case Qt::Key_Shift: return 0x10;
    case Qt::Key_Control: return 0x11;
    case Qt::Key_Alt: return 0x12;
    case Qt::Key_CapsLock: return 0x14;
    case Qt::Key_Space: return 0x20;
    case Qt::Key_PageUp: return 0x21;
    case Qt::Key_PageDown: return 0x22;
    case Qt::Key_End: return 0x23;
    case Qt::Key_Home: return 0x24;
    case Qt::Key_Left: return 0x25;
    case Qt::Key_Up: return 0x26;
    case Qt::Key_Right: return 0x27;
    case Qt::Key_Down: return 0x28;
    case Qt::Key_Insert: return 0x2D;
    case Qt::Key_Delete: return 0x2E;
    case Qt::Key_Meta: return 0x5B;
    default: break;
    }
    const int punctuation = QStringLiteral(";=,-./`[\\]'").indexOf(QChar(ushort(k)));
    if (punctuation >= 0) return punctuation < 7 ? 0xBA + punctuation : 0xDB + punctuation - 7;
    return 0;
}

bool GridTile::event(QEvent* event)
{
    if (!live() || !hasActiveFocus()) return QQuickPaintedItem::event(event);
    if (event->type() == QEvent::ShortcutOverride) {
        event->accept();
        return true;
    }
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)
        return QQuickPaintedItem::event(event);

    auto key = static_cast<QKeyEvent*>(event);
    event->accept();
    if (key->isAutoRepeat()) return true;
    if (key->key() == Qt::Key_Escape) {
        setFocus(false);
        return true;
    }
    const auto code = virtualKey(key);
    const bool down = event->type() == QEvent::KeyPress;
    if (!code || (down ? m_Keys.contains(code) : !m_Keys.remove(code))) return true;
    if (down) m_Keys.insert(code);
    const auto mods = key->modifiers();
    qint16 flags = 0;
    if (mods & Qt::ShiftModifier) flags |= MODIFIER_SHIFT;
    if (mods & Qt::ControlModifier) flags |= MODIFIER_CTRL;
    if (mods & Qt::AltModifier) flags |= MODIFIER_ALT;
    if (mods & Qt::MetaModifier) flags |= MODIFIER_META;
    m_Stream->send({Command::Key, code, qint16(down), flags});
    return true;
}
