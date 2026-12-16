#ifndef CANWORKER_H
#define CANWORKER_H

#include <QObject>
#include <QByteArray>
#include <QString>

class PcanConnection;

// ════════════════════════════════════════════════════════════════
//  CanWorker — CAN 通讯工作对象
//  持有 PcanConnection（10ms 轮询收包），运行在独立线程，
//  避免高总线负载时的收包轮询阻塞 UI。
// ════════════════════════════════════════════════════════════════
class CanWorker : public QObject
{
    Q_OBJECT
public:
    explicit CanWorker(QObject *parent = nullptr);
    ~CanWorker() override;

public slots:
    void open(int channelHandle, int baudCode, bool canFd, const QString &fdBitrate);
    void close();
    void sendFrame(quint32 id, const QByteArray &data, bool extended);

signals:
    void connected();
    void disconnected();
    void frameReceived(quint32 id, const QByteArray &data,
                       quint8 msgType, quint64 timestampUs);
    void logMessage(const QString &msg);
    void errorOccurred(const QString &msg);

private:
    void ensureConnection();

    PcanConnection *m_conn = nullptr;
};

#endif // CANWORKER_H
