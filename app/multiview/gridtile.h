#pragma once

#include <QImage>
#include <QQuickPaintedItem>
#include <QSet>

class ComputerManager;
class GridStream;

class GridTile : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(bool live READ live NOTIFY statusChanged)
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)

public:
    explicit GridTile(QQuickItem* parent = nullptr);
    ~GridTile() override;
    bool live() const { return !m_Image.isNull(); }
    QString error() const { return m_Error; }
    Q_INVOKABLE void start(ComputerManager* manager, const QString& uuid);
    Q_INVOKABLE void stop();
    void paint(QPainter* painter) override;

signals:
    void statusChanged();

protected:
    bool event(QEvent* event) override;
    void focusOutEvent(QFocusEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseUngrabEvent() override;
    void hoverMoveEvent(QHoverEvent*) override;
    void wheelEvent(QWheelEvent*) override;

private:
    QRectF videoRect() const;
    bool movePointer(QPointF point);
    void releaseInput();

    QImage m_Image;
    QString m_Error;
    GridStream* m_Stream = nullptr;
    QSet<qint16> m_Keys;
    QSet<qint16> m_Buttons;
};
