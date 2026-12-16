#include "modules/can/core/canworker.h"
#include "common/pcanconnection.h"

CanWorker::CanWorker(QObject *parent)
    : QObject(parent)
{
}

CanWorker::~CanWorker() = default;

// 延迟到 open()（已在工作线程内执行）再创建连接对象，
// 保证 PcanConnection 及其轮询定时器的线程归属正确。
void CanWorker::ensureConnection()
{
    if (m_conn)
        return;
    m_conn = new PcanConnection(this);
    connect(m_conn, &PcanConnection::connected,    this, &CanWorker::connected);
    connect(m_conn, &PcanConnection::disconnected, this, &CanWorker::disconnected);
    connect(m_conn, &PcanConnection::frameReceived, this, &CanWorker::frameReceived);
    connect(m_conn, &PcanConnection::logMessage,   this, &CanWorker::logMessage);
    connect(m_conn, &PcanConnection::errorOccurred, this, &CanWorker::errorOccurred);
}

void CanWorker::open(int channelHandle, int baudCode, bool canFd, const QString &fdBitrate)
{
    ensureConnection();
    if (canFd)
        m_conn->connectToChannelFd(channelHandle, fdBitrate);
    else
        m_conn->connectToChannel(channelHandle, baudCode);
}

void CanWorker::close()
{
    if (m_conn)
        m_conn->disconnectFromChannel();
}

void CanWorker::sendFrame(quint32 id, const QByteArray &data, bool extended)
{
    if (!m_conn) {
        emit logMessage(QStringLiteral("CAN 未连接，发送被忽略"));
        return;
    }
    m_conn->send(id, data, extended);
}
