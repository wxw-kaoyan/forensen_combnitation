#ifndef OTAWORKER_H
#define OTAWORKER_H

#include <QObject>
#include <QByteArray>
#include <QString>
#include <QList>
#include <atomic>
#include <functional>
#include "modules/ota/core/otaprotocol.h"

class SerialConnection;
class PcanConnection;

// ════════════════════════════════════════════════════════════════
//  OtaWorker — OTA 升级控制状态机（工作线程内运行）
//
//  两种链路：
//    · Serial：已实现。流程如下（不使用 AT+SETNO、不读版本）：
//        进 BL 指令 → 盲发停留指令覆盖软复位窗口 → 同步
//        → 擦除 → 64B/块烧写 → CRC 校验(不一致才整轮重试) → 重启。
//    · Can：已实现。协议帧与串口相同（55 AA / AA 55），通过 CAN 报文
//      （默认 ID 0x64，标准帧）按 8 字节/帧切片传输：
//        进 BL 固定帧 ×3 + 等 2s → 停留指令字符串 ×10（50ms）
//        → 同步 → 擦除（最多 3 次）→ 64B/块烧写（offset ACK 确认，重试 100）
//        → CRC 读回比对 → 重启 ×10；擦除/烧写/校验共用 3 轮重试。
//    · CanFd：已实现。按《CANFD OTA 升级手册》，协议帧经 CANFD 按 64 字节/帧
//      传输（扩展帧），停留指令为 GD32MCU_FORSENSE、时序更紧凑、烧写重试 10 次
//      且不重同步；支持 A3 广播扫描子节点（0x631/0x531）后按 0x202+node_id 逐个升级。
// ════════════════════════════════════════════════════════════════
class OtaWorker : public QObject
{
    Q_OBJECT
public:
    enum class Transport { Serial, Can, CanFd };
    enum class Phase {
        Idle, Connecting, Resetting, Handshaking, Erasing,
        Programming, Verifying, Rebooting, Done, Failed
    };
    Q_ENUM(Phase)

    struct Config {
        Transport transport = Transport::Serial;

        // ── 串口 ──
        QString port;
        int     appBaud  = 115200; // 串口波特率（由用户指定）
        bool    autoReset = true;  // true=发进BL指令自动进 BL；false=设备已手动进 BL

        // ── 固件 ──
        QString firmwarePath;
        // 固件名可不带 #CRC（true=允许，此时跳过 CRC32 校验）
        bool    allowNoNameCrc = true;

        // ── CAN / CANFD ──
        int      canChannel  = 0;       // PcanConnection::availableChannels() 的 handle
        int      canBaudCode = 0;       // PcanConnection::availableBaudrates() 的 code
        uint32_t canTxId     = 0x64;    // 下发报文 CAN ID（CANFD 默认 0x202 扩展帧）
        uint32_t canRxId     = 0x64;    // 上收报文 CAN ID
        bool     canExtended = false;   // 是否扩展帧（CANFD 默认 true）
        QString  canFdBitrate;          // CANFD bitrate 字符串（空=默认 1M/5M）
        bool     canFdScanNodes = false;// CANFD：先扫描 A3 子节点再逐个升级

        // 只读取版本，不擦写（UI「读取版本」按钮用；仅串口链路）
        bool    versionOnly = false;
        // 只测试串口连接（UI「连接」按钮用）：打开串口、等设备数据，不升级、不发指令
        bool    connectOnly = false;
        // 串口链路复用宿主（串口助手）已建立的串口连接：不自行打开/关闭串口，
        // 收发数据与切换波特率都通过 serialTxRequested / serialBaudRequested 交给宿主执行
        bool    useExternalSerial = false;
        // CAN/CANFD 链路复用宿主（CAN通讯页面）已打开的 PCAN 通道：
        // 发送通过 canTxRequested 交给宿主，接收帧由宿主转发到 onCanFrame()
        bool    useExternalCan = false;
    };

    explicit OtaWorker(QObject *parent = nullptr);
    ~OtaWorker() override;

    void setConfig(const Config &cfg) { m_cfg = cfg; }

public slots:
    void start();   // worker 线程入口
    void cancel();
    // 外部串口（useExternalSerial）收到宿主转发来的原始数据时调用
    void onTransportData(const QByteArray &data);
    // 外部 CAN（useExternalCan）收到宿主转发来的帧时调用
    void onCanFrame(quint32 id, const QByteArray &data, quint8 msgType, quint64 timestampUs);

signals:
    void phaseChanged(OtaWorker::Phase phase, const QString &text);
    void progress(int percent);
    void logMessage(const QString &msg);
    void versionRead(const QString &raw);   // 设备版本应答原文（不做解析）
    void finished(bool success, const QString &summary);
    // 外部串口模式：请宿主发送一帧数据 / 把串口切到指定波特率
    void serialTxRequested(const QByteArray &data);
    void serialBaudRequested(int baud);
    // 外部 CAN 模式：请宿主发送一帧 CAN/CANFD 数据
    void canTxRequested(quint32 id, const QByteArray &data, bool extended);

private slots:
    void onTransportConnected();
    void onTransportError(const QString &msg);

private:
    // ── 传输层 ──
    bool openTransport(int baud);
    void closeTransport();
    void tx(const QByteArray &frame);
    bool waitConnected(int timeoutMs);
    bool setBaud(int baud);

    // ── 通用工具 ──
    void resetSession();                  // 每次任务开始前统一复位会话状态
    void fail(const QString &reason);
    bool waitEvent(int timeoutMs, const std::function<bool()> &cond);
    bool sleepMs(int ms);
    int  readQuiet(int timeoutMs, int quietMs);   // 收原始字节直到串口静默 quietMs
    bool sendText(const char *text);              // 发 AT / 文本指令（裸字符串）

    // ── ACK 接收（AA 55 状态机，移植自参考 imu_rx）──
    void resetAckParser();
    void feedRxByte(uint8_t b);
    void clearAcks() { m_ackOk = m_gotCrcAck = m_gotOffsetAck = false; }

    // ── 串口：版本读取（仅 UI「读取版本」按钮用）──
    bool readVersionInternal(int windowMs, QString *out);

    // ── 串口：升级流程 ──
    bool doSync(int timeoutMs);
    bool getSyncAck(int timeoutMs);
    bool enterBootloader();                  // 进 BL：发指令 → 停留指令窗口 → 同步
    bool eraseChip();
    bool programFirmware(const QByteArray &fw);
    bool sendBlockWithRetry(const QByteArray &frame, uint32_t offset);

    enum class CrcCheck { Ok, Mismatch, NoAck };
    CrcCheck verifyCrc(uint32_t expectCrc);
    void rebootDevice();

    void runSerialUpgrade();
    void runReadVersionOnly();
    void runConnectTest();
    void runCanUpgrade();

    // ── CAN / CANFD 升级流程（原极 CAN/CANFD OTA）──
    bool canEnterBoot();
    bool canSyncBoot();
    bool canErase();
    bool canProgram(const QByteArray &fw);
    CrcCheck canVerifyCrc(uint32_t expectCrc);
    bool canReboot();
    void canSend(const QByteArray &payload);
    void canSendRaw(quint32 id, const QByteArray &data, bool extended);
    void canSendStayString();                 // 裸字符串（CAN=HC32 / CANFD=GD32）
    bool canScanNodes();                      // CANFD A3 广播扫描子节点
    bool runCanUpgradeOnce(const QByteArray &fw, uint32_t expectCrc, QString *errMsg);

    // ── 成员 ──
    Config   m_cfg;
    SerialConnection *m_serial = nullptr;
    PcanConnection   *m_can    = nullptr;
    std::atomic<bool> m_cancel{false};
    bool     m_connected = false;
    QString  m_transportError;

    // 波特率 / 通道状态
    int      m_appBaud = OtaProtocol::kBootBaud;  // 用户指定的串口波特率
    QString  m_versionBuf;

    // 原始接收缓冲（AT 应答 / 静默判定）；同时喂给 ACK 状态机
    QByteArray m_rawBuf;
    qint64     m_lastRxMs = 0;

    // ACK 状态机
    enum RxState { WaitSync1, WaitSync2, WaitId1, WaitId2,
                   WaitLen1, WaitLen2, Payload,
                   WaitCrc1, WaitCrc2, WaitCrc3, WaitCrc4 };
    RxState   m_rxState = WaitSync1;
    uint16_t  m_rxId = 0, m_rxLen = 0;
    uint8_t   m_rxIdTmp = 0, m_rxLenTmp = 0;
    QByteArray m_rxPayload;
    int       m_rxCount = 0;
    uint8_t   m_rxCrcTmp[4] = {};
    uint32_t  m_rxCrcAccum = 1;

    // 最近 ACK
    bool     m_ackOk = false;       // 收到 0x0064 且 command==0x10
    bool     m_gotCrcAck = false;
    uint32_t m_crcAck = 0;          // 0x753C result
    bool     m_gotOffsetAck = false;
    uint32_t m_offsetAck = 0;       // 0x753D result

    // CAN 收帧拼接缓冲（用于检测 Bootloader 主动上报的字符串/排查）
    QByteArray m_canRxBuf;

    // CANFD A3 节点扫描状态
    bool          m_canScanMode = false;
    QList<qint16> m_canScanNodes;
};

#endif // OTAWORKER_H
