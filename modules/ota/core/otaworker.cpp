#include "modules/ota/core/otaworker.h"
#include "common/serialconnection.h"
#include "common/pcanconnection.h"

#include <QDateTime>
#include <QThread>
#include <QEventLoop>
#include <QTimer>
#include <QFile>
#include <QFileInfo>

// ════════════════════════════════════════════════════════════════
//  流程常量：与量产版 C++ SDK（linux_uart_ota/C++）逐项对齐
// ════════════════════════════════════════════════════════════════
namespace {

constexpr int kConnectWaitMs       = 8000;   // 打开链路等待
constexpr int kPostRebootWaitMs    = 3000;   // 重启后等待 APP 启动
constexpr int kForsenseWindowCount = 40;     // 盲发停留指令覆盖软复位窗口的次数
constexpr int kForsenseIntervalMs  = 50;
constexpr int kForsenseSyncRetries = 20;     // 未同步时的兜底等待轮次
constexpr int kSyncTimeoutMs       = 1000;   // 同步 / 块重发前重同步的 ACK 等待
constexpr int kEraseAckWaitMs      = 30000;  // 擦除 ACK 超时
constexpr int kBlockRetryMax       = 5;      // 单块烧写重发上限（量产版为 5）
constexpr int kBlockAckWaitMs      = 1000;   // 块 offset ACK 超时
constexpr int kUpgradeRounds       = 3;      // 擦除→烧写→校验整轮重试（仅 CRC 不一致才重试）
constexpr int kQuietBreakMs        = 100;    // 收到数据后静默多久视为读完整

// ── CAN OTA 流程常量（按《CAN OTA升级手册》）──
constexpr int kCanEnterWaitMs      = 2000;   // 进 BL 指令后等待设备重启进 Bootloader
constexpr int kCanEraseDelayMs     = 2000;   // 发擦除指令后固定等待时长
constexpr int kCanStayCount        = 10;     // 停留指令 HC32MCU_FORSENSE 发送次数
constexpr int kCanStayIntervalMs   = 50;     // 停留指令发送间隔
constexpr int kCanSyncMaxRetries   = 100;    // 未同步时继续发停留指令并重试同步的轮次
constexpr int kCanEraseTries       = 3;      // 单轮擦除本地重试次数
constexpr int kCanBlockRetryMax    = 100;    // 单块烧写重发上限（手册：retries>100 才失败）
constexpr int kCanCrcSendCount     = 10;     // GET_CRC 发送次数
constexpr int kCanCrcSendInterval  = 20;     // GET_CRC 发送间隔
constexpr int kCanRebootCount      = 10;     // REBOOT 发送次数

// ── CANFD OTA 流程常量（按《CANFD OTA 升级手册》）──
constexpr char kDefaultCanFdBitrate[] =
    "f_clock=80000000,nom_brp=10,nom_tseg1=5,nom_tseg2=2,nom_sjw=1,"
    "data_brp=2,data_tseg1=5,data_tseg2=2,data_sjw=1";   // 1M/5M
constexpr int kCanFdEnterWaitMs      = 50;    // 进 BL 指令后等待时长
constexpr int kCanFdStayIntervalMs   = 5;     // 停留指令发送间隔
constexpr int kCanFdSyncIntervalMs   = 10;    // GET_SYNC 发送间隔
constexpr int kCanFdBlockRetryMax    = 10;    // 单块烧写重发上限（retries>10 失败）
constexpr int kCanFdBlockRetryWaitMs = 2000;  // 重发自块后的 ACK 等待
constexpr int kCanFdCrcSendInterval  = 10;    // GET_CRC 发送间隔
constexpr int kCanFdRebootInterval   = 10;    // REBOOT 发送间隔
constexpr int kCanFdScanRepeat       = 6;     // 广播扫描重复次数
constexpr int kCanFdScanReadMs       = 120;   // 每次扫描接收窗口
constexpr int kCanFdScanSleepMs      = 200;   // 每次扫描后等待

qint64 nowMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

// 收数据摘要（hex + 可打印字符），便于区分 APP 数据流 / AT 应答 / BL 帧
QString hexAsciiDump(const QByteArray &d, int maxShow = 32)
{
    const int n = qMin(d.size(), maxShow);
    QString hex, ascii;
    for (int i = 0; i < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(d.at(i));
        hex += QStringLiteral("%1 ").arg(int(c), 2, 16, QLatin1Char('0')).toUpper();
        ascii += (c >= 0x20 && c <= 0x7E) ? QLatin1Char(char(c)) : QLatin1Char('.');
    }
    return hex + QStringLiteral("| ") + ascii;
}

} // namespace

OtaWorker::OtaWorker(QObject *parent)
    : QObject(parent)
{
}

OtaWorker::~OtaWorker() = default;

// ═══════════════════════════════════════════════════
//  传输层（串口 / CAN）
// ═══════════════════════════════════════════════════

bool OtaWorker::openTransport(int baud)
{
    m_connected = false;
    m_transportError.clear();

    if (m_cfg.transport == Transport::Can || m_cfg.transport == Transport::CanFd) {
        // 复用宿主（CAN通讯页面）已打开的 PCAN 通道：连接状态由宿主保证
        if (m_cfg.useExternalCan) {
            m_connected = true;
            return true;
        }
    }
    if (m_cfg.transport == Transport::Serial) {
        // 复用宿主（串口助手主界面）已建立的串口连接：连接状态由宿主保证
        if (m_cfg.useExternalSerial) {
            m_connected = true;
            return true;
        }
        if (m_cfg.port.isEmpty()) {
            m_transportError = QStringLiteral("未选择串口");
            return false;
        }
        m_serial = new SerialConnection(this);
        connect(m_serial, &SerialConnection::dataReceived,
                this, &OtaWorker::onTransportData);
        connect(m_serial, &SerialConnection::connected,
                this, &OtaWorker::onTransportConnected);
        connect(m_serial, &SerialConnection::errorOccurred,
                this, &OtaWorker::onTransportError);
        // 8 数据位 / 无校验(0) / 1 停止位(0)
        m_serial->connectToPort(m_cfg.port, baud, 8, 0, 0, kConnectWaitMs);
    } else {
        m_can = new PcanConnection(this);
        connect(m_can, &PcanConnection::connected,
                this, &OtaWorker::onTransportConnected);
        connect(m_can, &PcanConnection::errorOccurred,
                this, &OtaWorker::onTransportError);
        connect(m_can, &PcanConnection::frameReceived,
                this, &OtaWorker::onCanFrame);
        if (m_cfg.transport == Transport::CanFd) {
            const QString bitrate = m_cfg.canFdBitrate.isEmpty()
                                        ? QString::fromLatin1(kDefaultCanFdBitrate)
                                        : m_cfg.canFdBitrate;
            m_can->connectToChannelFd(m_cfg.canChannel, bitrate);
        } else {
            m_can->connectToChannel(m_cfg.canChannel, m_cfg.canBaudCode);
        }
    }
    return true;
}

void OtaWorker::closeTransport()
{
    if (m_serial) {
        m_serial->disconnectFromPort();
        m_serial->deleteLater();
        m_serial = nullptr;
    }
    if (m_can) {
        m_can->disconnectFromChannel();
        m_can->deleteLater();
        m_can = nullptr;
    }
}

void OtaWorker::tx(const QByteArray &frame)
{
    // 交互过程打印：每次下发都记一条（hex + 可打印字符）
    emit logMessage(QStringLiteral("[TX] %1 字节: %2")
                        .arg(frame.size())
                        .arg(hexAsciiDump(frame, 48)));
    if (m_cfg.useExternalSerial)
        emit serialTxRequested(frame);
    else if (m_serial)
        m_serial->send(frame);
    else if (m_can)
        canSend(frame);
}

bool OtaWorker::setBaud(int baud)
{
    if (m_cfg.useExternalSerial) {
        emit serialBaudRequested(baud);
        return true;
    }
    if (!m_serial)
        return false;
    m_serial->setBaudRate(baud);
    return true;
}

void OtaWorker::onTransportData(const QByteArray &data)
{
    // 交互过程打印：每次收到的数据都记一条（hex + 可打印字符）
    emit logMessage(QStringLiteral("[RX] %1 字节: %2")
                        .arg(data.size())
                        .arg(hexAsciiDump(data, 48)));
    m_rawBuf.append(data);
    for (char c : data)
        feedRxByte(static_cast<uint8_t>(c));
    // 长时间等待期间防止原始缓冲无限增长（正常 AT / ACK 应答都是短报文）
    if (m_rawBuf.size() > 8192)
        m_rawBuf = m_rawBuf.right(4096);
    m_lastRxMs = nowMs();
}

void OtaWorker::onTransportConnected()
{
    m_connected = true;
}

void OtaWorker::onTransportError(const QString &msg)
{
    m_transportError = msg;
}

void OtaWorker::onCanFrame(quint32 id, const QByteArray &data, quint8 msgType, quint64 timestampUs)
{
    Q_UNUSED(msgType);
    Q_UNUSED(timestampUs);

    // CANFD A3 广播扫描：收集 0x531 扩展帧中的子节点 ID
    if (m_canScanMode) {
        if (id == OtaProtocol::kCanFdScanRxId && data.size() >= 8) {
            const quint8 b0 = static_cast<quint8>(data.at(0));
            const quint8 b1 = static_cast<quint8>(data.at(1));
            if (b0 == 0xAA && b1 == 0x2D) {
                // 最后两字节 ID_H ID_L 拼成 int16（大端）
                const qint16 nid = static_cast<qint16>(
                    (quint16(static_cast<quint8>(data.at(6))) << 8)
                    | quint16(static_cast<quint8>(data.at(7))));
                if (!m_canScanNodes.contains(nid))
                    m_canScanNodes.append(nid);
            }
        }
        return;
    }

    // 只收升级上行报文（ID 由配置/当前升级节点决定）
    if (id != m_cfg.canRxId)
        return;
    // 上行 AA 55 帧经 CAN/CANFD 分片到达，逐字节喂给 ACK 状态机
    m_canRxBuf.append(data);
    if (m_canRxBuf.size() > 8192)
        m_canRxBuf = m_canRxBuf.right(4096);
    for (char c : data)
        feedRxByte(static_cast<uint8_t>(c));
    m_lastRxMs = nowMs();
}

// ═══════════════════════════════════════════════════
//  ACK 接收状态机（上行帧头 AA 55；移植自参考 imu_rx）
// ═══════════════════════════════════════════════════

void OtaWorker::resetAckParser()
{
    m_rxState = WaitSync1;
    m_rxId = m_rxLen = 0;
    m_rxPayload.clear();
    m_rxCount = 0;
    m_rxCrcAccum = 1;
    clearAcks();
}

static inline uint32_t rdLe32(const QByteArray &p, int off)
{
    return uint32_t(uint8_t(p[off]))
         | (uint32_t(uint8_t(p[off + 1])) << 8)
         | (uint32_t(uint8_t(p[off + 2])) << 16)
         | (uint32_t(uint8_t(p[off + 3])) << 24);
}

void OtaWorker::feedRxByte(uint8_t data)
{
    switch (m_rxState) {
    case WaitSync1:
        if (data == 0xAA) {
            m_rxState = WaitSync2;
            m_rxCrcAccum = OtaProtocol::crc32(&data, 1, 1);
        }
        break;
    case WaitSync2:
        if (data == 0x55) {
            m_rxCrcAccum = OtaProtocol::crc32(&data, 1, m_rxCrcAccum);
            m_rxState = WaitId1;
        } else if (data == 0xAA) {
            m_rxCrcAccum = OtaProtocol::crc32(&data, 1, 1);
        } else {
            m_rxState = WaitSync1;
        }
        break;
    case WaitId1:
        m_rxIdTmp = data;
        m_rxCrcAccum = OtaProtocol::crc32(&data, 1, m_rxCrcAccum);
        m_rxState = WaitId2;
        break;
    case WaitId2:
        m_rxId = uint16_t(data << 8) | m_rxIdTmp;  // 参考: id = data<<8 | id_temp
        m_rxCrcAccum = OtaProtocol::crc32(&data, 1, m_rxCrcAccum);
        m_rxState = WaitLen1;
        break;
    case WaitLen1:
        m_rxLenTmp = data;
        m_rxCrcAccum = OtaProtocol::crc32(&data, 1, m_rxCrcAccum);
        m_rxState = WaitLen2;
        break;
    case WaitLen2: {
        m_rxLen = uint16_t(data << 8) | m_rxLenTmp;
        m_rxCrcAccum = OtaProtocol::crc32(&data, 1, m_rxCrcAccum);
        if (m_rxLen > 0 && m_rxLen <= 1000) {
            m_rxCount = 0;
            m_rxPayload.clear();
            m_rxPayload.reserve(m_rxLen);
            m_rxState = Payload;
        } else {
            m_rxState = WaitSync1;
        }
        break;
    }
    case Payload:
        m_rxPayload.append(char(data));
        m_rxCrcAccum = OtaProtocol::crc32(&data, 1, m_rxCrcAccum);
        if (++m_rxCount == m_rxLen)
            m_rxState = WaitCrc1;
        break;
    case WaitCrc1:
        m_rxCrcTmp[0] = data;
        m_rxState = WaitCrc2;
        break;
    case WaitCrc2:
        m_rxCrcTmp[1] = data;
        m_rxState = WaitCrc3;
        break;
    case WaitCrc3:
        m_rxCrcTmp[2] = data;
        m_rxState = WaitCrc4;
        break;
    case WaitCrc4: {
        m_rxCrcTmp[3] = data;
        uint32_t crc = uint32_t(m_rxCrcTmp[0])
                     | (uint32_t(m_rxCrcTmp[1]) << 8)
                     | (uint32_t(m_rxCrcTmp[2]) << 16)
                     | (uint32_t(data) << 24);
        if (crc == m_rxCrcAccum && m_rxPayload.size() >= 8) {
            uint32_t word0 = rdLe32(m_rxPayload, 0);
            uint32_t word1 = rdLe32(m_rxPayload, 4);
            if (m_rxId == OtaProtocol::ACK_CMD) {
                // 参考实现：command(word0)==0x10 视为 OK
                if (word0 == OtaProtocol::OK)
                    m_ackOk = true;
            } else if (m_rxId == OtaProtocol::ACK_CRC) {
                m_crcAck = word1;
                m_gotCrcAck = true;
            } else if (m_rxId == OtaProtocol::ACK_OFFSET) {
                m_offsetAck = word1;
                m_gotOffsetAck = true;
            }
        }
        m_rxState = WaitSync1;
        break;
    }
    }
}

// ═══════════════════════════════════════════════════
//  可取消的等待 / 睡眠 / 原始读取
// ═══════════════════════════════════════════════════

bool OtaWorker::waitEvent(int timeoutMs, const std::function<bool()> &cond)
{
    if (cond())
        return true;
    QEventLoop loop;
    QTimer tick;
    // 轮询间隔直接决定每块 ACK 的识别延迟：50ms → 1ms，
    // 64B/块的烧写速率提升约 4~6 倍（串口 115200 下一块本身只需约 6ms）
    tick.setInterval(1);
    connect(&tick, &QTimer::timeout, &loop, [&]() {
        if (m_cancel.load() || cond())
            loop.quit();
    });
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    tick.start();
    loop.exec();
    tick.stop();
    return !m_cancel.load() && cond();
}

bool OtaWorker::sleepMs(int ms)
{
    int waited = 0;
    while (waited < ms) {
        if (m_cancel.load())
            return false;
        int step = qMin(20, ms - waited);
        QThread::msleep(step);
        waited += step;
    }
    return true;
}

bool OtaWorker::waitConnected(int timeoutMs)
{
    // 打开失败（如串口被占用）会立刻置 m_transportError，不必干等满超时
    return waitEvent(timeoutMs, [this] {
        return m_connected || !m_transportError.isEmpty();
    });
}

// 收原始字节直到串口静默 quietMs（或整体超时 timeoutMs）；返回收到字节数，内容在 m_rawBuf
int OtaWorker::readQuiet(int timeoutMs, int quietMs)
{
    m_rawBuf.clear();
    m_lastRxMs = nowMs();
    waitEvent(timeoutMs, [this, quietMs] {
        return !m_rawBuf.isEmpty() && (nowMs() - m_lastRxMs) >= quietMs;
    });
    return m_rawBuf.size();
}

bool OtaWorker::sendText(const char *text)
{
    if (!m_serial && !m_cfg.useExternalSerial)
        return false;
    const QByteArray t(text);
    emit logMessage(QStringLiteral("[TX] 文本 %1 字节: %2")
                        .arg(t.size())
                        .arg(hexAsciiDump(t, 48)));
    if (m_cfg.useExternalSerial)
        emit serialTxRequested(t);
    else
        m_serial->send(t);
    return true;
}

void OtaWorker::resetSession()
{
    m_appBaud  = (m_cfg.appBaud > 0) ? m_cfg.appBaud : OtaProtocol::kBootBaud;
    m_versionBuf.clear();
    m_rawBuf.clear();
}

void OtaWorker::fail(const QString &reason)
{
    emit phaseChanged(Phase::Failed, reason);
    emit logMessage(QStringLiteral("✗ %1").arg(reason));
    closeTransport();
    emit finished(false, reason);
}

// ═══════════════════════════════════════════════════
//  版本读取（仅 UI「读取版本」按钮用，直接发 AT+VERSION）
// ═══════════════════════════════════════════════════

bool OtaWorker::readVersionInternal(int windowMs, QString *out)
{
    m_versionBuf.clear();

    if (!sendText(OtaProtocol::kCmdVersion))
        return false;
    readQuiet(windowMs, kQuietBreakMs);
    m_versionBuf = QString::fromLatin1(m_rawBuf);
    emit logMessage(QStringLiteral("版本应答：%1").arg(m_versionBuf.trimmed()));
    emit versionRead(m_versionBuf);
    if (out) *out = m_versionBuf;
    return true;
}

// ═══════════════════════════════════════════════════
//  同步 / 擦除 / 烧写 / 校验 / 重启
// ═══════════════════════════════════════════════════

bool OtaWorker::getSyncAck(int timeoutMs)
{
    clearAcks();
    return waitEvent(timeoutMs, [this] { return m_ackOk; });
}

bool OtaWorker::doSync(int timeoutMs)
{
    const QByteArray syncCmd = OtaProtocol::buildLongCmd(OtaProtocol::GET_SYNC);
    const int intervalMs = (m_cfg.transport == Transport::CanFd) ? kCanFdSyncIntervalMs : 20;
    for (int i = 0; i < 3; ++i) {
        tx(syncCmd);
        if (!sleepMs(intervalMs))
            return false;
    }
    return getSyncAck(timeoutMs);
}

// 进 BL：按 APP 波特率发进 BL 指令 → 切到 Bootloader 固定波特率 115200
//       → 盲发停留指令覆盖软复位窗口 → 同步
bool OtaWorker::enterBootloader()
{
    if (m_cfg.autoReset) {
        emit logMessage(QStringLiteral("使用串口波特率 %1 发送进入 bootloader 指令").arg(m_appBaud));
        // 按研发侧上位机升级顺序：0x78 前置指令 ×4 → 0x88BB（参数 A）×4 → 0x88BB（参数 B）×4
        // 新固件（如 72241752）必须先收到 0x78 才会响应 0x88BB 复位进 BL
        const QByteArray pre = OtaProtocol::buildEnterPreCmd();
        for (int i = 0; i < 4; ++i) {
            tx(pre);
            if (!sleepMs(20))
                return false;
        }
        const QByteArray enter = OtaProtocol::buildEnterBootCmd();
        const QByteArray enterAlt = OtaProtocol::buildEnterBootCmdAlt();
        for (int i = 0; i < 4; ++i) {
            tx(enter);
            if (!sleepMs(20))
                return false;
        }
        for (int i = 0; i < 4; ++i) {
            tx(enterAlt);
            if (!sleepMs(20))
                return false;
        }
        if (m_serial)
            m_serial->drainTx(500);   // 等 12 帧全部发出
        if (!sleepMs(1000))           // 给设备复位进 BL 的时间（实测约 1s）
            return false;
    } else {
        emit logMessage(QStringLiteral("手动模式：请确认设备已进入 Bootloader"));
    }

    // Bootloader 波特率固定 115200（APP 的波特率可能是 460800 等，进 BL 后要切过去）
    if ((m_serial || m_cfg.useExternalSerial) && m_appBaud != OtaProtocol::kBootBaud) {
        emit logMessage(QStringLiteral("切换到 Bootloader 固定波特率 %1").arg(OtaProtocol::kBootBaud));
        setBaud(OtaProtocol::kBootBaud);
        if (!sleepMs(50))
            return false;
    }

    if (m_cfg.autoReset) {
        // 覆盖软复位窗口：盲发停留指令，确保 bootloader 及时收到
        for (int i = 0; i < kForsenseWindowCount; ++i) {
            if (!sendText(OtaProtocol::kCmdStay))
                return false;
            if (!sleepMs(kForsenseIntervalMs))
                return false;
        }
    }
    if (doSync(kSyncTimeoutMs)) {
        emit logMessage(QStringLiteral("bootloader 同步成功"));
        return true;
    }

    // 继续盲发停留指令等待，保留手动断电再上电的机会
    emit logMessage(QStringLiteral("未同步到 bootloader，继续在 %1 bps 等待").arg(OtaProtocol::kBootBaud));
    for (int i = 0; i < kForsenseWindowCount; ++i) {
        if (!sendText(OtaProtocol::kCmdStay))
            return false;
        if (!sleepMs(kForsenseIntervalMs))
            return false;
    }
    for (int retry = 0; retry < kForsenseSyncRetries; ++retry) {
        if (m_cancel.load())
            return false;
        if (!sendText(OtaProtocol::kCmdStay))
            return false;
        if (!sleepMs(kForsenseIntervalMs))
            return false;
        if (doSync(kSyncTimeoutMs)) {
            emit logMessage(QStringLiteral("bootloader 同步成功"));
            return true;
        }
        emit logMessage(QStringLiteral("等待 bootloader 同步，可在此期间对设备断电再上电... (%1/%2)")
                            .arg(retry + 1).arg(kForsenseSyncRetries));
    }
    return false;
}

bool OtaWorker::eraseChip()
{
    clearAcks();
    emit logMessage(QStringLiteral("正在擦除，最长等待 %1 秒...").arg(kEraseAckWaitMs / 1000));
    tx(OtaProtocol::buildLongCmd(OtaProtocol::CHIP_ERASE));
    // 擦除完成才回 ACK，这里只留一小段让指令发完，其余交给 ACK 等待
    if (!sleepMs(100))
        return false;
    if (!waitEvent(kEraseAckWaitMs, [this] { return m_ackOk; })) {
        emit logMessage(QStringLiteral("擦除应答超时"));
        return false;
    }
    emit logMessage(QStringLiteral("擦除成功"));
    return true;
}

bool OtaWorker::programFirmware(const QByteArray &fw)
{
    const uint32_t total = uint32_t(fw.size());
    uint32_t sent = 0;

    emit logMessage(QStringLiteral("正在写入（%1 字节，%2 字节/块），请稍候...")
                        .arg(total).arg(OtaProtocol::kBlockSize));

    while (sent < total) {
        if (m_cancel.load())
            return false;

        const uint32_t n = qMin<uint32_t>(uint32_t(OtaProtocol::kBlockSize), total - sent);
        const QByteArray frame = OtaProtocol::buildDataFrame(
            sent, uint16_t(n),
            reinterpret_cast<const uint8_t*>(fw.constData()) + sent);

        if (!sendBlockWithRetry(frame, sent))
            return false;

        sent += n;
        emit progress(qBound(0, int((quint64(sent) * 100) / total), 100));
    }
    emit logMessage(QStringLiteral("固件全部发送完成（%1 字节）").arg(total));
    return true;
}

// 发一块并等设备确认该 offset；未确认则重同步后重发，超 kBlockRetryMax 次失败
bool OtaWorker::sendBlockWithRetry(const QByteArray &frame, uint32_t offset)
{
    int retries = 0;
    while (true) {
        if (m_cancel.load())
            return false;

        clearAcks();
        tx(frame);
        // 不再固定等 20ms：ACK 只会在设备收完本块后返回，直接等事件即可
        if (waitEvent(kBlockAckWaitMs, [this, offset] {
                return m_gotOffsetAck && m_offsetAck == offset;
            }))
            return true;

        if (++retries > kBlockRetryMax) {
            emit logMessage(QStringLiteral("数据包确认超时：偏移 %1，已重试 %2 次")
                                .arg(offset).arg(kBlockRetryMax));
            return false;
        }
        emit logMessage(QStringLiteral("等待数据包确认：偏移 %1，重试 %2/%3")
                            .arg(offset).arg(retries).arg(kBlockRetryMax));
        if (!doSync(kSyncTimeoutMs))
            emit logMessage(QStringLiteral("重同步未确认，继续重发本块"));
    }
}

OtaWorker::CrcCheck OtaWorker::verifyCrc(uint32_t expectCrc)
{
    clearAcks();
    const QByteArray crcCmd = OtaProtocol::buildLongCmd(OtaProtocol::GET_CRC);
    for (int i = 0; i < 3; ++i) {
        tx(crcCmd);
        if (!sleepMs(10))
            return CrcCheck::NoAck;
    }

    emit logMessage(QStringLiteral("准备获取设备端 CRC"));
    if (!sleepMs(1000))
        return CrcCheck::NoAck;
    if (!waitEvent(1000, [this] { return m_gotCrcAck; })) {
        emit logMessage(QStringLiteral("未收到芯片 CRC 应答"));
        return CrcCheck::NoAck;
    }

    emit logMessage(QStringLiteral("文件名中的 CRC：%1，设备端 CRC：%2").arg(expectCrc).arg(m_crcAck));
    if (m_crcAck != expectCrc) {
        emit logMessage(QStringLiteral("CRC 校验不通过"));
        return CrcCheck::Mismatch;
    }
    emit logMessage(QStringLiteral("CRC 校验通过"));
    return CrcCheck::Ok;
}

void OtaWorker::rebootDevice()
{
    const QByteArray rebootCmd = OtaProtocol::buildLongCmd(OtaProtocol::REBOOT);
    for (int i = 0; i < 3; ++i) {
        tx(rebootCmd);
        if (!sleepMs(10))
            return;
    }
    emit logMessage(QStringLiteral("已发送重启指令，设备将运行新固件"));
}

// ═══════════════════════════════════════════════════
//  串口升级主流程
// ═══════════════════════════════════════════════════

void OtaWorker::runSerialUpgrade()
{
    resetSession();

    // ── 0. 固件预检（纯本地，先于进入 BL：固件不合法时不把设备留在 Bootloader）──
    QFile fwFile(m_cfg.firmwarePath);
    if (!fwFile.open(QIODevice::ReadOnly)) {
        fail(QStringLiteral("无法打开固件文件：%1").arg(m_cfg.firmwarePath));
        return;
    }
    const QByteArray fw = fwFile.readAll();
    fwFile.close();

    const QString fileName = QFileInfo(m_cfg.firmwarePath).fileName();
    if (!fileName.endsWith(QStringLiteral(".firmware"), Qt::CaseInsensitive))
        emit logMessage(QStringLiteral("提示：固件扩展名不是 .firmware（继续执行）"));

    const uint32_t expectCrc = OtaProtocol::extractCrcFromFileName(fileName);
    if (expectCrc == 0) {
        if (!m_cfg.allowNoNameCrc) {
            fail(QStringLiteral("固件文件名缺少 #CRC<CRC32> 标识，无法做升级后校验"));
            return;
        }
        emit logMessage(QStringLiteral("[提示] 固件文件名未带 #CRC，本次升级将跳过 CRC32 校验"));
    }
    if (fw.size() <= 0 || fw.size() % 4 != 0) {
        fail(QStringLiteral("固件大小 %1 非法（必须为 4 的倍数）").arg(fw.size()));
        return;
    }
    emit logMessage(QStringLiteral("固件：%1，大小 %2 字节，文件名 CRC=%3")
                        .arg(fileName).arg(fw.size()).arg(expectCrc));

    // ── 1. 连接链路 ──
    emit phaseChanged(Phase::Connecting, QStringLiteral("连接设备..."));
    if (!openTransport(m_appBaud) || !waitConnected(kConnectWaitMs) || !m_connected) {
        fail(QStringLiteral("连接失败：%1").arg(
                 m_transportError.isEmpty() ? QStringLiteral("超时") : m_transportError));
        return;
    }
    if (m_cfg.useExternalSerial)
        emit logMessage(QStringLiteral("使用主界面串口连接 %1（波特率 %2）")
                            .arg(m_cfg.port).arg(m_appBaud));
    else
        emit logMessage(QStringLiteral("串口 %1 已打开（波特率 %2）")
                            .arg(m_cfg.port).arg(m_appBaud));

    // ── 2. 进入 Bootloader 并同步 ──
    emit phaseChanged(Phase::Resetting, QStringLiteral("发送进入指令，进入 Bootloader..."));
    emit phaseChanged(Phase::Handshaking, QStringLiteral("与 Bootloader 握手..."));
    if (!enterBootloader()) {
        fail(QStringLiteral("Bootloader 同步失败：请检查波特率，或对设备断电再上电后重试"));
        return;
    }

    // ── 3. 擦除 → 烧写 → 校验（仅 CRC 不一致才整轮重试）──
    bool ok = false;
    for (int round = 1; round <= kUpgradeRounds; ++round) {
        if (m_cancel.load()) { fail(QStringLiteral("已取消")); return; }

        if (round > 1) {
            emit logMessage(QStringLiteral("───── 第 %1 轮重试（CRC 未通过）─────").arg(round));
            if (!doSync(kSyncTimeoutMs)) {
                fail(QStringLiteral("重试前重新同步失败"));
                return;
            }
        }

        emit phaseChanged(Phase::Erasing, QStringLiteral("擦除 Flash..."));
        emit logMessage(QStringLiteral("[1/4] 擦除 APP 区域"));
        if (!eraseChip()) {
            fail(QStringLiteral("擦除失败，已停止升级"));
            return;
        }

        emit phaseChanged(Phase::Programming, QStringLiteral("烧写固件..."));
        emit progress(0);
        emit logMessage(QStringLiteral("[2/4] 写入固件"));
        if (!programFirmware(fw)) {
            fail(QStringLiteral("烧写中断，已停止升级；设备 APP 可能已不完整"));
            return;
        }

        emit phaseChanged(Phase::Verifying, QStringLiteral("CRC 校验..."));
        if (expectCrc == 0) {
            emit logMessage(QStringLiteral("[3/4] 固件无 #CRC 标识，跳过 CRC 校验"));
            ok = true;
            break;
        }
        emit logMessage(QStringLiteral("[3/4] CRC 校验"));
        const CrcCheck rc = verifyCrc(expectCrc);
        if (rc != CrcCheck::Ok) {
            if (rc == CrcCheck::Mismatch) {
                emit logMessage(QStringLiteral("[警告] CRC 校验失败，将重新擦除并写入"));
                continue;
            }
            fail(QStringLiteral("CRC 通信失败，已停止升级"));
            return;
        }

        ok = true;
        break;
    }

    if (!ok) {
        fail(QStringLiteral("升级失败：擦除/烧写/校验重试 %1 轮仍未通过").arg(kUpgradeRounds));
        return;
    }

    // ── 4. 重启与收尾（成功以 CRC 为准）──
    if (!sleepMs(20)) { fail(QStringLiteral("已取消")); return; }
    emit progress(100);

    emit phaseChanged(Phase::Rebooting, QStringLiteral("重启设备..."));
    emit logMessage(QStringLiteral("[4/4] 发送重启指令，让设备运行新 APP"));
    rebootDevice();

    emit logMessage(QStringLiteral("等待设备运行新 APP（%1 秒）...").arg(kPostRebootWaitMs / 1000));
    if (!sleepMs(kPostRebootWaitMs)) { fail(QStringLiteral("已取消")); return; }

    closeTransport();
    emit phaseChanged(Phase::Done, QStringLiteral("升级成功"));
    emit logMessage(QStringLiteral("===== ✓ 升级成功，对设备重新上电后即可正常使用 ====="));
    emit finished(true, QStringLiteral("升级成功"));
}

// 只读版本（不擦写）：UI「读取版本」按钮走这里
void OtaWorker::runReadVersionOnly()
{
    resetSession();

    emit logMessage(QStringLiteral("===== 读取设备版本 ====="));
    emit phaseChanged(Phase::Connecting, QStringLiteral("连接设备..."));
    if (!openTransport(m_appBaud) || !waitConnected(kConnectWaitMs) || !m_connected) {
        fail(QStringLiteral("连接失败：%1").arg(
                 m_transportError.isEmpty() ? QStringLiteral("超时") : m_transportError));
        return;
    }

    QString ver;
    readVersionInternal(600, &ver);
    closeTransport();

    if (ver.trimmed().isEmpty()) {
        const QString why = QStringLiteral("未读到版本应答（请检查串口与波特率）");
        emit phaseChanged(Phase::Failed, why);
        emit logMessage(QStringLiteral("✗ %1").arg(why));
        emit finished(false, why);
        return;
    }

    emit phaseChanged(Phase::Done, QStringLiteral("版本读取完成"));
    emit logMessage(QStringLiteral("===== ✓ 版本读取完成 ====="));
    emit finished(true, QStringLiteral("版本：%1").arg(ver.trimmed()));
}

// 连接串口并实时打印收到的数据（OTA 面板「连接」按钮）：
// 只打开串口、不改设备状态，持续把收到的每批数据显示到日志，直到用户点「断开」
void OtaWorker::runConnectTest()
{
    resetSession();

    emit logMessage(QStringLiteral("===== 连接串口（实时查看设备输出）====="));
    emit phaseChanged(Phase::Connecting, QStringLiteral("连接设备..."));
    if (!openTransport(m_appBaud) || !waitConnected(kConnectWaitMs) || !m_connected) {
        fail(QStringLiteral("连接失败：%1").arg(
                 m_transportError.isEmpty() ? QStringLiteral("超时") : m_transportError));
        return;
    }
    emit logMessage(QStringLiteral("串口 %1 已打开（波特率 %2），实时显示收到的数据；点「断开」结束")
                        .arg(m_cfg.port).arg(m_appBaud));
    emit phaseChanged(Phase::Done, QStringLiteral("已连接，正在显示设备输出"));

    while (!m_cancel.load()) {
        // 交还事件循环 200ms 处理数据接收（onTransportData 会逐批打印 [RX]）
        waitEvent(200, [] { return false; });
        if (!m_transportError.isEmpty())
            break;
    }

    closeTransport();
    emit logMessage(QStringLiteral("===== 串口已断开 ====="));
    emit phaseChanged(Phase::Idle, QStringLiteral("已断开"));
    emit finished(true, QStringLiteral("串口已断开"));
}

// ═══════════════════════════════════════════════════
//  CAN 升级（原极 CAN OTA 手册：协议帧经 CAN ID 0x64 按 8 字节/帧传输）
// ═══════════════════════════════════════════════════

void OtaWorker::canSendRaw(quint32 id, const QByteArray &data, bool extended)
{
    if (!m_can && !m_cfg.useExternalCan)
        return;
    // 经典 CAN：8 字节/帧；CANFD：64 字节/帧（末帧由 PcanConnection 按 DLC 补齐）
    const int maxChunk = (m_cfg.transport == Transport::CanFd) ? 64 : 8;
    for (int off = 0; off < data.size(); off += maxChunk) {
        const QByteArray chunk = data.mid(off, maxChunk);
        if (m_cfg.useExternalCan)
            emit canTxRequested(id, chunk, extended);
        else
            m_can->send(id, chunk, extended);
    }
}

void OtaWorker::canSend(const QByteArray &payload)
{
    canSendRaw(m_cfg.canTxId, payload, m_cfg.canExtended);
}

void OtaWorker::canSendStayString()
{
    // 经典 CAN：HC32MCU_FORSENSE（16B → 2 个 8B 帧）
    // CANFD：GD32MCU_FORSENSE（16B → 1 个 CANFD 帧）
    const QByteArray str = (m_cfg.transport == Transport::CanFd)
                               ? QByteArray(OtaProtocol::kCmdStayGd32)
                               : QByteArray(OtaProtocol::kCmdStay);
    tx(str);
}

bool OtaWorker::canEnterBoot()
{
    const bool fd = (m_cfg.transport == Transport::CanFd);
    if (m_cfg.autoReset) {
        const QByteArray enter = OtaProtocol::buildEnterBootCmd();
        emit logMessage(QStringLiteral("[%1] 发送进入 Bootloader 指令（%2 字节 ×3，CAN ID 0x%3）")
                            .arg(fd ? QStringLiteral("CANFD") : QStringLiteral("CAN"))
                            .arg(enter.size()).arg(m_cfg.canTxId, 0, 16));
        for (int i = 0; i < 3; ++i) {
            tx(enter);
            if (!sleepMs(20))
                return false;
        }
        if (!sleepMs(fd ? kCanFdEnterWaitMs : kCanEnterWaitMs))
            return false;
    } else {
        emit logMessage(QStringLiteral("手动模式：请确认设备已进入 Bootloader"));
    }

    // Bootloader 启动后主动发送 *_UPLOADER 字符串，此窗口内上位机需发送
    // *_MCU_FORSENSE 让设备停留在 Bootloader 而不跳回 APP
    // （CAN=HC32MCU_FORSENSE ×10 间隔 50ms；CANFD=GD32MCU_FORSENSE ×10 间隔 5ms）
    emit logMessage(QStringLiteral("[%1] 发送停留指令 %2 ×%3")
                        .arg(fd ? QStringLiteral("CANFD") : QStringLiteral("CAN"),
                             QString::fromLatin1(fd ? OtaProtocol::kCmdStayGd32
                                                    : OtaProtocol::kCmdStay))
                        .arg(kCanStayCount));
    const int stayInterval = fd ? kCanFdStayIntervalMs : kCanStayIntervalMs;
    for (int i = 0; i < kCanStayCount; ++i) {
        canSendStayString();
        if (!sleepMs(stayInterval))
            return false;
    }
    return true;
}

bool OtaWorker::canSyncBoot()
{
    const bool fd = (m_cfg.transport == Transport::CanFd);
    if (doSync(kSyncTimeoutMs)) {
        emit logMessage(QStringLiteral("bootloader 同步成功"));
        return true;
    }

    // 手册流程：未同步时持续发停留指令并重试 do_sync()（期间可对设备断电再上电）
    emit logMessage(QStringLiteral("[%1] 未同步到 bootloader，继续发送停留指令等待...")
                        .arg(fd ? QStringLiteral("CANFD") : QStringLiteral("CAN")));
    const int stayInterval = fd ? kCanFdStayIntervalMs : kCanStayIntervalMs;
    for (int retry = 0; retry < kCanSyncMaxRetries; ++retry) {
        if (m_cancel.load())
            return false;
        canSendStayString();
        if (!sleepMs(stayInterval))
            return false;
        if (doSync(kSyncTimeoutMs)) {
            emit logMessage(QStringLiteral("bootloader 同步成功"));
            return true;
        }
        if ((retry + 1) % 10 == 0)
            emit logMessage(QStringLiteral("[%1] 等待 bootloader 同步，可在此期间对设备断电再上电... (%2/%3)")
                                .arg(fd ? QStringLiteral("CANFD") : QStringLiteral("CAN"))
                                .arg(retry + 1).arg(kCanSyncMaxRetries));
    }
    return false;
}

bool OtaWorker::canErase()
{
    clearAcks();
    emit logMessage(QStringLiteral("正在擦除，最长等待 %1 秒...").arg(kEraseAckWaitMs / 1000));
    tx(OtaProtocol::buildLongCmd(OtaProtocol::CHIP_ERASE));
    // 手册：发送擦除指令后固定等待 2s，再等待成功 ACK（最长 30s）
    if (!sleepMs(kCanEraseDelayMs))
        return false;
    if (!waitEvent(kEraseAckWaitMs, [this] { return m_ackOk; })) {
        emit logMessage(QStringLiteral("擦除应答超时"));
        return false;
    }
    emit logMessage(QStringLiteral("擦除成功"));
    return true;
}

bool OtaWorker::canProgram(const QByteArray &fw)
{
    const bool fd = (m_cfg.transport == Transport::CanFd);
    const QString tag = fd ? QStringLiteral("CANFD") : QStringLiteral("CAN");
    const uint32_t total = uint32_t(fw.size());
    uint32_t sent = 0;

    emit logMessage(QStringLiteral("[%1] 正在写入（%2 字节，%3 字节/块）...")
                        .arg(tag).arg(total).arg(OtaProtocol::kBlockSize));

    while (sent < total) {
        if (m_cancel.load())
            return false;

        const uint32_t n = qMin<uint32_t>(uint32_t(OtaProtocol::kBlockSize), total - sent);
        const QByteArray frame = OtaProtocol::buildDataFrame(
            sent, uint16_t(n),
            reinterpret_cast<const uint8_t*>(fw.constData()) + sent);

        int retries = 0;
        while (true) {
            if (m_cancel.load())
                return false;

            clearAcks();
            tx(frame);
            // 设备写入 flash 成功后回 ACK_OFFSET(0x753D)，result 为已确认的 offset
            const int ackWaitMs = (fd && retries > 0) ? kCanFdBlockRetryWaitMs : kBlockAckWaitMs;
            if (waitEvent(ackWaitMs, [this, sent] {
                    return m_gotOffsetAck && m_offsetAck == sent;
                }))
                break;

            const int retryMax = fd ? kCanFdBlockRetryMax : kCanBlockRetryMax;
            if (++retries > retryMax) {
                emit logMessage(QStringLiteral("[%1] 数据包确认超时：偏移 %2，已重试 %3 次")
                                    .arg(tag).arg(sent).arg(retryMax));
                return false;
            }
            if (fd) {
                // CANFD 手册：重发前仅等待 10ms，不做重同步
                if (!sleepMs(10))
                    return false;
            } else {
                // CAN 手册：未确认时先 do_sync() 重同步，再重发本块
                if (!doSync(kSyncTimeoutMs))
                    emit logMessage(QStringLiteral("[%1] 重同步未确认，继续重发本块").arg(tag));
            }
        }

        sent += n;
        emit progress(qBound(0, int(1.0 + (double(sent) / double(total)) * 80.0), 100));
    }
    emit logMessage(QStringLiteral("[%1] 固件全部发送完成（%2 字节）").arg(tag).arg(total));
    return true;
}

OtaWorker::CrcCheck OtaWorker::canVerifyCrc(uint32_t expectCrc)
{
    const bool fd = (m_cfg.transport == Transport::CanFd);
    const QString tag = fd ? QStringLiteral("CANFD") : QStringLiteral("CAN");
    clearAcks();
    const QByteArray crcCmd = OtaProtocol::buildLongCmd(OtaProtocol::GET_CRC);
    const int interval = fd ? kCanFdCrcSendInterval : kCanCrcSendInterval;
    for (int i = 0; i < kCanCrcSendCount; ++i) {
        if (!sleepMs(interval))
            return CrcCheck::NoAck;
        tx(crcCmd);
    }

    emit logMessage(QStringLiteral("准备获取设备端 CRC"));
    // 手册：发送后睡 1s，再留 1s 读应答
    if (!sleepMs(1000))
        return CrcCheck::NoAck;
    if (!waitEvent(1000, [this] { return m_gotCrcAck; })) {
        emit logMessage(QStringLiteral("[%1] 未收到芯片 CRC 应答").arg(tag));
        return CrcCheck::NoAck;
    }

    emit logMessage(QStringLiteral("文件名中的 CRC：%1，设备端 CRC：%2").arg(expectCrc).arg(m_crcAck));
    if (m_crcAck != expectCrc) {
        emit logMessage(QStringLiteral("[%1] CRC 校验不通过").arg(tag));
        return CrcCheck::Mismatch;
    }
    emit logMessage(QStringLiteral("[%1] CRC 校验通过").arg(tag));
    return CrcCheck::Ok;
}

bool OtaWorker::canReboot()
{
    const bool fd = (m_cfg.transport == Transport::CanFd);
    const QByteArray rebootCmd = OtaProtocol::buildLongCmd(OtaProtocol::REBOOT);
    const int interval = fd ? kCanFdRebootInterval : 20;
    for (int i = 0; i < kCanRebootCount; ++i) {
        tx(rebootCmd);
        if (!sleepMs(interval))
            return false;
    }
    emit logMessage(QStringLiteral("[%1] 已发送重启指令，设备将运行新固件")
                        .arg(fd ? QStringLiteral("CANFD") : QStringLiteral("CAN")));
    return true;
}

bool OtaWorker::canScanNodes()
{
    if (!m_can && !m_cfg.useExternalCan)
        return false;
    emit logMessage(QStringLiteral("[CANFD] 广播扫描 A3 子节点（TX=0x%1, RX=0x%2，扩展帧）")
                        .arg(OtaProtocol::kCanFdScanTxId, 0, 16)
                        .arg(OtaProtocol::kCanFdScanRxId, 0, 16));
    m_canScanNodes.clear();
    m_canScanMode = true;

    const QByteArray scanCmd = QByteArray::fromHex("552DFFFFFFFFFFFF");
    for (int i = 0; i < kCanFdScanRepeat; ++i) {
        if (m_cancel.load()) {
            m_canScanMode = false;
            return false;
        }
        canSendRaw(OtaProtocol::kCanFdScanTxId, scanCmd, true);
        waitEvent(kCanFdScanReadMs, [] { return false; });   // 接收窗口（保持事件循环以收帧）
        if (!sleepMs(kCanFdScanSleepMs)) {
            m_canScanMode = false;
            return false;
        }
    }
    m_canScanMode = false;

    if (m_canScanNodes.isEmpty()) {
        emit logMessage(QStringLiteral("[CANFD] 未扫描到 A3 子节点"));
        return false;
    }
    emit logMessage(QStringLiteral("[CANFD] 扫描到 %1 个设备：").arg(m_canScanNodes.size()));
    for (int i = 0; i < m_canScanNodes.size(); ++i) {
        const qint16 nid = m_canScanNodes.at(i);
        emit logMessage(QStringLiteral("  [%1] 子节点ID=%2 (0x%3)")
                            .arg(i + 1).arg(nid)
                            .arg(quint16(nid), 4, 16, QLatin1Char('0')));
    }
    return true;
}

bool OtaWorker::runCanUpgradeOnce(const QByteArray &fw, uint32_t expectCrc, QString *errMsg)
{
    auto failHere = [errMsg](const QString &msg) {
        if (errMsg) *errMsg = msg;
        return false;
    };
    const QString tag = (m_cfg.transport == Transport::CanFd) ? QStringLiteral("CANFD")
                                                              : QStringLiteral("CAN");

    // ── 进入 Bootloader 并同步 ──
    emit phaseChanged(Phase::Resetting, QStringLiteral("发送进入指令，进入 Bootloader..."));
    emit logMessage(QStringLiteral("[1/5] 进入 Bootloader"));
    if (!canEnterBoot())
        return failHere(m_cancel.load() ? QStringLiteral("已取消")
                                        : QStringLiteral("进入 Bootloader 失败"));

    emit phaseChanged(Phase::Handshaking, QStringLiteral("与 Bootloader 握手..."));
    emit logMessage(QStringLiteral("[2/5] 等待 Bootloader 同步"));
    if (!canSyncBoot())
        return failHere(m_cancel.load()
            ? QStringLiteral("已取消")
            : QStringLiteral("Bootloader 同步失败：请确认设备已处于 Bootloader 且 CAN 通道正常"));

    // ── 擦除 → 烧写 → 校验（最多 3 轮；擦除/烧写/校验失败都整轮重试）──
    bool ok = false;
    QString lastErr;
    for (int round = 1; round <= kUpgradeRounds; ++round) {
        if (m_cancel.load())
            return failHere(QStringLiteral("已取消"));

        if (round > 1) {
            emit logMessage(QStringLiteral("───── 第 %1 轮重试（%2）─────").arg(round).arg(lastErr));
            if (!doSync(kSyncTimeoutMs))
                return failHere(QStringLiteral("重试前重新同步失败"));
        }

        emit phaseChanged(Phase::Erasing, QStringLiteral("擦除 Flash..."));
        emit logMessage(QStringLiteral("[3/5] 擦除 APP 区域"));
        bool erased = false;
        for (int tries = 0; tries < kCanEraseTries && !erased; ++tries) {
            if (m_cancel.load())
                return failHere(QStringLiteral("已取消"));
            if (tries > 0)
                emit logMessage(QStringLiteral("[%1] 擦除失败，重试 %2/%3")
                                    .arg(tag).arg(tries).arg(kCanEraseTries - 1));
            erased = canErase();
        }
        if (!erased) {
            lastErr = QStringLiteral("擦除失败");
            emit logMessage(QStringLiteral("[%1] 擦除失败，重新开始本轮升级").arg(tag));
            continue;
        }
        emit progress(1);

        emit phaseChanged(Phase::Programming, QStringLiteral("烧写固件..."));
        emit logMessage(QStringLiteral("[4/5] 写入固件"));
        if (!canProgram(fw)) {
            if (m_cancel.load())
                return failHere(QStringLiteral("已取消"));
            lastErr = QStringLiteral("烧写失败");
            emit logMessage(QStringLiteral("[%1] 烧写失败，重新开始本轮升级").arg(tag));
            continue;
        }

        if (expectCrc == 0) {
            emit logMessage(QStringLiteral("[5/5] 固件无 #CRC 标识，跳过 CRC 校验"));
            ok = true;
            break;
        }

        emit phaseChanged(Phase::Verifying, QStringLiteral("CRC 校验..."));
        emit logMessage(QStringLiteral("[5/5] CRC 校验"));
        const CrcCheck rc = canVerifyCrc(expectCrc);
        if (rc == CrcCheck::NoAck && m_cancel.load())
            return failHere(QStringLiteral("已取消"));
        if (rc != CrcCheck::Ok) {
            lastErr = (rc == CrcCheck::Mismatch) ? QStringLiteral("CRC 校验不通过")
                                                 : QStringLiteral("CRC 通信失败");
            emit logMessage(QStringLiteral("[%1] %2，重新擦除并写入").arg(tag, lastErr));
            continue;
        }

        ok = true;
        break;
    }

    if (!ok) {
        return failHere(QStringLiteral("升级失败：擦除/烧写/校验重试 %1 轮仍未通过（%2）")
                            .arg(kUpgradeRounds).arg(lastErr));
    }

    // ── 重启 ──
    if (!sleepMs(20))
        return failHere(QStringLiteral("已取消"));
    emit progress(100);
    emit phaseChanged(Phase::Rebooting, QStringLiteral("重启设备..."));
    emit logMessage(QStringLiteral("[5/5] 发送重启指令，让设备运行新 APP"));
    if (!canReboot())
        return failHere(QStringLiteral("已取消"));
    if (!sleepMs(20))
        return failHere(QStringLiteral("已取消"));
    return true;
}

void OtaWorker::runCanUpgrade()
{
    resetSession();
    m_canRxBuf.clear();

    // ── 0. 固件预检（纯本地，先于进入 BL，避免固件不合法时把设备留在 Bootloader）──
    QFile fwFile(m_cfg.firmwarePath);
    if (!fwFile.open(QIODevice::ReadOnly)) {
        fail(QStringLiteral("无法打开固件文件：%1").arg(m_cfg.firmwarePath));
        return;
    }
    const QByteArray fw = fwFile.readAll();
    fwFile.close();

    const QString fileName = QFileInfo(m_cfg.firmwarePath).fileName();
    if (!fileName.endsWith(QStringLiteral(".firmware"), Qt::CaseInsensitive))
        emit logMessage(QStringLiteral("提示：固件扩展名不是 .firmware（继续执行）"));

    const uint32_t expectCrc = OtaProtocol::extractCrcFromFileName(fileName);
    if (expectCrc == 0) {
        if (!m_cfg.allowNoNameCrc) {
            fail(QStringLiteral("固件文件名缺少 #CRC<CRC32> 标识，无法做升级后校验"));
            return;
        }
        emit logMessage(QStringLiteral("[提示] 固件文件名未带 #CRC，本次升级将跳过 CRC32 校验"));
    }
    if (fw.size() <= 0 || fw.size() % 4 != 0) {
        fail(QStringLiteral("固件大小 %1 非法（必须为 4 的倍数）").arg(fw.size()));
        return;
    }
    emit logMessage(QStringLiteral("固件：%1，大小 %2 字节，文件名 CRC=%3")
                        .arg(fileName).arg(fw.size()).arg(expectCrc));
    QString crcErr;
    const uint32_t localCrc = OtaProtocol::crc32File(m_cfg.firmwarePath, &crcErr);
    if (localCrc != 0) {
        emit logMessage(QStringLiteral("本地计算 CRC=%1%2")
                            .arg(localCrc)
                            .arg(localCrc == expectCrc ? QStringLiteral("（与文件名一致）")
                                                       : QStringLiteral("（⚠ 与文件名不一致！）")));
    } else if (!crcErr.isEmpty()) {
        emit logMessage(QStringLiteral("本地 CRC 计算失败：%1").arg(crcErr));
    }

    const bool isFd = (m_cfg.transport == Transport::CanFd);

    // ── 1. 连接链路 ──
    emit progress(0);
    emit logMessage(QStringLiteral("===== 开始 %1 OTA 升级 =====")
                        .arg(isFd ? QStringLiteral("CANFD") : QStringLiteral("CAN")));
    emit phaseChanged(Phase::Connecting, QStringLiteral("打开 CAN 通道..."));
    if (!openTransport(0) || !waitConnected(kConnectWaitMs) || !m_connected) {
        fail(QStringLiteral("连接失败：%1").arg(
                 m_transportError.isEmpty() ? QStringLiteral("超时") : m_transportError));
        return;
    }
    if (m_cfg.useExternalCan) {
        emit logMessage(QStringLiteral("%1 升级复用 CAN通讯页面已连接通道（txId=0x%2, rxId=0x%3）")
                            .arg(isFd ? QStringLiteral("CANFD") : QStringLiteral("CAN"))
                            .arg(m_cfg.canTxId, 0, 16).arg(m_cfg.canRxId, 0, 16));
    } else if (isFd) {
        emit logMessage(QStringLiteral("CANFD 通道已打开（channel=%1, bitrate=%2, txId=0x%3, rxId=0x%4）")
                            .arg(m_cfg.canChannel)
                            .arg(m_cfg.canFdBitrate.isEmpty()
                                     ? QString::fromLatin1(kDefaultCanFdBitrate)
                                     : m_cfg.canFdBitrate)
                            .arg(m_cfg.canTxId, 0, 16).arg(m_cfg.canRxId, 0, 16));
    } else {
        emit logMessage(QStringLiteral("CAN 通道已打开（channel=%1, bitrateCode=%2, txId=0x%3, rxId=0x%4）")
                            .arg(m_cfg.canChannel).arg(m_cfg.canBaudCode)
                            .arg(m_cfg.canTxId, 0, 16).arg(m_cfg.canRxId, 0, 16));
    }

    // ── A3 CANFD 多设备：广播扫描子节点后逐个升级 ──
    if (isFd && m_cfg.canFdScanNodes) {
        if (!canScanNodes()) {
            fail(m_cancel.load() ? QStringLiteral("已取消") : QStringLiteral("未扫描到 A3 子节点"));
            return;
        }
        const QList<qint16> nodes = m_canScanNodes;
        int failed = 0;
        for (int i = 0; i < nodes.size(); ++i) {
            if (m_cancel.load()) { fail(QStringLiteral("已取消")); return; }
            const qint16 nid = nodes.at(i);
            const quint32 otaId = quint32((int(OtaProtocol::kCanFdOtaIdBase) + int(nid)) & 0x7FF);
            m_cfg.canTxId = otaId;
            m_cfg.canRxId = otaId;
            m_cfg.canExtended = true;
            resetAckParser();
            m_canRxBuf.clear();

            emit logMessage(QStringLiteral("\n===== 开始升级节点[%1/%2] 子节点ID=%3 (0x%4) TX=0x%5 RX=0x%6 =====")
                                .arg(i + 1).arg(nodes.size()).arg(nid)
                                .arg(quint16(nid), 4, 16, QLatin1Char('0'))
                                .arg(otaId, 0, 16).arg(otaId, 0, 16));
            QString err;
            if (runCanUpgradeOnce(fw, expectCrc, &err)) {
                emit logMessage(QStringLiteral("节点ID=%1 升级成功").arg(nid));
            } else {
                ++failed;
                emit logMessage(QStringLiteral("节点ID=%1 升级失败：%2").arg(nid).arg(err));
                if (m_cancel.load()) { fail(QStringLiteral("已取消")); return; }
            }
        }
        emit logMessage(QStringLiteral("===== 全部节点升级结果：成功 %1 / 失败 %2 =====")
                            .arg(nodes.size() - failed).arg(failed));
        if (failed > 0) {
            fail(QStringLiteral("%1 个节点升级失败").arg(failed));
            return;
        }
        closeTransport();
        emit phaseChanged(Phase::Done, QStringLiteral("升级成功"));
        emit logMessage(QStringLiteral("===== ✓ 全部节点升级成功，对设备重新上电后即可正常使用 ====="));
        emit finished(true, QStringLiteral("升级成功"));
        return;
    }

    // ── 单设备升级 ──
    if (isFd)
        m_cfg.canExtended = true;   // CANFD OTA 手册：使用扩展帧
    QString err;
    if (!runCanUpgradeOnce(fw, expectCrc, &err)) {
        fail(err);
        return;
    }
    closeTransport();
    emit phaseChanged(Phase::Done, QStringLiteral("升级成功"));
    emit logMessage(QStringLiteral("===== ✓ 升级成功，对设备重新上电后即可正常使用 ====="));
    emit finished(true, QStringLiteral("升级成功"));
}

// ═══════════════════════════════════════════════════
//  入口
// ═══════════════════════════════════════════════════

void OtaWorker::start()
{
    m_cancel = false;
    resetAckParser();
    m_rawBuf.clear();
    m_lastRxMs = 0;

    emit progress(0);

    if (m_cfg.connectOnly) {
        runConnectTest();
        return;
    }
    if (m_cfg.versionOnly) {
        runReadVersionOnly();
        return;
    }
    if (m_cfg.transport == Transport::Can || m_cfg.transport == Transport::CanFd) {
        runCanUpgrade();
        return;
    }
    runSerialUpgrade();
}

void OtaWorker::cancel()
{
    m_cancel = true;
}
