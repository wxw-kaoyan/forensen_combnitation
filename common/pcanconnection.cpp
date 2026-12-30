#include "pcanconnection.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QLibrary>
#include <QTimer>
#include <cstring>

// ════════════════════════════════════════════════════════════════
//  PCAN-Basic 4.x 常量与结构（依 PEAK 官方 PCANBasic.h，节选所需部分）
//  导出函数通过 QLibrary 运行时解析，避免依赖 MSVC 格式的导入库
// ════════════════════════════════════════════════════════════════
namespace {

// 消息类型标志（TPCANMsg.MSGTYPE）
constexpr quint8 PCAN_MESSAGE_RTR      = 0x01;
constexpr quint8 PCAN_MESSAGE_EXTENDED = 0x02;
constexpr quint8 PCAN_MESSAGE_FD       = 0x04;
constexpr quint8 PCAN_MESSAGE_BRS      = 0x08;

// 状态码（TPCANStatus，DWORD）
constexpr quint32 PCAN_ERROR_OK          = 0x00000;
constexpr quint32 PCAN_ERROR_XMTFULL     = 0x00001;
constexpr quint32 PCAN_ERROR_OVERRUN     = 0x00002;
constexpr quint32 PCAN_ERROR_BUSLIGHT    = 0x00004;
constexpr quint32 PCAN_ERROR_BUSHEAVY    = 0x00008;
constexpr quint32 PCAN_ERROR_BUSWARNING  = 0x00010;
constexpr quint32 PCAN_ERROR_QRCVEMPTY   = 0x00020;
constexpr quint32 PCAN_ERROR_QOVERRUN    = 0x00040;
constexpr quint32 PCAN_ERROR_NODRIVER    = 0x00200;
constexpr quint32 PCAN_ERROR_HWINUSE     = 0x00400;
constexpr quint32 PCAN_ERROR_ILLHANDLE   = 0x02000;
constexpr quint32 PCAN_ERROR_ILLPARAMVAL = 0x04000;
constexpr quint32 PCAN_ERROR_NOVENDOR    = 0x08000;
constexpr quint32 PCAN_ERROR_INITIALIZE  = 0x100000;

constexpr quint32 kBusErrMask = PCAN_ERROR_BUSLIGHT | PCAN_ERROR_BUSHEAVY
                              | PCAN_ERROR_BUSWARNING;

// 通道条件查询（CAN_GetValue）
constexpr quint32 PCAN_CHANNEL_CONDITION   = 0x0D;  // 返回值：0=不存在 1=可用 2=被占用(3=二者)
constexpr quint32 PCAN_HARDWARE_NAME       = 0x0E;  // char[32]，硬件型号名
constexpr quint32 PCAN_CHANNEL_UNAVAILABLE = 0x00;
constexpr quint32 PCAN_CHANNEL_OCCUPIED    = 0x02;

// 波特率代码（BTR0BTR1）
struct BaudEntry { quint16 code; const char *name; };
constexpr BaudEntry kBaudTable[] = {
    {0x0014, "1 Mbit/s"},
    {0x0016, "800 kbit/s"},
    {0x001C, "500 kbit/s"},
    {0x011C, "250 kbit/s"},
    {0x031C, "125 kbit/s"},
    {0x432F, "100 kbit/s"},
    {0x472F, "50 kbit/s"},
    {0x532F, "20 kbit/s"},
    {0x672F, "10 kbit/s"},
    {0x7F7F, "5 kbit/s"},
};

// 消息结构（自然对齐，与官方头文件布局一致）
struct PcanMsg {
    quint32 id;
    quint8  msgType;
    quint8  len;
    quint8  data[8];
};
// CANFD 消息结构（TPCANMsgFD：ID + MSGTYPE + DLC + DATA[64]）
struct PcanMsgFd {
    quint32 id;
    quint8  msgType;
    quint8  dlc;
    quint8  data[64];
};
// 时间戳结构（毫秒 + 溢出计数 + 微秒部分）
struct PcanTimestamp {
    quint32 millis;
    quint16 millisOverflow;
    quint16 micros;
};
static_assert(sizeof(PcanMsg) == 16, "TPCANMsg 布局与官方头文件不一致");
static_assert(sizeof(PcanMsgFd) == 72, "TPCANMsgFD 布局与官方头文件不一致");
static_assert(sizeof(PcanTimestamp) == 8, "TPCANTimestamp 布局与官方头文件不一致");

// CANFD 波特率预设（f_clock=80MHz，按 PCAN-USB FD 实测可用组合）
struct FdBaudEntry { const char *bitrate; const char *name; };
constexpr FdBaudEntry kFdBaudTable[] = {
    {"f_clock=80000000,nom_brp=10,nom_tseg1=5,nom_tseg2=2,nom_sjw=1,data_brp=2,data_tseg1=5,data_tseg2=2,data_sjw=1",
     "1 Mbit/s / 5 Mbit/s"},
    {"f_clock=80000000,nom_brp=10,nom_tseg1=5,nom_tseg2=2,nom_sjw=1,data_brp=5,data_tseg1=5,data_tseg2=2,data_sjw=1",
     "1 Mbit/s / 2 Mbit/s"},
    {"f_clock=80000000,nom_brp=20,nom_tseg1=5,nom_tseg2=2,nom_sjw=1,data_brp=2,data_tseg1=5,data_tseg2=2,data_sjw=1",
     "500 kbit/s / 5 Mbit/s"},
    {"f_clock=80000000,nom_brp=20,nom_tseg1=5,nom_tseg2=2,nom_sjw=1,data_brp=5,data_tseg1=5,data_tseg2=2,data_sjw=1",
     "500 kbit/s / 2 Mbit/s"},
};

// CANFD DLC 码 ↔ 字节长度映射
int dlcToLen(quint8 dlc)
{
    static const quint8 kLen[16] = {0,1,2,3,4,5,6,7,8,12,16,20,24,32,48,64};
    return kLen[dlc & 0x0F];
}

quint8 lenToDlc(int len)
{
    if (len <= 8)  return quint8(len);
    if (len <= 12) return 9;
    if (len <= 16) return 10;
    if (len <= 20) return 11;
    if (len <= 24) return 12;
    if (len <= 32) return 13;
    if (len <= 48) return 14;
    return 15;   // ≤64
}

// 导出函数指针（x64 下 __stdcall 等价默认约定；x86 下 PCANBasic.dll 为 stdcall）
using CanInitializeFn   = quint32 (__stdcall *)(quint8 channel, quint16 btr0btr1,
                                                quint8 hwType, quint32 ioPort,
                                                quint16 interrupt);
using CanInitializeFdFn = quint32 (__stdcall *)(quint8 channel, const char *bitrate);
using CanUninitializeFn = quint32 (__stdcall *)(quint8 channel);
using CanReadFn         = quint32 (__stdcall *)(quint8 channel, PcanMsg *msg,
                                                PcanTimestamp *ts);
using CanWriteFn        = quint32 (__stdcall *)(quint8 channel, const PcanMsg *msg);
using CanReadFdFn       = quint32 (__stdcall *)(quint8 channel, PcanMsgFd *msg,
                                                quint64 *tsUs);
using CanWriteFdFn      = quint32 (__stdcall *)(quint8 channel, const PcanMsgFd *msg);
using CanGetStatusFn    = quint32 (__stdcall *)(quint8 channel);
using CanGetValueFn     = quint32 (__stdcall *)(quint8 channel, quint32 parameter,
                                                void *buffer, quint32 bufferLength);
using CanGetErrorTextFn = quint32 (__stdcall *)(quint32 status, quint16 lang,
                                                char *buffer);

// DLL 导出为进程全局：解析结果进程级共享一份
struct Api
{
    bool              ok        = false;
    bool              fdOk      = false;
    CanInitializeFn   initialize   = nullptr;
    CanInitializeFdFn initializeFd = nullptr;
    CanUninitializeFn uninitialize = nullptr;
    CanReadFn         read         = nullptr;
    CanWriteFn        write        = nullptr;
    CanReadFdFn       readFd       = nullptr;
    CanWriteFdFn      writeFd      = nullptr;
    CanGetStatusFn    getStatus    = nullptr;
    CanGetValueFn     getValue     = nullptr;
    CanGetErrorTextFn errorText    = nullptr;
};

Api g_api;

QString baudName(quint16 code)
{
    for (const BaudEntry &b : kBaudTable) {
        if (b.code == code)
            return QString::fromLatin1(b.name);
    }
    return QStringLiteral("0x%1").arg(code, 0, 16);
}

QString channelHexName(quint8 handle)
{
    return QStringLiteral("0x%1").arg(handle, 2, 16, QChar('0')).toUpper();
}

} // namespace

// ════════════════════════════════════════════════════════════════
//  静态信息接口
// ════════════════════════════════════════════════════════════════
bool PcanConnection::loadApi()
{
    if (g_api.ok)
        return true;

    QLibrary lib(QStringLiteral("PCANBasic"));
    if (!lib.load())
        return false;

    g_api.initialize   = reinterpret_cast<CanInitializeFn>(lib.resolve("CAN_Initialize"));
    g_api.initializeFd = reinterpret_cast<CanInitializeFdFn>(lib.resolve("CAN_InitializeFD"));
    g_api.uninitialize = reinterpret_cast<CanUninitializeFn>(lib.resolve("CAN_Uninitialize"));
    g_api.read         = reinterpret_cast<CanReadFn>(lib.resolve("CAN_Read"));
    g_api.write        = reinterpret_cast<CanWriteFn>(lib.resolve("CAN_Write"));
    g_api.readFd       = reinterpret_cast<CanReadFdFn>(lib.resolve("CAN_ReadFD"));
    g_api.writeFd      = reinterpret_cast<CanWriteFdFn>(lib.resolve("CAN_WriteFD"));
    g_api.getStatus    = reinterpret_cast<CanGetStatusFn>(lib.resolve("CAN_GetStatus"));
    g_api.getValue     = reinterpret_cast<CanGetValueFn>(lib.resolve("CAN_GetValue"));
    g_api.errorText    = reinterpret_cast<CanGetErrorTextFn>(lib.resolve("CAN_GetErrorText"));
    g_api.ok = g_api.initialize && g_api.uninitialize && g_api.read && g_api.write;
    g_api.fdOk = g_api.ok && g_api.initializeFd && g_api.readFd && g_api.writeFd;
    return g_api.ok;
}

bool PcanConnection::isDriverAvailable()
{
    return loadApi();
}

bool PcanConnection::isFdSupported()
{
    return loadApi() && g_api.fdOk;
}

QList<PcanConnection::FdBaudInfo> PcanConnection::availableFdBaudrates()
{
    QList<FdBaudInfo> list;
    for (const FdBaudEntry &b : kFdBaudTable)
        list.append({ QString::fromLatin1(b.bitrate), QString::fromLatin1(b.name) });
    return list;
}

QList<PcanConnection::ChannelInfo> PcanConnection::availableChannels()
{
    // 真实探测：对每个候选句柄查询 PCAN_CHANNEL_CONDITION，
    // 只有驱动确认存在的通道才返回（不再无脑列 64 个假通道）。
    QList<ChannelInfo> list;
    if (!loadApi() || !g_api.getValue)
        return list;

    const struct { quint8 base; int count; const char *family; } families[] = {
        {0x51, 16, "USB"},
        {0x41, 16, "PCI"},
        {0xC1, 16, "PCC"},
        {0xE1, 16, "LAN"},
    };
    for (const auto &f : families) {
        for (int i = 0; i < f.count; ++i) {
            const quint8 handle = quint8(f.base + i);

            quint32 cond = PCAN_CHANNEL_UNAVAILABLE;
            const quint32 st = g_api.getValue(handle, PCAN_CHANNEL_CONDITION,
                                              &cond, sizeof(cond));
            if (st != PCAN_ERROR_OK || cond == PCAN_CHANNEL_UNAVAILABLE)
                continue;   // 该句柄没有对应硬件

            // 硬件型号名（如 "PCAN-USB"），取不到就回退到 USB1 这类通用名
            char hw[64] = {};
            QString name;
            if (g_api.getValue(handle, PCAN_HARDWARE_NAME, hw, sizeof(hw)) == PCAN_ERROR_OK)
                name = QString::fromLatin1(hw).trimmed();
            if (name.isEmpty())
                name = QStringLiteral("%1%2").arg(QString::fromLatin1(f.family)).arg(i + 1);

            name += QStringLiteral(" (%1)").arg(channelHexName(handle));
            if (cond & PCAN_CHANNEL_OCCUPIED)
                name += QStringLiteral(" [占用]");

            list.append({ handle, name });
        }
    }
    return list;
}

QList<PcanConnection::BaudInfo> PcanConnection::availableBaudrates()
{
    QList<BaudInfo> list;
    for (const BaudEntry &b : kBaudTable)
        list.append({ b.code, QString::fromLatin1(b.name) });
    return list;
}

QString PcanConnection::statusText(quint32 status)
{
    switch (status) {
        case PCAN_ERROR_OK:          return QStringLiteral("成功");
        case PCAN_ERROR_XMTFULL:     return QStringLiteral("发送缓冲已满");
        case PCAN_ERROR_OVERRUN:     return QStringLiteral("接收缓冲溢出");
        case PCAN_ERROR_BUSLIGHT:    return QStringLiteral("总线错误（错误计数达被动上限）");
        case PCAN_ERROR_BUSHEAVY:    return QStringLiteral("总线错误（总线关闭倾向）");
        case PCAN_ERROR_BUSWARNING:  return QStringLiteral("总线警告（错误计数超警戒值）");
        case PCAN_ERROR_QRCVEMPTY:   return QStringLiteral("接收队列为空");
        case PCAN_ERROR_QOVERRUN:    return QStringLiteral("接收队列溢出");
        case PCAN_ERROR_NODRIVER:    return QStringLiteral("未安装 PCAN 驱动");
        case PCAN_ERROR_HWINUSE:     return QStringLiteral("通道已被其他程序占用");
        case PCAN_ERROR_ILLHANDLE:   return QStringLiteral("非法通道句柄");
        case PCAN_ERROR_ILLPARAMVAL: return QStringLiteral("非法参数值");
        case PCAN_ERROR_NOVENDOR:    return QStringLiteral("未检测到 PCAN 硬件");
        case PCAN_ERROR_INITIALIZE:  return QStringLiteral("通道已初始化");
        default: break;
    }
    // 未知/组合码 → 交给 DLL 自带的 CAN_GetErrorText（0x09 = 英语）
    char buf[256] = {};
    if (g_api.ok && g_api.errorText &&
        g_api.errorText(status, 0x09, buf) == PCAN_ERROR_OK && buf[0]) {
        return QStringLiteral("%1 (0x%2)").arg(QString::fromLatin1(buf))
                                          .arg(status, 0, 16);
    }
    return QStringLiteral("未知错误 (0x%1)").arg(status, 0, 16);
}

// ════════════════════════════════════════════════════════════════
//  实例生命周期
// ════════════════════════════════════════════════════════════════
PcanConnection::PcanConnection(QObject *parent)
    : QObject(parent)
{
    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(10);   // 接收轮询周期
    connect(m_pollTimer, &QTimer::timeout, this, &PcanConnection::onPollTimer);
}

PcanConnection::~PcanConnection()
{
    cleanup();
}

void PcanConnection::cleanup()
{
    if (m_pollTimer)
        m_pollTimer->stop();
    if (m_connected && g_api.ok)
        g_api.uninitialize(m_channel);
    m_connected = false;
    m_fdMode = false;
}

// ════════════════════════════════════════════════════════════════
//  连接 / 断开 / 收发
// ════════════════════════════════════════════════════════════════
void PcanConnection::connectToChannel(int channelHandle, int baudCode)
{
    if (m_connected) {
        emit logMessage(QStringLiteral("PCAN 已连接（通道 %1），请先断开")
                            .arg(channelHexName(m_channel)));
        return;
    }
    if (!loadApi()) {
        emit errorOccurred(QStringLiteral("无法加载 PCANBasic.dll，请确认已安装 PEAK PCAN 驱动"));
        return;
    }

    m_fdMode = false;
    m_channel = quint8(channelHandle);
    // 后三个参数仅供非即插即用硬件（ISA）使用，即插即用通道传 0
    const quint32 st = g_api.initialize(m_channel, quint16(baudCode), 0, 0, 0);
    if (st != PCAN_ERROR_OK) {
        emit errorOccurred(QStringLiteral("PCAN 初始化失败（通道 %1）：%2")
                               .arg(channelHexName(m_channel)).arg(statusText(st)));
        return;
    }

    m_connected    = true;
    m_lastBusState = 0;
    m_pollTimer->start();
    emit logMessage(QStringLiteral("PCAN 已连接（通道 %1，波特率 %2）")
                        .arg(channelHexName(m_channel)).arg(baudName(quint16(baudCode))));
    emit connected();
}

void PcanConnection::connectToChannelFd(int channelHandle, const QString &bitrate)
{
    if (m_connected) {
        emit logMessage(QStringLiteral("PCAN 已连接（通道 %1），请先断开")
                            .arg(channelHexName(m_channel)));
        return;
    }
    if (!loadApi()) {
        emit errorOccurred(QStringLiteral("无法加载 PCANBasic.dll，请确认已安装 PEAK PCAN 驱动"));
        return;
    }
    if (!g_api.fdOk) {
        emit errorOccurred(QStringLiteral("当前 PCANBasic.dll 不支持 CANFD（缺少 CAN_InitializeFD 等接口）"));
        return;
    }

    m_fdMode = true;
    m_channel = quint8(channelHandle);
    const QByteArray br = bitrate.toLatin1();
    const quint32 st = g_api.initializeFd(m_channel, br.constData());
    if (st != PCAN_ERROR_OK) {
        m_fdMode = false;
        emit errorOccurred(QStringLiteral("PCAN FD 初始化失败（通道 %1）：%2")
                               .arg(channelHexName(m_channel)).arg(statusText(st)));
        return;
    }

    m_connected    = true;
    m_lastBusState = 0;
    m_pollTimer->start();

    QString brName = bitrate;
    for (const FdBaudEntry &b : kFdBaudTable) {
        if (bitrate == QString::fromLatin1(b.bitrate)) {
            brName = QString::fromLatin1(b.name);
            break;
        }
    }
    emit logMessage(QStringLiteral("PCAN FD 已连接（通道 %1，速率 %2）")
                        .arg(channelHexName(m_channel)).arg(brName));
    emit connected();
}

void PcanConnection::disconnectFromChannel()
{
    if (!m_connected)
        return;
    m_pollTimer->stop();
    m_connected = false;
    if (g_api.ok)
        g_api.uninitialize(m_channel);
    emit logMessage(QStringLiteral("PCAN 已断开（通道 %1）").arg(channelHexName(m_channel)));
    emit disconnected();
    m_fdMode = false;
}

void PcanConnection::send(quint32 id, const QByteArray &data, bool extended)
{
    if (!m_connected) {
        emit logMessage(QStringLiteral("PCAN 未连接，发送被忽略"));
        return;
    }

    if (m_fdMode) {
        if (!g_api.fdOk) {
            emit errorOccurred(QStringLiteral("当前 PCANBasic.dll 不支持 CANFD"));
            return;
        }
        if (data.size() > 64) {
            emit errorOccurred(QStringLiteral("CANFD 数据长度超限（≤64 字节，当前 %1）").arg(data.size()));
            return;
        }
        PcanMsgFd msg{};
        msg.id      = id;
        msg.msgType = quint8(PCAN_MESSAGE_FD | PCAN_MESSAGE_BRS
                             | (extended ? PCAN_MESSAGE_EXTENDED : 0));
        msg.dlc     = lenToDlc(data.size());
        if (!data.isEmpty())
            std::memcpy(msg.data, data.constData(), size_t(data.size()));
        const quint32 st = g_api.writeFd(m_channel, &msg);
        if (st != PCAN_ERROR_OK)
            emit errorOccurred(QStringLiteral("PCAN FD 发送失败：%1").arg(statusText(st)));
        return;
    }

    if (data.size() > 8) {
        emit errorOccurred(QStringLiteral("CAN 数据长度超限（≤8 字节，当前 %1）").arg(data.size()));
        return;
    }

    PcanMsg msg;
    msg.id      = id;
    msg.msgType = extended ? PCAN_MESSAGE_EXTENDED : quint8(0);
    msg.len     = quint8(data.size());
    if (!data.isEmpty())
        std::memcpy(msg.data, data.constData(), size_t(data.size()));

    const quint32 st = g_api.write(m_channel, &msg);
    if (st != PCAN_ERROR_OK)
        emit errorOccurred(QStringLiteral("PCAN 发送失败：%1").arg(statusText(st)));
}

void PcanConnection::onPollTimer()
{
    // 自适应排空：队列空立即退出；持续高负载时最多占用 5 ms（且单次不超过 4096 帧）
    // 即让出工作线程，避免同线程的发送/定时器事件被饿死（OTA 与 CAN 面板共用本类）。
    // 不使用固定"每次 128 帧"上限：Windows 定时器实际约 15.6ms 一响，固定 128 帧
    // 相当于 ~8.2k 帧/s 的天花板，1 Mbit/s 满负载或 CANFD 下驱动队列会积压溢出丢帧。
    constexpr int    kMaxFramesPerTick = 4096;
    constexpr qint64 kMaxDrainMs       = 5;
    constexpr int    kMaxErrorLoop     = 32;   // 连续非空状态上限，防异常状态空转

    QElapsedTimer elapsed;
    elapsed.start();
    int frames    = 0;
    int errorLoop = 0;

    while (frames < kMaxFramesPerTick
           && (frames == 0 || elapsed.elapsed() < kMaxDrainMs)) {
        quint32  st      = PCAN_ERROR_OK;
        quint32  id      = 0;
        quint8   msgType = 0;
        QByteArray data;
        quint64  tsUs    = 0;

        if (m_fdMode) {
            PcanMsgFd msg{};
            quint64 ts = 0;
            st = g_api.readFd(m_channel, &msg, &ts);
            if (st == PCAN_ERROR_OK) {
                id      = msg.id;
                msgType = msg.msgType;
                data    = QByteArray(reinterpret_cast<const char *>(msg.data),
                                     dlcToLen(msg.dlc));
                tsUs    = ts;
            }
        } else {
            PcanMsg        msg;
            PcanTimestamp  ts;
            st = g_api.read(m_channel, &msg, &ts);
            if (st == PCAN_ERROR_OK) {
                id      = msg.id;
                msgType = msg.msgType;
                data    = QByteArray(reinterpret_cast<const char *>(msg.data), msg.len);
                // 毫秒计数器回绕次数 × 2^32 还原绝对毫秒，再并入微秒部分
                const quint64 totalMs = quint64(ts.millis)
                                      + (quint64(1) << 32) * ts.millisOverflow;
                tsUs    = totalMs * 1000 + ts.micros;
            }
        }

        if (st == PCAN_ERROR_OK) {
            ++frames;
            errorLoop = 0;
            emit frameReceived(id, data, msgType, tsUs);
            continue;
        }
        if (st == PCAN_ERROR_QRCVEMPTY)
            break;

        if (st & kBusErrMask) {
            // 总线状态类错误只在状态变化时提示一次
            const int newState = (st & PCAN_ERROR_BUSHEAVY)   ? 3
                               : (st & PCAN_ERROR_BUSLIGHT)   ? 2
                               : 1;
            if (newState != m_lastBusState) {
                m_lastBusState = newState;
                emit logMessage(QStringLiteral("PCAN 总线状态：%1").arg(statusText(st)));
            }
            break;
        }
        if (st & (PCAN_ERROR_OVERRUN | PCAN_ERROR_QOVERRUN)) {
            // 驱动只报溢出事件、不给丢失帧数：累计次数并提示，继续把队列里剩余帧排空
            ++m_overrunCount;
            emit logMessage(QStringLiteral("PCAN 接收溢出（第 %1 次）：%2，期间可能有帧丢失")
                                .arg(m_overrunCount).arg(statusText(st)));
            if (++errorLoop > kMaxErrorLoop)
                break;
            continue;
        }
        // 其余（未连接/非法句柄等）视为致命：上报并断开
        emit errorOccurred(QStringLiteral("PCAN 读取失败：%1").arg(statusText(st)));
        disconnectFromChannel();
        break;
    }
}
