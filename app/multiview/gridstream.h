#pragma once

#include "worker.h"

#include <QImage>
#include <QMutex>
#include <QThread>

class GridStream : public QThread
{
    Q_OBJECT
public:
    explicit GridStream(QByteArray target);
    ~GridStream() override;

    QImage takeFrame();
    void send(MultiView::Command command);
    void stop();

signals:
    void frameReady();
    void failed(QString reason);
    void writeCommand(QByteArray data);
    void shutdown();

private:
    void run() override;

    const QByteArray m_Target;
    QMutex m_Lock;
    QImage m_Frame;
};
