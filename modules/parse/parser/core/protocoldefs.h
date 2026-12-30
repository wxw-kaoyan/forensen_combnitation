#ifndef PROTOCOLDEFS_H
#define PROTOCOLDEFS_H

#include <cstdint>
#include <QString>
#include <QStringList>

// ════════════════════════════════════════════════════════════════
//  protocoldefs.h — 解析层公共数据模型（只定义、无实现）
//  阅读顺序：
//    1) ProtocolID 枚举
//    2) 帧头 / 长度 / CRC 常量
//    3) 各协议 payload 结构体（AA55 → 调试流 → CAN → 串口定长 → 诺瓦泰）
//    4) ParsedFrame（按 ProtocolID 复用同一 union）
//    5) RTCM 3.x 帧定义
//    6) 内联辅助：resolveProtocolID / protocolName / 状态字翻译
//  文档：modules/parse/架构说明.md §4.1
// ════════════════════════════════════════════════════════════════

// ── 帧 ID 枚举 ──
enum class ProtocolID : uint16_t {
    AHRS_Basic       = 0x0002,  // AHRS 基本模式 (payload 44B)
    AHRS_Extended    = 0x0022,  // AHRS 扩展模式 (payload 49B)
    Quaternion       = 0x0023,  // 四元数模式     (payload 53B)
    AG_Data          = 0x0156,  // AG 数据        (payload 50B)
    FusionResult     = 0x0166,  // 组合导航坐标系融合结果 (payload 94B)
    Nav_Append       = 0x0167,  // 组合导航附加数据 NAV_APPEND (每帧 151B, payload 141B, 校验 147~150)
    TiltMeasure      = 0x8166,  // 倾斜测量      (payload 105B, 内部区分值, 线协议同0x0166)
    Laser            = 0x0146,  // 激光协议      (payload 76B)
    NanfangLaser     = 0x0140,  // 南方激光      (payload 73B, 累加和校验)
    ZhdLaser         = 0x0446,  // 中海达激光    (payload 82B, 累加和校验)
    Attitude         = 0x0168,  // 姿态协议      (payload 36B)
    Quat614P         = 0x0199,  // 614P-pro/INSPOSE 四元数 (总帧长56B, payload 46B, 累加和校验, 四元数存储序[x,y,z,w])
    Laser_Calib      = 0x0200,  // 激光标定      (payload 377B, 累加和校验)
    // ── DEBUG 调试数据流 (FORSENSE 619, 0x51~0x56) ──
    Debug_IMU        = 0x0051,  // 组合导航+IMU原始 (payload 86B)
    Debug_GPS        = 0x0052,  // GNSS/RTK 定位    (payload 59B)
    Debug_DRTK       = 0x0053,  // 双天线 RTK       (payload 24B)
    Debug_OD         = 0x0054,  // 轮速/里程计      (payload 15B)
    Debug_KF         = 0x0055,  // 卡尔曼滤波调试量 (payload 172B)
    Debug_Param      = 0x0056,  // 固定参数         (payload 140B)
    // ── 614E-B 调试数据流 (0x0101/0x0111/0x0131) ──
    Eb614_IMU        = 0x0101,  // 614E-B IMU原始数据   (payload 51B)
    Eb614_GPS        = 0x0111,  // 614E-B GNSS定位      (payload 71B)
    Eb614_KF         = 0x0131,  // 614E-B KF在线调试量  (payload 208B)
    // ── FS982U 调试数据流（与 614E-B 共用 0x0101/0x0111，其余为扩展帧）──
    Fs982u_DRTK      = 0x0112,  // 双天线航向      (payload 24B)
    Fs982u_KF        = 0x0151,  // KF 在线量       (payload 220B = online_bias[3] + 0x0131 的其余字段)
    Fs982u_Param     = 0x0160,  // 在线参数        (payload 256B, 64 个字段)
    Fs982u_Increment = 0x0106,  // 增量角/速度     (payload 28B)
    Rtcm_Rover       = 0x0188,  // RTCM 转发原始流 (payload 304B)
    Tdcp             = 0x8199,  // TDCP 调试量     (0x0199 且 payload 61B, 内部区分值)
    // ── 凯芯调试数据流 (0x0109~0x0114, 通过外部 Python 调用 decode_kaixin.mexw64 解析) ──
    Kaixin_Data      = 0x0109,  // 凯芯数据（综合解析，输出单一 CSV）
    Can_RTK          = 0xCD01,  // CAN RTK数据 (CAN ID=0x1CEBFF9A) 内部区分值
    // ── 联适 CAN 数据流 ──
    LsNav_Gps        = 0xCD02,  // 联适DEBUG数据流 0x1CFF9B9A 包4~11 (GNSS/导航 20Hz) 内部区分值
    LsNav_Imu        = 0xCD03,  // 联适DEBUG数据流 0x1CFF9B9A 包1~3  (IMU原始 100Hz) 内部区分值
    LsNav_Param      = 0xCD04,  // 联适DEBUG数据流 0x1CFF9B9A 包12~14(参数/版本) 内部区分值
    LsImuLog         = 0xCD05,  // 联适排查数据帧 0x1FFFFF9A (6包, 滤波器内部状态 1Hz)
    A3_Imu           = 0xCD06,  // A3 IMU 异常测试协议 (CANFD ID=0x272, 64B, 小端, 500Hz)
    Epson_Imu        = 0xCD07,  // 爱普生 IMU 串口协议 (固定38B帧: 同步2B+数据32B+累加和2B+帧尾2B)
    Ahrs_Aa5         = 0xCD08,  // AHRS 标准协议 (26B帧: AA A5+Index+9×int16+2校验+0D 0A)
    Tx_Att           = 0xCD09,  // 同星/原极 CAN 扩展帧 姿态  (0x19FFCCxx, deg*100)
    Tx_Gyro          = 0xCD0A,  // 同星/原极 CAN 扩展帧 陀螺  (0x19FFCDxx, deg/s*52.0127)
    Tx_Accel         = 0xCD0B,  // 同星/原极 CAN 扩展帧 加表  (0x19FFCExx, g*3276.8 + 状态位)
    Tx_Sec           = 0xCD0C,  // 同星/原极 CAN 扩展帧 周内秒+安装偏差角+速度方向 (0x19FFCE9B)
    Tx_Pos           = 0xCD0D,  // 同星/原极 CAN 扩展帧 经纬度 (0x19CCFFxx, deg/1e7, int32)
    Tx_Height        = 0xCD0E,  // 同星/原极 CAN 扩展帧 高程+周内秒 (0x19CCFF9B, /1000, int32)
    Tx_Vel           = 0xCD0F,  // 同星/原极 CAN 扩展帧 速度 (0x19FFD2xx, cm/s)
    Tx_Diag          = 0xCD14,  // 同星/原极 CAN 扩展帧 表16 通用数据流 (0x19D1FFxx, 4×uint16)
    // ── IM19 惯性模组串口协议（《IM19 使用手册》3.1）──
    //    统一帧头 'f''m''i' + 类型字符，帧尾 'e''d'，小端，累加和校验
    Im19_Mems        = 0xCD10,  // 'm' MEMS 原始数据 100Hz   (52B 帧, 校验 1~48 字节)
    Im19_Gnss        = 0xCD11,  // 'g' GNSS 原始数据 ~5Hz    (95B 帧, 校验 1~91 字节)
    Im19_Navi        = 0xCD12,  // 'n' NAVI 惯性定位结果     (100B 帧, 校验 1~96 字节)
    Im19_Nasc        = 0xCD13,  // '$GPFMI' 字符格式 NAVI    (NMEA 校验)
    // ── 诺瓦泰 NovAtel OEM 二进制 (AA 44 12 + MsgID) ──
    Novatel_BestPos  = 0xE042,  // BESTPOSB   最佳位置 (MsgID=42,  payload 72B)
    Novatel_PsrVel   = 0xE064,  // PSRVELB    伪距速度 (MsgID=100, payload 44B)
    Novatel_BestXYZ  = 0xE0F1,  // BESTXYZB   最佳 ECEF 位置/速度 (MsgID=241, payload 112B)
    // ── AimRT（MCAP）录包 — 非帧格式，通过外部 Python 脚本导出 IMU 数据 ──
    Aimrt_ImuBag     = 0xE100,  // AimRT 录包 IMU (MCAP，每话题一个 CSV)
    Unknown          = 0xFFFF,
};

// 联适 DEBUG 数据流 0x1CFF9B9A 的三个分组（按包号拆分）
inline bool isLsNavProtocol(ProtocolID pid) {
    uint16_t v = static_cast<uint16_t>(pid);
    return v >= 0xCD02 && v <= 0xCD04;
}

// DEBUG 调试数据流是否属于 0x51~0x56
inline bool isDebugProtocol(ProtocolID pid) {
    uint16_t v = static_cast<uint16_t>(pid);
    return v >= 0x0051 && v <= 0x0056;
}

// 614E-B / FS982U 调试数据流（共用 0x0101/0x0111，扩展帧 0x0112/0x0151/0x0160/0x0106）
inline bool isEb614Protocol(ProtocolID pid) {
    uint16_t v = static_cast<uint16_t>(pid);
    return v == 0x0101 || v == 0x0111 || v == 0x0131 ||
           v == 0x0112 || v == 0x0151 || v == 0x0160 || v == 0x0106;
}

// DEBUG 数据流（AG 0x51~0x56 + 614E-B/982U 调试 ID）
inline bool isDebugStreamProtocol(ProtocolID pid) {
    return isDebugProtocol(pid) || isEb614Protocol(pid);
}

// CAN 协议族（原极/菲曼 CAN 报文 + A3 CANFD）
inline bool isCanFamilyProtocol(ProtocolID pid) {
    uint16_t v = static_cast<uint16_t>(pid);
    return v == 0xCD01 || (v >= 0xCD02 && v <= 0xCD06) || (v >= 0xCD09 && v <= 0xCD0F);
}

// 凯芯数据流 0x0109~0x0114
inline bool isKaixinProtocol(ProtocolID pid) {
    uint16_t v = static_cast<uint16_t>(pid);
    return v >= 0x0109 && v <= 0x0114;
}

// AimRT（MCAP）录包 — 非帧格式，走外部 Python 脚本
inline bool isAimrtBagProtocol(ProtocolID pid) {
    return pid == ProtocolID::Aimrt_ImuBag;
}

// ════════════════════════════════════════════════════════════════
//  同星/原极 CAN 扩展帧 (《通讯协议》1.4 节 表9~表15)
//  29 位扩展帧 ID 拆解：前缀(19FF/19CC) | 数据组 | 设备地址
//  末字节为设备地址，手册写 9A/9B，实测设备为 C4（可随节点变化），
//  匹配时只按数据组比较，具体设备地址由解析器自动识别后过滤。
// ════════════════════════════════════════════════════════════════
static constexpr uint32_t kTxCanIdMask        = 0xFFFFFF00u;  // 只比高 24 位，忽略设备地址
static constexpr uint32_t kTxAttCanIdBase     = 0x19FFCC00u;  // 表9  姿态
static constexpr uint32_t kTxGyroCanIdBase    = 0x19FFCD00u;  // 表10 陀螺
static constexpr uint32_t kTxAccelCanIdBase   = 0x19FFCE00u;  // 表11/表12 加表 或 周内秒(按设备地址区分)
static constexpr uint32_t kTxVelCanIdBase     = 0x19FFD200u;  // 表15 速度
static constexpr uint32_t kTxPosCanIdBase     = 0x19CCFF00u;  // 表13/表14 经纬度 或 高程(按设备地址区分)
static constexpr uint32_t kTxDiagCanIdBase    = 0x19D1FF00u;  // 表16 通用数据流（PPS/BESTPOS/BESTVEL 到达时间差+主任务周期波动）

inline bool isTxAttCanId(uint32_t canId)   { return (canId & kTxCanIdMask) == kTxAttCanIdBase; }
inline bool isTxGyroCanId(uint32_t canId)  { return (canId & kTxCanIdMask) == kTxGyroCanIdBase; }
inline bool isTxAccelCanId(uint32_t canId) { return (canId & kTxCanIdMask) == kTxAccelCanIdBase; }
inline bool isTxVelCanId(uint32_t canId)   { return (canId & kTxCanIdMask) == kTxVelCanIdBase; }
inline bool isTxPosCanId(uint32_t canId)   { return (canId & kTxCanIdMask) == kTxPosCanIdBase; }
inline bool isTxDiagCanId(uint32_t canId)  { return (canId & kTxCanIdMask) == kTxDiagCanIdBase; }

// 同星/原极 CAN 八组（姿态/陀螺/加表/秒标志/经纬度/高程/速度/通用数据流）
inline bool isTxProtocol(ProtocolID pid) {
    uint16_t v = static_cast<uint16_t>(pid);
    return (v >= 0xCD09 && v <= 0xCD0F) || v == 0xCD14;
}

// IM19 惯性模组四路输出（MEMS / GNSS / NAVI 二进制 / NAVI 字符）
inline bool isIm19Protocol(ProtocolID pid) {
    uint16_t v = static_cast<uint16_t>(pid);
    return v >= 0xCD10 && v <= 0xCD13;
}

// IM19 状态字（NAVI 数据 STATUS 字段，手册 3.1.5）
inline QString im19StatusText(uint32_t status)
{
    struct Bit { uint32_t mask; const char *name; };   // name 为 UTF-8 中文
    static const Bit kBits[] = {
        { 0x00000001u, "滤波器未初始化" },  { 0x00000002u, "收敛完成" },
        { 0x00000004u, "收敛中" },          { 0x00000008u, "倾角过大" },
        { 0x00000010u, "GNSS定位差" },      { 0x00000020u, "滤波器重置" },
        { 0x00000040u, "安装角标定阶段1" }, { 0x00000080u, "安装角标定阶段2" },
        { 0x00000100u, "安装角标定阶段3" }, { 0x00000200u, "安装角标定阶段4" },
        { 0x00000400u, "安装角标定完成" },  { 0x00002000u, "晃动方向1" },
        { 0x00004000u, "晃动方向2" },       { 0x00010000u, "GNSS数据无效" },
        { 0x00020000u, "初始化完成" },      { 0x00040000u, "收到PPS" },
        { 0x00080000u, "时间同步成功" },    { 0x00100000u, "解析到RTK数据" },
    };
    if (status == 0)
        return QStringLiteral("0");

    QStringList on;
    for (const auto &b : kBits)
        if (status & b.mask)
            on << QString::fromUtf8(b.name);

    QString text = QStringLiteral("0x")
                 + QString::number(status, 16).toUpper().rightJustified(8, QLatin1Char('0'));
    if (!on.isEmpty())
        text += QStringLiteral("(%1)").arg(on.join(QLatin1Char('|')));
    return text;
}

// INSPOSE/614P-pro 系统状态字 (0x0199 帧 systemStatus 字段, uint16)
// 位定义: bit0 IMU_INIT(1=已初始化) | bit1 RTK_VALID | bit2 DOP_ALARM(精度因子超限)
//        | bit8 IMU_INIT_IN_PROGRESS(初始对准中), 其余保留填 0
inline QString insposeStatusText(uint16_t status)
{
    QString text = QStringLiteral("0x")
                 + QString::number(status, 16).toUpper().rightJustified(4, QLatin1Char('0'));

    QStringList on;
    if (status & 0x0001u)
        on << QStringLiteral("IMU已初始化");
    else
        on << QStringLiteral("IMU未初始化");
    if (status & 0x0002u)
        on << QStringLiteral("RTK有效");
    if (status & 0x0004u)
        on << QStringLiteral("精度因子超限");
    if (status & 0x0100u)
        on << QStringLiteral("初始对准中");
    if (status & ~(0x0001u | 0x0002u | 0x0004u | 0x0100u))
        on << QStringLiteral("保留位非0");

    if (!on.isEmpty())
        text += QStringLiteral("(%1)").arg(on.join(QLatin1Char('|')));
    return text;
}

// IM19 时间字段 hhmmss.ss → 一天内的秒数（0~86400），用于丢帧统计与排序
inline double im19TimeOfDay(double hhmmss)
{
    const int total = static_cast<int>(hhmmss);      // 取整数部分 hhmmss
    const int h  = total / 10000;
    const int m  = (total / 100) % 100;
    const int s  = total % 100;
    return h * 3600.0 + m * 60.0 + s + (hhmmss - total);
}

inline bool isFusionResult(uint16_t id, uint16_t len) {
    return id == 0x0166 && len == 0x005E;  // 94
}
inline bool isTiltMeasure(uint16_t id, uint16_t len) {
    return id == 0x0166 && len == 0x0069;  // 105
}
inline ProtocolID resolveProtocolID(uint16_t id, uint16_t len) {
    if (id == 0x0166) {
        if (len == 0x005E) return ProtocolID::FusionResult;
        if (len == 0x0069) return ProtocolID::TiltMeasure;
    }
    // 0x0199 一 ID 两义：614P-pro/INSPOSE 四元数 46B（累加和） vs FS982U TDCP 61B（CRC32）
    if (id == 0x0199)
        return (len == 61) ? ProtocolID::Tdcp : ProtocolID::Quat614P;
    switch (id) {
        case 0x0002: return ProtocolID::AHRS_Basic;
        case 0x0022: return ProtocolID::AHRS_Extended;
        case 0x0023: return ProtocolID::Quaternion;
        case 0x0156: return ProtocolID::AG_Data;
        case 0x0167: return ProtocolID::Nav_Append;
        case 0x0146: return ProtocolID::Laser;
        case 0x0140: return ProtocolID::NanfangLaser;
        case 0x0446: return ProtocolID::ZhdLaser;
        case 0x0168: return ProtocolID::Attitude;
        case 0x0199: return ProtocolID::Quat614P;
        case 0x0200: return ProtocolID::Laser_Calib;
        case 0x0051: return ProtocolID::Debug_IMU;
        case 0x0052: return ProtocolID::Debug_GPS;
        case 0x0053: return ProtocolID::Debug_DRTK;
        case 0x0054: return ProtocolID::Debug_OD;
        case 0x0055: return ProtocolID::Debug_KF;
        case 0x0056: return ProtocolID::Debug_Param;
        case 0x0101: return ProtocolID::Eb614_IMU;
        case 0x0111: return ProtocolID::Eb614_GPS;
        case 0x0131: return ProtocolID::Eb614_KF;
        case 0x0112: return ProtocolID::Fs982u_DRTK;
        case 0x0151: return ProtocolID::Fs982u_KF;
        case 0x0160: return ProtocolID::Fs982u_Param;
        case 0x0106: return ProtocolID::Fs982u_Increment;
        case 0x0188: return ProtocolID::Rtcm_Rover;
        default:     return ProtocolID::Unknown;
    }
}

// 固定长度协议的 payload 长度（0 = 不检查）。
// 用途：字节流丢字节/错位后可能撞出假 AA55 帧头，长度对不上就拒绝，
// 避免按固定结构解析时越界读取后续帧的字节。
inline int expectedPayloadLen(ProtocolID pid) {
    switch (pid) {
        case ProtocolID::AHRS_Basic:    return 44;
        case ProtocolID::AHRS_Extended: return 49;
        case ProtocolID::Quaternion:    return 53;
        case ProtocolID::AG_Data:       return 50;
        case ProtocolID::FusionResult:  return 94;
        case ProtocolID::Nav_Append:    return 141;
        case ProtocolID::TiltMeasure:   return 105;
        case ProtocolID::Laser:         return 76;
        case ProtocolID::NanfangLaser:  return 73;
        case ProtocolID::ZhdLaser:      return 82;
        case ProtocolID::Attitude:      return 36;
        case ProtocolID::Quat614P:      return 46;
        case ProtocolID::Laser_Calib:   return 377;
        case ProtocolID::Debug_IMU:     return 86;
        case ProtocolID::Debug_GPS:     return 59;
        case ProtocolID::Debug_DRTK:    return 24;
        case ProtocolID::Debug_OD:      return 15;
        case ProtocolID::Debug_KF:      return 172;
        case ProtocolID::Debug_Param:   return 140;
        case ProtocolID::Eb614_IMU:     return 51;
        case ProtocolID::Eb614_GPS:     return 71;
        case ProtocolID::Eb614_KF:      return 208;
        case ProtocolID::Fs982u_DRTK:      return 24;
        case ProtocolID::Fs982u_KF:        return 220;
        case ProtocolID::Fs982u_Param:     return 256;
        case ProtocolID::Fs982u_Increment: return 28;
        case ProtocolID::Rtcm_Rover:       return 304;
        case ProtocolID::Tdcp:             return 61;
        default: return 0;
    }
}

// 同一协议存在新旧两种 payload 长度时的兼容判断。
//   0x0167 NAV_APPEND：新固件 HDOP 为 f32（payload 141B）；
//                     旧固件 HDOP 为 u8 （payload 138B，其后字段整体前移 3B）。
inline bool acceptsPayloadLen(ProtocolID pid, int len) {
    if (pid == ProtocolID::Nav_Append)
        return len == 141 || len == 138;
    const int e = expectedPayloadLen(pid);
    return e == 0 || len == e;
}

// 解帧前的最小长度（越界保护）。多长度协议取较短的那个。
inline int minPayloadLen(ProtocolID pid) {
    if (pid == ProtocolID::Nav_Append)
        return 138;
    return expectedPayloadLen(pid);
}

// 帧尾写字节累加和（非 CRC32）的协议：CRC32 校验对其不适用，跳过强校验。
inline bool usesSumChecksum(ProtocolID pid) {
    switch (pid) {
        case ProtocolID::Laser:
        case ProtocolID::NanfangLaser:
        case ProtocolID::ZhdLaser:
        case ProtocolID::Quat614P:
        case ProtocolID::Laser_Calib:
            return true;
        default:
            return false;
    }
}

inline const char* protocolName(ProtocolID pid) {
    switch (pid) {
        case ProtocolID::AHRS_Basic:    return "AHRS基本模式";
        case ProtocolID::AHRS_Extended: return "AHRS扩展模式";
        case ProtocolID::Quaternion:    return "四元数模式";
        case ProtocolID::AG_Data:       return "AG数据";
        case ProtocolID::FusionResult:  return "组合导航(融合)";
        case ProtocolID::Nav_Append:    return "组合导航附加(NAV_APPEND)";
        case ProtocolID::TiltMeasure:   return "倾斜测量";
        case ProtocolID::Laser:         return "激光";
        case ProtocolID::NanfangLaser:  return "南方激光";
        case ProtocolID::ZhdLaser:      return "中海达激光";
        case ProtocolID::Attitude:      return "姿态";
        case ProtocolID::Quat614P:      return "614P-pro/INSPOSE四元数";
        case ProtocolID::Laser_Calib:   return "激光标定(0x0200)";
        case ProtocolID::Debug_IMU:     return "DEBUG-组合导航IMU 0x0051";
        case ProtocolID::Debug_GPS:     return "DEBUG-GNSS定位 0x0052";
        case ProtocolID::Debug_DRTK:    return "DEBUG-双天线RTK 0x0053";
        case ProtocolID::Debug_OD:      return "DEBUG-轮速 0x0054";
        case ProtocolID::Debug_KF:      return "DEBUG-卡尔曼滤波 0x0055";
        case ProtocolID::Debug_Param:   return "DEBUG-参数 0x0056";
        case ProtocolID::Eb614_IMU:     return "DEBUG-IMU 0x0101";
        case ProtocolID::Eb614_GPS:     return "DEBUG-GNSS 0x0111";
        case ProtocolID::Eb614_KF:      return "DEBUG-KF 0x0131";
        case ProtocolID::Fs982u_DRTK:      return "DEBUG-双天线航向 0x0112";
        case ProtocolID::Fs982u_KF:        return "DEBUG-KF在线量 0x0151";
        case ProtocolID::Fs982u_Param:     return "DEBUG-在线参数 0x0160";
        case ProtocolID::Fs982u_Increment: return "DEBUG-增量数据 0x0106";
        case ProtocolID::Rtcm_Rover:       return "RTCM转发(0x0188)";
        case ProtocolID::Tdcp:             return "TDCP调试(0x0199)";
        case ProtocolID::Kaixin_Data:   return "凯芯数据(0x0109~0x0114)";
        case ProtocolID::Can_RTK:       return "CAN-RTK(0x1CEBFFxx)";
        case ProtocolID::LsNav_Gps:     return "CAN-GNSS(0x1CFF9Bxx)";
        case ProtocolID::LsNav_Imu:     return "CAN-IMU(0x1CFF9Bxx)";
        case ProtocolID::LsNav_Param:   return "CAN-参数(0x1CFF9Bxx)";
        case ProtocolID::LsImuLog:      return "CAN-IMULOG(0x1FFFFFxx)";
        case ProtocolID::A3_Imu:        return "CAN-CANFD-IMU(0x272)";
        case ProtocolID::Novatel_BestPos: return "BESTPOS_诺瓦泰(42)";
        case ProtocolID::Aimrt_ImuBag:  return "AimRT IMU 录包(MCAP)";
        case ProtocolID::Novatel_PsrVel:  return "PSRVEL_诺瓦泰(100)";
        case ProtocolID::Novatel_BestXYZ: return "BESTXYZ_诺瓦泰(241)";
        case ProtocolID::Epson_Imu:       return "爱普生IMU";
        case ProtocolID::Ahrs_Aa5:        return "AHRS(AA A5)";
        case ProtocolID::Tx_Att:          return "CAN-姿态(0x19FFCCxx)";
        case ProtocolID::Tx_Gyro:         return "CAN-陀螺(0x19FFCDxx)";
        case ProtocolID::Tx_Accel:        return "CAN-加表(0x19FFCExx)";
        case ProtocolID::Tx_Sec:          return "CAN-周内秒(0x19FFCE9B)";
        case ProtocolID::Tx_Pos:          return "CAN-经纬度(0x19CCFFxx)";
        case ProtocolID::Tx_Height:       return "CAN-高程(0x19CCFF9B)";
        case ProtocolID::Tx_Vel:          return "CAN-速度(0x19FFD2xx)";
        case ProtocolID::Tx_Diag:         return "CAN-周期诊断(0x19D1FFxx)";
        case ProtocolID::Im19_Mems:       return "IM19-MEMS(m)";
        case ProtocolID::Im19_Gnss:       return "IM19-GNSS(g)";
        case ProtocolID::Im19_Navi:       return "IM19-NAVI(n)";
        case ProtocolID::Im19_Nasc:       return "IM19-NAVI字符($GPFMI)";
        default:                        return "未知";
    }
}

// ════════════════════════════════════════════════════════════════
//  通用帧头 (固定 6 字节: 0xAA 0x55 + ID + Length)
// ════════════════════════════════════════════════════════════════
struct FrameHeader {
    uint8_t  sync1;
    uint8_t  sync2;
    uint16_t id;
    uint16_t length;  // payload 字节数
};

static constexpr uint8_t  kFrameSync1 = 0xAA;
static constexpr uint8_t  kFrameSync2 = 0x55;
static constexpr int      kHeaderSize = 6;  // sync1+sync2+id+length
static constexpr int      kCrcSize    = 4;
// payload 长度上限：超过即视为「伪同步」（数据里恰好出现 AA55+ID 撞出的假帧头），
// 避免畸形长度一次性吞掉几十 KB。除 0x0101 IMU 大包（最大约 19.8KB）外，
// 所有固定长度协议的 payload 都 < 400B，因此普通协议用 1024 严格兜底。
static constexpr int      kMaxPayloadSize    = 1024;
static constexpr int      kMaxPayloadSizeBig = 32768;   // 仅 0x0101（Eb614_IMU 大包）

// ════════════════════════════════════════════════════════════════
//  AHRS 基本模式 (ID=0x0002, payload=44B)
// ════════════════════════════════════════════════════════════════
struct AhRsBasic {
    uint32_t timer;   // ms
    float    pitch;   // deg
    float    roll;    // deg
    float    yaw;     // deg
    float    ax;      // g
    float    ay;      // g
    float    az;      // g
    float    gx;      // deg/s
    float    gy;      // deg/s
    float    gz;      // deg/s
    float    temp;    // C
};

// ════════════════════════════════════════════════════════════════
//  AHRS 扩展模式 (ID=0x0022, payload=49B)
// ════════════════════════════════════════════════════════════════
struct AhRsExtended {
    AhRsBasic basic;
    uint8_t   flag;    // 0=未扣除偏 1=已扣除偏
    uint32_t  status;  // 状态位
};

// ════════════════════════════════════════════════════════════════
//  四元数模式 (ID=0x0023, payload=53B)
// ════════════════════════════════════════════════════════════════
struct QuaternionData {
    uint32_t timer;   // ms
    float    qw;
    float    qx;
    float    qy;
    float    qz;
    float    ax;      // g
    float    ay;      // g
    float    az;      // g
    float    gx;      // deg/s
    float    gy;      // deg/s
    float    gz;      // deg/s
    float    temp;    // C
    uint8_t  flag;    // 0=未扣除偏 1=已扣除偏
    uint32_t status;  // 状态位
};

// ════════════════════════════════════════════════════════════════
//  AG 数据 (ID=0x0156, payload=50B)
// ════════════════════════════════════════════════════════════════
struct AGData {
    uint32_t gpsTime;  // ms
    float    roll;     // deg
    float    pitch;    // deg
    float    yaw;      // deg
    float    reserved;
    float    gyroX;    // deg/s 前
    float    gyroY;    // deg/s 右
    float    gyroZ;    // deg/s 下
    float    accelX;   // g 前
    float    accelY;   // g 右
    float    accelZ;   // g 下
    uint8_t  rtkStatus;
    uint8_t  attValid;
    uint32_t statusFlag;
};

// ════════════════════════════════════════════════════════════════
//  组合导航 — 坐标系融合结果 (ID=0x0166, payload=94B)
// ════════════════════════════════════════════════════════════════
struct FusionResult {
    uint32_t gpsWeekSecond;  // ms
    uint16_t gpsWeek;
    int32_t  lat;            // deg*1e7
    int32_t  lon;            // deg*1e7
    int32_t  alt;            // mm
    float    velN;           // m/s 北向速度
    float    velE;           // m/s 东向速度
    float    velD;           // m/s 地向速度
    float    roll;           // deg
    float    pitch;          // deg
    float    yaw;            // deg
    float    heading;        // deg (AHRS/RTK双天线/前轮)
    float    wheelAngle;     // deg (G200时=前轮转角)
    float    accelX;         // g
    float    accelY;         // g
    float    accelZ;         // g
    float    gyroX;          // deg/s
    float    gyroY;          // deg/s
    float    gyroZ;          // deg/s
    float    temp;           // C
    uint8_t  rtkStatus;      // 0=未定位 1=单点 2=伪距差分 4=固定 5=浮点
    uint8_t  numSatellites;
    uint8_t  diffAge;        // s
    uint8_t  dualAntStatus;  // 50=已定向
    uint16_t posStd;         // cm
    uint16_t statusFlag;     // bit0=RTK有效 bit1=PPS有效 bit2=初始化 bit3=前轮转角 ...
    uint32_t reserved1;
    uint32_t reserved2;
};

// ════════════════════════════════════════════════════════════════
//  NAV_APPEND — 组合导航附加数据 (ID=0x0167)
//  实测帧结构（680D Pro，COM40 实测）：每帧 151B，100 Hz
//    [0]0xAA [1]0x55 [2..3]ID=0x0167 [4..5]帧长=0x008D(141)
//    数据区 6~146（141B）  [147..150] 校验（低字节在前）
//  数据区偏移（0 基，全部小端）：
//     0   GPS周计数(u16)      2   GPS周内秒(u32,ms)
//     6   纬度(double,deg)    14  经度(double,deg)
//    22   椭球高(f32,m)
//    26   北向速度 / 30 东向速度 / 34 地向速度 (m/s)
//    38   横滚角 / 42 俯仰角 / 46 航向角 (deg)
//    50   纬度标准差 / 54 经度标准差 / 58 椭球高标准差 (m)
//    62   北向速度标准差 / 66 东向速度标准差 / 70 地向速度标准差 (m/s)
//    74   横滚角标准差 / 78 俯仰角标准差 / 82 航向角标准差 (deg)
//    86   加速度计 X/Y/Z (g)  98 陀螺仪 X/Y/Z (deg/s)  110 IMU温度(C)
//   114   GNSS定位状态(u8)   115 GNSS航迹角(f32)      119 主天线卫星数(u8)
//   120   GNSS HDOP(f32)     124 差分龄期(u8)         125 双天线定向周内毫秒(u32)
//   129   双天线定位状态(u8) 130 副天线卫星数(u8)     131 双天线航向(f32)
//   135   状态位(u16)        137 导航状态(u8)         138 预留(3B)
//   147   帧级校验(u32，位于 payload 之外) = CRC32(初值1, 多项式0xEDB88320, 无最终异或, 覆盖 0~146)
//  注：旧固件 HDOP 为 u8（payload 138B），现固件已改为 f32（141B），其后字段整体后移 3 字节。
//      解析时按 payloadLen 自动分流：141B → 新布局，138B → 旧布局（见 parseNavAppend）。
// ════════════════════════════════════════════════════════════════
struct NavAppendData {
    uint16_t gpsWeek;          // GPS 周计数
    uint32_t gpsWeekMs;        // GPS 周内秒 (ms)
    double   lat;              // 纬度 (deg)
    double   lon;              // 经度 (deg)
    float    height;           // 椭球高 (m)
    float    vn;               // 北向速度 (m/s)
    float    ve;               // 东向速度 (m/s)
    float    vd;               // 地向速度 (m/s)
    float    roll;             // 横滚角 (deg)
    float    pitch;            // 俯仰角 (deg)
    float    yaw;              // 航向角 (deg)
    float    latStd;           // 纬度标准差 (m)
    float    lonStd;           // 经度标准差 (m)
    float    heightStd;        // 椭球高标准差 (m)
    float    vnStd;            // 北向速度标准差 (m/s)
    float    veStd;            // 东向速度标准差 (m/s)
    float    vdStd;            // 地向速度标准差 (m/s)
    float    rollStd;          // 横滚角标准差 (deg)
    float    pitchStd;         // 俯仰角标准差 (deg)
    float    yawStd;           // 航向角标准差 (deg)
    float    accel[3];         // 加速度计 X/Y/Z (g)
    float    gyro[3];          // 陀螺仪 X/Y/Z (deg/s)
    float    imuTemp;          // IMU 温度 (C)
    uint8_t  gnssPosType;      // GNSS 定位状态 0=未定位 16=单点 17=伪距差分 34=浮点 50=固定
    float    gnssTrackAngle;   // GNSS 航迹角 (deg)
    uint8_t  numSVsMain;       // 主天线卫星数
    float    hdop;             // GNSS HDOP（f32）
    uint8_t  diffAge;          // GNSS 差分龄期
    uint32_t dualWeekMs;       // 双天线 GNSS 定向周内毫秒
    uint8_t  dualPosType;      // 双天线 GNSS 定位状态
    uint8_t  numSVsSlave;      // 副天线卫星数
    float    dualHeading;      // 双天线航向 (deg)
    uint16_t statusBits;       // bit0=RTK数据有效 bit1=PPS有效 bit2=组合导航已初始化
    uint8_t  naviStatus;       // 导航状态 0=未初始化 1=收敛中 2=精度优 3=INS推算 4=精度差
    uint8_t  reserved[3];      // 预留
};

// ════════════════════════════════════════════════════════════════
//  倾斜测量 (ID=0x0166, payload=105B)
// ════════════════════════════════════════════════════════════════
struct TiltMeasure {
    double   lat;          // deg
    double   lon;          // deg
    double   elev;         // m
    int16_t  laserBias[2]; // deg*1000
    uint16_t laserDist;    // mm
    uint8_t  sampleCnt;    // 采点数（收到一帧激光数据则加1）
    uint8_t  coordFlag;    // POS_FLAG: 0=杆底 6=激光点 8=下视光斑
    int16_t  temp;         // 温度 C*100
    uint8_t  rollStd;      // 横滚角标准差 deg*100
    uint8_t  pitchStd;     // 俯仰角标准差 deg*100
    float    tiltRoll;     // 对中杆倾角 deg
    float    tiltPitch;    // 精度因子 deg
    float    gyroRaw[3];   // deg/s
    float    accelRaw[3];  // g
    uint32_t timestamp;    // NMEA=UTC日内毫秒 / Novatel=GPS周内毫秒
    uint32_t sysStatus;    // 系统状态(见表8): 1初始化 3杆长 5杆臂 6标定 9保存 20旋转角 21诺瓦泰 22NMEA
    uint16_t poleHeight;   // 当前杆长 mm（天线相位中心至杆底）
    float    solutionRate; // 标定进度 百分比(-99=未校准)
    uint8_t  gnssFix;      // GNSS定位: 0未定位 1单点 2伪距差分 4固定解 5浮点解
    uint8_t  gnssSatCnt;   // GNSS卫星数量
    uint8_t  rtkAge;       // RTK差分延时 s
    int16_t  poleBias[2];  // 对中杆安装偏差角 deg*1000
    float    azimuth;      // 方位角 deg
    float    rollDeg;      // 横滚角 deg
    float    pitchDeg;     // 俯仰角 deg
    float    yawDeg;       // 航向角 deg
    uint32_t checksum;
};

// ════════════════════════════════════════════════════════════════
//  激光协议 (ID=0x0146, payload=76B, 帧尾 32 位字节累加和)
// ════════════════════════════════════════════════════════════════
struct LaserData {
    float    laserDist;      // m   激光距离
    float    laserBias[2];   // deg 激光安装偏差角 X/Y
    double   targetLat;      // deg 激光点纬度 (+北纬/-南纬)
    double   targetLon;      // deg 激光点经度 (+东经/-西经)
    double   targetElev;     // m   激光点高程
    double   poleLat;        // deg 杆底纬度 (+北纬/-南纬)
    double   poleLon;        // deg 杆底经度 (+东经/-西经)
    double   poleElev;       // m   杆底高度
    uint8_t  errorType;      // 激光错误类型: 1=信号弱 2=量程错 3=信号太弱 4=LD错误 5=背景光强 6=硬件错误 9=其他未知
    uint32_t timestamp;      // NMEA=UTC日内毫秒 / Novatel=GPS周内毫秒
    uint8_t  latStd;         // mm 纬度标准差
    uint8_t  lonStd;         // mm 经度标准差
    uint8_t  elevStd;        // mm 高程标准差
    uint8_t  reserved[4];    // 预留
    float    precisionFactor;// deg 精度因子
    uint32_t checksum;       // 帧尾字节累加和（位于 payload 之外，帧偏移 82）
};

// ════════════════════════════════════════════════════════════════
//  南方激光 (ID=0x0140, payload=73B, 累加和校验)
// ════════════════════════════════════════════════════════════════
struct NanfangLaserData {
    uint32_t timestamp;       // NMEA=UTC日内毫秒 / Novatel=GPS周内毫秒
    float    laserDist;       // 激光距离 (mm)
    float    roll;            // IMU 横滚 (deg)
    float    pitch;           // IMU 俯仰 (deg)
    float    yaw;             // IMU 航向 (deg)
    double   emitLat;         // 激光发射点纬度 (deg)
    double   emitLon;         // 激光发射点经度 (deg)
    double   emitAlt;         // 激光发射点高程 (m)
    double   centerLat;       // 激光光心纬度 (deg)
    double   centerLon;       // 激光光心经度 (deg)
    double   centerAlt;       // 激光光心高程 (m)
    uint8_t  faultCode;       // 激光故障码
    float    precisionFactor; // 精度因子 (deg)
};

// ════════════════════════════════════════════════════════════════
//  中海达激光 (ID=0x0446, payload=82B, 累加和校验)
// ════════════════════════════════════════════════════════════════
struct ZhdLaserData {
    uint32_t timestamp;       // ms
    float    laserDist;       // 激光距离 (m)
    float    roll;            // IMU 横滚 (deg)
    float    pitch;           // IMU 俯仰 (deg)
    float    yaw;             // IMU 航向 (deg)
    double   laserLat;        // 激光点纬度 (deg)
    double   laserLon;        // 激光点经度 (deg)
    double   laserAlt;        // 激光点高程 (m)
    double   imuLat;          // IMU 纬度 (deg)
    double   imuLon;          // IMU 经度 (deg)
    double   imuAlt;          // IMU 高程 (m)
    uint8_t  laserLatStd;     // 激光点纬度中误差 (mm)
    uint8_t  laserLonStd;     // 激光点经度中误差 (mm)
    uint8_t  laserAltStd;     // 激光点高程中误差 (mm)
    uint8_t  rollStd;         // 横滚中误差 (deg*100)
    uint8_t  pitchStd;        // 俯仰中误差 (deg*100)
    uint8_t  yawStd;          // 航向中误差 (deg*100)
    uint8_t  imuLatStd;       // IMU纬度中误差 (mm)
    uint8_t  imuLonStd;       // IMU经度中误差 (mm)
    uint8_t  imuAltStd;       // IMU高度中误差 (mm)
    uint8_t  laserError;      // 激光错误类型
    float    precisionFactor; // 精度因子 (deg)
};

// ════════════════════════════════════════════════════════════════
//  姿态协议 (ID=0x0168, payload=36B)
// ════════════════════════════════════════════════════════════════
struct AttitudeData {
    uint32_t timestamp;
    float    roll;        // deg
    float    pitch;       // deg
    float    yaw;         // deg
    float    rollStd;     // deg
    float    pitchStd;    // deg
    float    yawStd;      // deg
    float    reserved[2];
    uint32_t checksum;
};

// ════════════════════════════════════════════════════════════════
//  激光标定 (ID=0x0200, payload=377B, 累加和校验)
//  offset: 0 rev(u32) 4 dist_now(u16,mm) 6 dist_time_ms(u32)
//          10 rev(4B) 14 is_calib_point_valid(u8)
//          15 base_pos(f64[3], 纬度/经度/高度, deg/deg/m — 协议文档写的"经纬高"与实测不符)
//          39 calib_point_pos(f32[10][3], NED m)
//          159 calib_point_att(i16[10][3], rad×100, roll/pitch/yaw)
//          219 rev(u16[10]) 239 calib_point_dis(u16[10], mm)
//          259 calib_residual(i16[10][3], NED mm)
//          319 laser_install_att(i16[2], deg×1000, pitch/yaw)
//          323 point_num(u8) 324 rev(53B)
// ════════════════════════════════════════════════════════════════
struct LaserCalibData {
    uint16_t distNow;              // 当前激光距离 (mm)
    uint32_t distTimeMs;           // 激光距离时间戳 (ms)
    uint8_t  calibPointValid;      // 采集点有效性 0=无效 1=有效
    double   baseLon;              // 已知点经度 (deg)
    double   baseLat;              // 已知点纬度 (deg)
    double   baseAlt;              // 已知点高度 (m)
    float    calibPos[10][3];      // 采集点激光 NED 坐标 (m)
    float    calibAtt[10][3];      // 采集点姿态 roll/pitch/yaw (deg; 帧内为 rad×100, 解析时已换算)
    uint16_t calibDist[10];        // 采集点激光距离 (mm)
    int16_t  calibResidual[10][3]; // 采集点残差 NED (mm)
    float    installPitch;         // 激光安装偏差角 pitch (deg, 原始/1000)
    float    installYaw;           // 激光安装偏差角 yaw   (deg, 原始/1000)
    uint8_t  pointNum;             // 实际采集点数 0~10
};

// ════════════════════════════════════════════════════════════════
//  614P-pro / INSPOSE 四元数 (ID=0x0199, 总帧长 56B = 帧头6 + payload 46 + 累加和4)
//  payload 布局: gpsWeekMs@0, lat@4, lon@12, alt@20, 四元数@24(存储序[x,y,z,w]),
//                imuPrecision@40, systemStatus@44
//  校验: 帧偏移 0~51 逐字节无符号累加取低 32 位, 存于帧尾 52~55 (uint32 LE)
// ════════════════════════════════════════════════════════════════
struct Quat614PData {
    uint32_t gpsWeekMs;      // ms, GPS周内毫秒(诺瓦泰二进制板卡) / UTC日内毫秒(NMEA板卡)
    double   insLat;         // deg, INS纬度 (正=北纬, 负=南纬)
    double   insLon;         // deg, INS经度 (正=东经, 负=西经)
    float    insAlt;         // m,   INS高程
    float    quatX;          // 四元数 x (payload 偏移 24)
    float    quatY;          // 四元数 y (payload 偏移 28)
    float    quatZ;          // 四元数 z (payload 偏移 32)
    float    quatW;          // 四元数 w (payload 偏移 36)
    float    imuPrecision;   // IMU精度因子 (值越小位姿越可靠)
    uint16_t systemStatus;   // 系统状态字 (位定义见 insposeStatusText)
};

// ════════════════════════════════════════════════════════════════
//  DEBUG 调试数据流结构体 (FORSENSE 619, 0x51~0x56)
//  字段布局与 FORSENSE_LIB/sensor.h 严格一致 (小端)
// ════════════════════════════════════════════════════════════════

// 0x51 组合导航 + IMU 原始 (86B)
struct DebugImuData {
    uint32_t time_gps_ms;   // GPS 周内秒(ms)
    uint16_t week_num;      // GPS 周
    float    gyro[3];       // 陀螺 X/Y/Z (deg/s)
    float    accel[3];      // 加表 X/Y/Z (g)
    float    temperature;   // IMU 温度 (C)
    uint32_t status;        // 状态标志（文档标注未用默认 0，实测非 0，含义待确认）
    float    att_ahrs[3];   // AHRS 姿态 (横滚/俯仰/航向, deg)
    float    att[3];        // 组合导航姿态 (横滚/俯仰/航向, deg)
    float    vel[3];        // 组合导航速度 (北/东/地, m/s)
    int32_t  pos[3];        // 组合导航位置 (纬度×1e7, 经度×1e7, 高度mm)
};

// 0x52 GNSS/RTK 定位 (59B)
struct DebugGpsData {
    uint32_t itow;          // GPS 周内秒(ms)
    uint16_t week_num;      // GPS 周
    uint32_t pps_time_us;   // PPS 触发时刻（设备本地 us 微秒时钟，在最近一次 PPS 边沿锁存）
    uint32_t revc_time_ms;  // 数据接收时刻（设备本地 ms 时钟）
    uint8_t  fixtype;       // 定位类型（0=无定位；50/49/48/18/14/12=单点/差分/RTK固定解等）
    uint8_t  numSV;         // 参与解算星数
    uint8_t  multiSVs;      // 多系统卫星数
    int32_t  lat;           // 纬度 deg*1e7
    int32_t  lon;           // 经度 deg*1e7
    int32_t  alt;           // 海拔 mm
    float    vn;            // 北向速度 m/s
    float    ve;            // 东向速度 m/s
    float    vd;            // 地向速度 m/s
    float    gspeed;        // 地速 m/s
    float    headMot;       // 运动航向 deg
    int16_t  p_hacc;        // 水平位置精度 (cm，本地系距离标准差，来自接收机协方差/QR)
    int16_t  p_vacc;        // 垂直位置精度 (cm)
    int16_t  v_hacc;        // 水平速度精度 (cm/s)
    int16_t  v_vacc;        // 垂直速度精度 (cm/s)
    uint16_t diff_age;      // RTK 差分延时
};

// 0x53 双天线 RTK (24B)
struct DebugDrtkData {
    uint32_t itow;          // GPS 周内秒(ms)
    uint8_t  fixtype;       // 定位状态
    float    heading;       // 航向 (deg)
    float    heading_std;   // 航向标准差
    float    pitch;         // 俯仰 (deg)
    float    pitch_std;     // 俯仰标准差
    uint16_t length;        // 基线长度
    uint8_t  svnum;         // 星数
};

// 0x54 轮速/里程计 (15B)
struct DebugOdData {
    uint32_t time_gps_ms;   // GPS 周内秒(ms)
    int16_t  vel_fl_cm_s;   // 前左轮速 (cm/s)
    int16_t  vel_fr_cm_s;   // 前右轮速 (cm/s)
    int16_t  vel_bl_cm_s;   // 后左轮速 (cm/s)
    int16_t  vel_br_cm_s;   // 后右轮速 (cm/s)
    uint8_t  gear;          // 挡位
    int16_t  steer_angle;   // 方向盘转角
};

// 0x55 卡尔曼滤波调试量 (172B)
struct DebugKfData {
    float    pk[18];        // 协方差对角线
    float    imu_bias[6];   // 陀螺/加表零偏
    float    innov[6];      // 量测新息（NED 北东地）：innov[0..2]=速度新息(北,东,地, m/s)，
                           // innov[3..5]=位置新息(北,东,地, m)，均相对 0x52 GNSS 观测
    uint16_t od_k;          // 里程计刻度
    int16_t  inst_pitch;    // 安装俯仰角 (单位 0.001 deg)
    int16_t  inst_yaw;      // 安装航向角 (单位 0.001 deg)
    float    time_consume;  // 算法耗时（文档定义；旧注释误标为时间残差）
    uint32_t task_period;   // 任务周期
    uint32_t cpu_usage;     // CPU 占用率
    uint16_t RK_p[3];       // 位置量测噪声协方差
    uint16_t Rk_v[3];       // 速度量测噪声协方差
    uint16_t Rk_b[3];       // 零偏量测噪声协方差
    float    gzscale;          // 陀螺 Z 轴标度因数
    int16_t  lever_arm_est[3]; // 杆臂估计 X/Y/Z (mm)
    int16_t  lever_armaccuracy;// 杆臂精度 (mm，以 P 计算)
    uint8_t  nav_status;       // 导航状态: 0未初始化/1收敛中/2精度优/3精度稍差/4精度差/99异常
    uint8_t  rev[3];           // [0]=rtk_status(1&3) [1]=vel_status(1&3) [2]预留
};

// 0x56 固定参数 (140B)
struct DebugParamData {
    float SETTING;
    float GPS_HACC_FIX;
    float GPS_HACC_SINGLE;
    float GPS_SACC;
    float GPS_HEADING_ACC;
    float GYRO_STD;
    float ACCEL_STD;
    float GYRO_ZUPT_VALUE;
    float MEAS_CONSTRAIN_AHRS;
    float ALIGN_VEL;
    float PARAM_ANTENNA_INST_ANGLE;
    float PARAM_ANTENNA_MODIFY_ANGLE;
    float ANTENNA_LENGTH;
    float PARAM_OD_K;
    float PARAM_INST_ROLL;
    float PARAM_INST_PITCH;
    float PARAM_INST_YAW;
    float PARAM_GPS_POS_X;
    float PARAM_GPS_POS_Y;
    float PARAM_GPS_POS_Z;
    float PARAM_OD_POS_X;
    float PARAM_OD_POS_Y;
    float PARAM_OD_POS_Z;
    float ODR;
    float rev[10];
    float VERSION;
};

// ════════════════════════════════════════════════════════════════
//  614E-B 调试数据流结构体 (0x0101/0x0111/0x0131, 小端, 与固件一致)
// ════════════════════════════════════════════════════════════════

// 0x0101 IMU 原始数据 (51B)
struct Eb614ImuData {
    uint32_t time_gps_ms;   // GPS 周内秒(ms)
    uint16_t week_num;      // GPS 周
    float    gyro[3];       // 陀螺 X/Y/Z (deg/s)
    float    accel[3];      // 加表 X/Y/Z (g)
    float    temperature;   // IMU 温度 (C)
    int16_t  temp_vel;      // 温度变化率
    uint8_t  imu_type;      // 52=614P, 88=614B, 68=614P_PRO
    uint8_t  rtk_type;      // 0=UM980, 1=SINAN K803
    uint8_t  zupt;          // 零速检测标志
    int16_t  qekf_att[3];   // QEKF姿态 roll/pitch/yaw (deg*100)
    int16_t  kf_att[3];     // KF姿态   roll/pitch/yaw (deg*100)
};

// 0x0111 GNSS 定位 (71B)
struct Eb614GpsData {
    uint32_t itow_pos;      // 位置解 ITOW(ms)
    uint16_t week_num;      // GPS 周
    uint32_t pps_time_us;   // PPS 触发 MCU 时刻(us)
    uint32_t revc_time_ms;  // 接收时刻(ms)
    uint8_t  fixtype;       // 定位类型
    uint8_t  numSV;         // 参与解算星数
    uint8_t  multiSVs;      // 多频星数
    double   lat;           // 纬度(deg)
    double   lon;           // 经度(deg)
    int32_t  alt;           // 海拔(m*1e5)
    uint16_t p_hacc;        // 水平位置精度(mm)
    uint16_t p_vacc;        // 垂直位置精度(mm)
    uint16_t diff_age;      // 差分龄期
    uint32_t itow_vel;      // 速度解 ITOW(ms)
    float    vn;            // 北向速度(m/s)
    float    ve;            // 东向速度(m/s)
    float    vd;            // 地向速度(m/s)
    float    gspeed;        // 地速(m/s)
    float    headMot;       // 运动航向(deg)
    uint16_t v_hacc;        // 水平速度精度(mm/s)
    uint16_t v_vacc;        // 垂直速度精度(mm/s)
};

// 0x0131 KF 在线调试量 (208B)
struct Eb614KfData {
    float    pk[21];           // 协方差对角线(21状态)
    float    innov[6];         // 量测新息（NED 北东地）：innov[0..2]=速度新息(北,东,地, m/s)，
                               // innov[3..5]=位置新息(北,东,地, m)，均相对 GNSS 观测（同 0x55 约定）
    float    att[3];           // 姿态 (roll/pitch/yaw, deg)
    float    vel[3];           // 速度 (N/E/D, m/s)
    double   pos[3];           // 位置 (lat/lon rad, alt m)
    float    gyro_bias[3];     // 陀螺零偏 (deg/s)
    float    acceel_bias[3];   // 加表零偏 (g)
    float    gyro_scale[3];    // 陀螺标度因数 (ppm)
    float    est_lever_arm[3]; // 估计杆臂 (mm)
    uint32_t itow;             // GPS 周内秒(ms)
};

// 0x0151 KF 在线量 (220B) = online_bias[3] + 0x0131 的其余字段
struct Fs982uKfData {
    float    online_bias[3];   // 在线零偏估计
    float    pk[21];           // 协方差对角线(21状态)
    float    innov[6];         // 量测新息（NED 北东地）：innov[0..2]=速度新息(北,东,地, m/s)，
                               // innov[3..5]=位置新息(北,东,地, m)，均相对 GNSS 观测（同 0x55 约定）
    float    att[3];           // 姿态 (roll/pitch/yaw, deg)
    float    vel[3];           // 速度 (N/E/D, m/s)
    double   pos[3];           // 位置 (lat/lon rad, alt m)
    float    gyro_bias[3];     // 陀螺零偏 (deg/s)
    float    acceel_bias[3];   // 加表零偏 (g)
    float    gyro_scale[3];    // 陀螺标度因数 (ppm)
    float    est_lever_arm[3]; // 估计杆臂 (mm)
    uint32_t itow;             // GPS 周内秒(ms)
};

// ════════════════════════════════════════════════════════════════
//  FS982U 调试数据流扩展帧（固件 26087）
//  0x0112 与 0x0053 布局完全一致，直接复用 DebugDrtkData
// ════════════════════════════════════════════════════════════════

// 0x0160 在线参数 (256B, 64 个 4 字节字段，顺序与固件 PARAM_STRUCT 一致)
struct Fs982uParamData {
    float    GHC_Rmin;
    float    GHC_Rmax;
    float    GPOS_Rmin[3];
    float    GPOS_Rmax[3];
    float    GVEL_Rmin;
    float    GVEL_Rmax;
    float    ZUPT_Rmin;
    float    ZUPT_Rmax;
    float    NHC_Rmin[2];
    float    NHC_Rmax[2];
    float    ODO_Rmin;
    float    ODO_Rmax;
    float    ZARU_R_xy;
    float    ZARU_R_z;
    float    SETTING;              // bit0 未固定时位置融合 / bit1 估计GNSS角 / bit2 用GNSS航向 / bit3 NHC ...
    uint32_t CARRIER_TYPE;         // 载波类型（老协议此处为 float GPS_HACC_FIX）
    float    GPS_HACC_SINGLE;
    float    GPS_SACC;
    float    GPS_HEADING_ACC;
    float    ALIGN_VEL;
    float    PARAM_ANTENNA_INST_ANGLE;
    float    PARAM_ANTENNA_MODIFY_ANGLE;
    float    ANTENNA_LENGTH;
    float    PARAM_OD_K;
    float    PARAM_INST_ROLL;
    float    PARAM_INST_PITCH;
    float    PARAM_INST_YAW;
    float    PARAM_GPS_POS_X;
    float    PARAM_GPS_POS_Y;
    float    PARAM_GPS_POS_Z;
    float    PARAM_OD_POS_X;
    float    PARAM_OD_POS_Y;
    float    PARAM_OD_POS_Z;
    float    ODR;
    float    PARAM_CONVERT_POS_X;
    float    PARAM_CONVERT_POS_Y;
    float    PARAM_CONVERT_POS_Z;
    float    RESULT_POS;
    float    LEVER_ARM_ENABLE;
    float    KF_ACC_BIAS_X;
    float    KF_ACC_BIAS_Y;
    float    KF_ACC_BIAS_Z;
    float    INCREMENT_FLAG;
    float    KF_VERSION;
    float    VERSION;
    float    ACC_DIFF_FOR_ZUPT;
    float    GYRO_STD;
    float    ACCEL_STD;
    float    GYRO_THRESHOLD;
    float    MEAS_CONSTRAIN_AHRS;
    float    MEAS_CONSTRAIN_AHRS_ZUPT;
    float    Rk_min;
    float    Rk_max;
    float    Low_dynamics_flag;
    float    USE_SELF_ADAPTIVE;
    float    SmoothRatio;
    float    GYRO_MEASUREMENT_THRESHOLD;
    float    SPORTACC_CHECK;
};

// 0x0106 增量数据 (28B)
struct Fs982uIncrementData {
    uint32_t time_gps_ms;   // GPS 周内毫秒
    float    angle[3];      // 增量角
    float    speed[3];      // 增量速度
};

// 0x0188 RTCM 转发 (304B，定长容器，实际有效长度见 len)
struct RtcmRoverData {
    uint16_t len;
    uint8_t  data[300];
    uint16_t cnt;
};

// 0x0199 TDCP 调试量 (61B)
struct TdcpData {
    uint32_t sow;
    uint8_t  ncurobs;
    uint8_t  nprevobs;
    uint8_t  nepoch;
    uint8_t  ephsat;
    int32_t  nPhi;
    int32_t  notInv;
    uint32_t duration1;
    uint32_t duration2;
    uint32_t duration3;
    uint32_t max_duration1;
    uint32_t max_duration2;
    uint32_t max_duration3;
    uint8_t  cur_ns;
    uint8_t  prev_ns;
    uint8_t  nv_tdcp;
    uint8_t  nv_sdtdcp;
    uint8_t  kf_nv;
    uint16_t n_filter;
    uint16_t n_feedback;
    uint32_t filter_time;
    char     satid[4];
    uint32_t time_consume;
};

// ════════════════════════════════════════════════════════════════
//  CAN RTK 数据 (CAN ID=0x1CEBFF9A, 5帧×8字节=40字节)
//  所有多字节字段为大端序 (Big Endian)
// ════════════════════════════════════════════════════════════════
struct CanRtkData {
    // 帧序号验证
    uint8_t  frameIdx1, frameIdx2, frameIdx3, frameIdx4, frameIdx5;

    // 时间 (UTC)
    uint16_t utcDays;       // 距1970-01-01的天数
    double   secondsOfDay;  // 天内秒

    // 定位
    uint8_t  fixType;       // 定位类型 0=未定位 1=单点 4=固定解 5=浮点解
    uint8_t  diffAge;       // 差分龄期 (秒)
    uint8_t  numSatellites; // 卫星数

    // 位置
    double   latitude;      // 纬度 (deg)
    double   longitude;     // 经度 (deg)
    double   altitude;      // 海拔 (m)

    // 速度
    double   forwardSpeed;  // 前向速度 (m/s)
    double   speedDirection;// 速度方向/航向 (deg), 0xFFFF=无效

    // 姿态 (0xFFFF原始值=无效)
    bool     rollValid;
    double   roll;          // 横滚角 (deg)
    bool     pitchValid;
    double   pitch;         // 俯仰角 (deg)
    bool     yawValid;
    double   yaw;           // 航向角 (deg)

    // 原始值
    uint64_t latRaw;
    uint64_t lonRaw;
    uint32_t altRaw;
    uint16_t velRaw;
    uint16_t sdRaw;
    uint16_t rollRaw;
    uint16_t pitchRaw;
    uint16_t yawRaw;
};

// ════════════════════════════════════════════════════════════════
//  联适 DEBUG 数据流 (CAN ID=0x1CFF9B9A) — 14 包，多字节大端
//  包1~3: IMU 原始 (100Hz) / 包4~11: GNSS+导航 (20Hz) / 包12~14: 参数 (0.1Hz)
// ════════════════════════════════════════════════════════════════
struct LsNavImuData {
    uint32_t timeGpsMs;     // GPS 周内毫秒
    uint16_t weekNumImu;    // IMU GPS 周
    double   accel[3];      // 加表 (g)     = raw / 3276.8
    double   gyro[3];       // 陀螺 (deg/s) = raw / 52.0127
    double   temperature;   // IMU 温度 (C) = raw / 10
    uint8_t  kfInitDone;
};

struct LsNavGpsData {
    uint32_t itow;          // GPS 周内毫秒
    uint16_t weekNumGps;
    uint8_t  fixType;       // 50=窄巷固定
    uint32_t revcTimeMs;
    uint8_t  numSV;
    uint8_t  multiSVs;
    double   lat;           // 纬度 (deg)   = raw / 1e7
    double   lon;           // 经度 (deg)   = raw / 1e7
    double   alt;           // 海拔 (m)     = raw / 1000
    double   vn;            // 北向速度 (m/s) = raw / 1000
    double   ve;            // 东向速度 (m/s)
    double   vd;            // 地向速度 (m/s)
    double   gspeed;        // 地速 (m/s)
    double   headMot;       // 运动航向 (deg) = raw / 1000
    int16_t  pHacc;
    int16_t  pVacc;
    int16_t  vHacc;
    int16_t  llExtend;
    uint16_t diffAge;
    uint8_t  kfIndexGet;
};

struct LsNavParamData {
    int16_t  gpsPosX, gpsPosY, gpsPosZ;  // 主天线杆臂 (m) = raw / 100
    uint8_t  rtkFlag;
    int16_t  odPosX, odPosY, odPosZ;     // 后轮中心杆臂 (m) = raw / 100
    uint32_t version;
    uint32_t resetReason;                // 单片机重启原因保存结果
};

// ════════════════════════════════════════════════════════════════
//  联适排查数据帧 (CAN ID=0x1FFFFF9A, 6×8B, 1Hz) — 大端
//  滤波器/IMU 内部状态，用于排查航向、零偏、静态检测等问题
// ════════════════════════════════════════════════════════════════
struct LsImuLogData {
    uint8_t  initStatus;        // 初始化状态
    uint8_t  filterSelect;      // 滤波器筛选值
    double   initHeading;       // 初始化的航向角 (deg) = raw/100
    uint8_t  deviceStatus;      // 设备状态
    uint8_t  betposGapCnt;      // 1s 内 betpos 间隔>200ms 的数量
    uint8_t  psrvelGapCnt;      // 1s 内 psrvel 间隔>200ms 的数量
    uint32_t zuptCnt;           // ZUPT 计数值
    uint8_t  staticFlag;        // 动静态标记
    uint32_t straightCnt;       // 直行计数值
    double   yawInstallBias;    // 航向安装偏差角 (deg) = raw/100
    uint8_t  betposCnt;         // 1s 内解析的 betpos 数量
    double   gyroZBias;         // 陀螺 z 轴零偏 (deg/h)
    uint16_t delayMs;           // 延迟值 (ms)
    uint8_t  psrvelCnt;         // 1s 内解析的 psrvel 数量
    uint32_t imuStaticCnt;      // IMU 静态计数值
    uint8_t  filterState;       // 滤波器状态
    uint8_t  resetFlag;         // 重置标记位
    double   pitchInstallBias;  // 俯仰安装偏差角 (deg) = raw/100
    double   resN;              // 北向残差 (m) = raw/100
    double   resE;              // 东向残差 (m)
    double   resU;              // 天向残差 (m)
};

// ════════════════════════════════════════════════════════════════
//  诺瓦泰 NovAtel OEM 二进制 (同步头 AA 44 12, 28B 头 + payload + CRC32)
// ════════════════════════════════════════════════════════════════
struct NovatelBestPosData {
    uint16_t gpsWeek;
    uint32_t gpsWeekMs;
    int32_t  solStatus;      // 解状态
    int32_t  posType;        // 定位类型
    double   lat;            // 纬度 (deg)
    double   lon;            // 经度 (deg)
    double   height;         // 椭球高 (m)
    double   undulation;     // 高程异常 (m)
    int32_t  datumId;        // 61 = WGS84
    double   latStd;         // 纬度标准差 (m)
    double   lonStd;         // 经度标准差 (m)
    double   heightStd;      // 高程标准差 (m)
    double   diffAge;        // 差分龄期 (s)
    double   solAge;         // 解龄期 (s)
    uint8_t  numSVs;         // 可见星数
    uint8_t  numSolnSVs;     // 参与解算星数
    uint8_t  numSolnL1SVs;   // L1 参与解算星数
    uint8_t  numSolnMultiSVs;// 多频参与解算星数
};

struct NovatelPsrVelData {
    uint16_t gpsWeek;
    uint32_t gpsWeekMs;
    int32_t  solStatus;      // 解状态
    int32_t  velType;        // 速度类型 8=DOPPLER_VELOCITY
    double   latency;        // 延迟 (s)
    double   diffAge;        // 差分龄期 (s)
    double   horSpeed;       // 水平速度 (m/s)
    double   trackGround;    // 地面航向 (deg)
    double   verSpeed;       // 垂直速度 (m/s)
};

// ── BESTXYZB payload (112B, NovAtel OEM7, MsgID=241) ──
// 最佳可用 ECEF 位置与速度（BESTPOS 的 ECEF 坐标形式）
// 偏移: 0 解状态 | 4 定位类型 | 8/16/24 PX/PY/PZ(double) |
//       32/36/40 PX/PY/PZ 标准差(float) |
//       44 速度解状态 | 48 速度类型 | 52/60/68 VX/VY/VZ(double) |
//       76/80/84 VX/VY/VZ 标准差(float) | 88 基准站ID(char[4]) |
//       92 V-latency | 96 diff_age | 100 sol_age |
//       104 卫星数 | 105 参与解算星数 | 106 L1星数 | 107 多频星数 |
//       108 保留 | 109 扩展解状态 | 110 Galileo/BeiDou 信号掩码 | 111 GPS/GLONASS 信号掩码
struct NovatelBestXyzData {
    uint16_t gpsWeek;
    uint32_t gpsWeekMs;
    int32_t  solStatus;       // 位置解状态
    int32_t  posType;         // 位置类型 (16=SINGLE 等)
    double   px, py, pz;      // ECEF 位置 (m)
    float    pxStd, pyStd, pzStd; // 位置标准差 (m)
    int32_t  velStatus;       // 速度解状态
    int32_t  velType;         // 速度类型
    double   vx, vy, vz;      // ECEF 速度 (m/s)
    float    vxStd, vyStd, vzStd; // 速度标准差 (m/s)
    char     stnId[5];        // 基准站 ID (原始 char[4] + 结尾 0, 显示时去空格)
    float    vLatency;        // 速度时延 (s)
    float    diffAge;         // 差分龄期 (s)
    float    solAge;          // 解龄期 (s)
    uint8_t  numSVs;          // 跟踪卫星数
    uint8_t  numSolnSVs;      // 参与解算卫星数
    uint8_t  numSolnL1SVs;    // L1/E1/B1 参与解算卫星数
    uint8_t  numSolnMultiSVs; // 多频参与解算卫星数
    uint8_t  reserved;        // 保留
    uint8_t  extSolStatus;    // 扩展解状态
    uint8_t  galBdsSigMask;   // Galileo/BeiDou 信号使用掩码
    uint8_t  gpsGloSigMask;   // GPS/GLONASS 信号使用掩码
};

// ════════════════════════════════════════════════════════════════
//  A3 IMU 异常测试协议 (CANFD ID=0x272, 64B, 小端, 500Hz)
//  帧 17 字段：Cycle / GPSWeek / GPSWeekMs / GYR[3] / ACC[3] / Temp /
//              Q[4] / RunStatus / 10 监控标志位 / CRC
// ════════════════════════════════════════════════════════════════
struct A3ImuData {
    uint8_t  cycle;          // 循环计数 0-255
    uint16_t gpsWeek;        // GPS 周
    uint32_t gpsWeekMs;      // GPS 周内毫秒
    float    gyro[3];        // 陀螺 X/Y/Z (deg/s)
    float    accel[3];       // 加表 X/Y/Z (m/s²)
    float    temperature;    // 温度 (C)（已 ×0.01 解码）
    float    quat[4];        // 四元数 Q0/Q1/Q2/Q3
    uint8_t  runStatus;      // 运行状态位 (bit0~5)
    uint8_t  flags[10];      // 10 监控标志位 (byte50~59)
    uint32_t crc;            // CRC（接收值）
};

// ════════════════════════════════════════════════════════════════
//  爱普生 IMU 串口协议 (固定 38B 帧, 数据区 32B 小端 int16)
//  帧: SYNC1=0x80 SYNC2=0x01 | 数据区32B | 校验和2B(低字节在前) | END=0x0D 0x0A
//  数据区: [0..1]计数 [2..3]状态 [4..9]陀螺 [10..15]加表
//          [16..17]俯仰 [18..19]横滚 [20..21]航向 [22..23]温度 [24..31]四元数
// ════════════════════════════════════════════════════════════════
struct EpsonImuData {
    uint16_t counter;        // 帧计数/时间戳 (数据区[0..1], 实测步长 625)
    int16_t  status;         // 状态字 (数据区[2..3], 实测恒为 3)
    float    gyro[3];        // 陀螺 X/Y/Z (原始/64, deg/s)
    float    accel[3];       // 加表 X/Y/Z (原始/1000, g)
    float    pitch;          // 俯仰 (原始/100, deg)
    float    yaw;            // 航向 (原始/100, deg)
    float    roll;           // 横滚 (原始/100, deg)
    float    temperature;    // 温度 (原始/100, °C) — 数据区[22..23]
    float    quat[4];        // 四元数 W/X/Y/Z (原始/30000) — 数据区[24..31]
    uint16_t checksum;       // 接收校验和（低字节在前）
    uint16_t checksumCalc;   // 计算的 32B 累加和
    double   timeSec;        // 相对时间(s)：counter 解 16 位回绕后 × 16µs(625 tick = 10ms = 100Hz)
};

// ════════════════════════════════════════════════════════════════
//  AHRS 标准协议（《IMU规格标准》）— 26 字节定长帧
//  AA A5 | Index | Roll | Pitch | Yaw | RateX/Y/Z | AccX/Y/Z | CS_A | CS_B | 0D 0A
//  数值均为 int16 小端；角度 ×100(deg)、角速度 ×100(deg/s)、加速度 ×1000(g)
//  固件 1683 输出顺序：r,p,y,gy,-gx,gz,ay,-ax,az（1675 为 gx,gy,gz,ax,ay,az）
//  解析器已按 1683 还原为物理轴 gx/gy/gz、ax/ay/az
//  ChecksumA(u16 LE) = (int16)Yaw + (int16)RateZ
//  ChecksumB(u8)     = Index + Pitch + Roll + RateX + RateY + AccX + AccY + AccZ 各字节和
// ════════════════════════════════════════════════════════════════
struct AhrsAa5Data {
    uint8_t   index;          // 帧序号，每帧 +1（u8 回绕）
    uint32_t  globalIndex;    // 累计全局序号，从 1 开始不回绕
    float     roll;           // 横滚 (°，±180)
    float     pitch;          // 俯仰 (°，±90)
    float     yaw;            // 航向 (°，±180)
    float     rate[3];        // 角速度 X/Y/Z (deg/s)
    float     accel[3];       // 加速度 X/Y/Z (g)
    uint16_t  checksumA;      // 接收校验 A
    uint16_t  checksumACalc;  // 计算校验 A
    uint8_t   checksumB;      // 接收校验 B
    uint8_t   checksumBCalc;  // 计算校验 B
};

// ════════════════════════════════════════════════════════════════
//  IM19 惯性模组 — 三路二进制输出（《IM19 使用手册》3.1.1~3.1.3）
//  帧头 'f'(0x66) 'm'(0x6D) 'i'(0x69) + 类型字符，帧尾 'e'(0x65) 'd'(0x64)
//  小端；校验和 uint16 = 从第 1 字节到"校验和前一字节"的逐字节累加
// ════════════════════════════════════════════════════════════════
static constexpr int kIm19MemsLen = 52;    // 'm' 帧总长
static constexpr int kIm19GnssLen = 95;    // 'g' 帧总长
static constexpr int kIm19NaviLen = 100;   // 'n' 帧总长

// MEMS 原始数据（100Hz，加速度 g，陀螺 rad/s）
struct Im19MemsData {
    double   time;          // hhmmss.ss
    double   timeSec;       // 折算一天内秒数（丢帧统计用）
    float    accel[3];      // 加计 X/Y/Z (g)
    float    gyro[3];       // 陀螺 X/Y/Z (rad/s)
    float    reserved[3];   // 保留字段
    uint16_t checksum;      // 接收校验和
    uint16_t checksumCalc;  // 计算校验和
};

// GNSS 原始数据（一般 5Hz，转发自 GNSS 板卡，实时性较低）
struct Im19GnssData {
    double   time;          // hhmmss.ss
    double   timeSec;
    double   lat;           // 纬度 (deg)
    double   lon;           // 经度 (deg)
    double   hgt;           // 高度 (m)
    float    vel[3];        // 北/东/地向速度 (m/s)
    float    posVar[3];     // 北/东/高程位置方差
    float    reserved[2];   // 保留字段
    float    heading;       // 双天线航向 (deg)
    float    hrms;          // HRMS
    float    vrms;          // VRMS
    float    hdop;          // HDOP
    float    vdop;          // VDOP
    uint8_t  satNum;        // 卫星数量
    uint8_t  solStat;       // 解状态（码表手册未给出，原样输出）
    uint8_t  diffAge;       // 差分龄期
    uint16_t checksum;
    uint16_t checksumCalc;
};

// NAVI 惯性定位结果（MEMS 与 GNSS 融合）
struct Im19NaviData {
    double   time;          // hhmmss.ss
    double   timeSec;
    double   lat;           // 纬度 (deg)
    double   lon;           // 经度 (deg)
    double   hgt;           // 高程 (m)
    float    vel[3];        // 北/东/地向速度 (m/s)
    float    roll;          // 横滚 (rad，手册标注欧拉角单位为 rad)
    float    pitch;         // 俯仰 (rad)
    float    yaw;           // 航向 (rad)
    float    posAcc;        // 定位精度
    float    accBias[3];    // 加计 X/Y/Z 零偏 (m/s^2)
    float    gyroBias[3];   // 陀螺 X/Y/Z 零偏 (rad/s)
    float    temperature;   // 传感器温度 (℃)
    uint32_t status;        // 状态字（见 im19StatusText）
    uint16_t checksum;
    uint16_t checksumCalc;
};

// 字符格式 NAVI：$GPFMI,Utc,Lat,Lon,Hgt,Roll,Pitch,Yaw,HRms,NumSat,AgeDiff,NavMod,Status*CS
// 注：本结构位于 ParsedFrame 的 union 内，不能带 QString 等非平凡成员，故用定长字符数组
struct Im19NascData {
    char     utc[16];         // Utc 原文（hhmmss.ss）
    double   timeSec;         // 由 Utc 折算的一天内秒数
    double   lat;             // 纬度 (deg)
    double   lon;             // 经度 (deg)
    double   hgt;             // 高程 (m)
    float    roll;            // 横滚 (rad)
    float    pitch;           // 俯仰 (rad)
    float    yaw;             // 航向 (rad)
    float    hrms;            // HRms
    int      satNum;          // NumSat
    int      diffAge;         // AgeDiff
    int      navMode;         // NavMod
    char     status[12];      // Status 原文（十六进制）
    uint8_t  checksum;        // 接收校验
    uint8_t  checksumCalc;    // 计算校验
};

// ════════════════════════════════════════════════════════════════
//  同星 CAN 扩展帧 — 表9 姿态 (0x19FFCCxx, payload 8B)
//  字节布局: [1..2]横滚 [3..4]俯仰 [5..6]航向 [7..8]航迹, int16 小端
//  单位 deg*100（raw / 100 = deg）
// ════════════════════════════════════════════════════════════════
struct TxAttData {
    double   ascTime;    // ASC 行首时间戳 (s, 相对录制起点)
    double   roll;       // 横滚角 (deg)
    double   pitch;      // 俯仰角 (deg)
    double   yaw;        // 航向角 (deg)
    double   track;      // 航迹角 (deg)
    int16_t  raw[4];     // 原始值 (deg*100)
};

// ════════════════════════════════════════════════════════════════
//  同星 CAN 扩展帧 — 表10 陀螺 (0x19FFCDxx, payload 8B)
//  字节布局: [1..2]gyro_x [3..4]gyro_y [5..6]gyro_z [7..8]预留, int16 小端
//  单位 deg/s*52.0127（raw / 52.0127 = deg/s）
//  预留位：接 G200 时输出前轮角度
// ════════════════════════════════════════════════════════════════
struct TxGyroData {
    double   ascTime;    // ASC 行首时间戳 (s, 相对录制起点)
    double   gyro[3];    // 陀螺 X/Y/Z (deg/s)
    int16_t  reserved;   // 预留；接 G200 时为前轮转角
    int16_t  raw[3];     // 原始值 (deg/s*52.0127)
};

// ════════════════════════════════════════════════════════════════
//  同星 CAN 扩展帧 — 表11 加表 (0x19FFCExx, payload 8B)
//  字节布局: [1..2]acc_x [3..4]acc_y [5..6]acc_z [7..8]状态位, int16 小端
//  单位 g*3276.8（raw / 3276.8 = g）
//  状态位: bit0=RTK板卡数据有效 bit1=PPS有效 bit2=前轮转角有效
//          bit3=前轮陀螺有效 bit4=RTK定位固定解 bit5=RTK定向固定解
//          bit6=航向初始化标志(仅单天线车身陀螺)
// ════════════════════════════════════════════════════════════════
struct TxAccelData {
    double   ascTime;    // ASC 行首时间戳 (s, 相对录制起点)
    double   accel[3];   // 加表 X/Y/Z (g)
    uint16_t status;     // 状态位
    int16_t  raw[3];     // 原始值 (g*3276.8)
};

// ════════════════════════════════════════════════════════════════
//  同星/原极 CAN 扩展帧 — 表12 周内秒/安装偏差/速度方向 (0x19FFCE9B)
//  字节布局: [1..4]周内秒(ms,int32) [5..6]估计天线安装偏差角 [7]速度方向 [8]预留
//  备注：速度方向 1=前进 −1=后退；
//        安装偏差角文档未标注标度，此处保留原始 int16
// ════════════════════════════════════════════════════════════════
struct TxSecData {
    double   ascTime;       // ASC 行首时间戳 (s, 相对录制起点)
    uint32_t weekMs;        // 周内秒 (ms)
    int16_t  antBiasRaw;    // 估计天线安装偏差角 (原始值)
    int8_t   velDirection;  // 速度方向 1=前进 -1=后退
    uint8_t  reserved;      // 预留
};

// 速度方向字节 → 中文（0=停止，>0=前进，<0=后退）
inline QString txVelDirText(int8_t dir)
{
    if (dir > 0) return QStringLiteral("前进");
    if (dir < 0) return QStringLiteral("后退");
    return QStringLiteral("停止");
}

// ════════════════════════════════════════════════════════════════
//  同星/原极 CAN 扩展帧 — 表13 经纬度 (0x19CCFFxx)
//  字节布局: [1..4]纬度(int32) [5..8]经度(int32)，单位 deg，raw/1e7
//  注：文档表头写作「经度 | 纬度」，但实测数据（31.26N / 121.62E 上海）
//      为「纬度 | 经度」，此处按实测顺序解码，raw 值同时输出供核对
//  坐标系 WGS84，默认输出主天线相位中心位置
// ════════════════════════════════════════════════════════════════
struct TxPosData {
    double   ascTime;    // ASC 行首时间戳 (s, 相对录制起点)
    double   lon;        // 经度 (deg)
    double   lat;        // 纬度 (deg)
    int32_t  lonRaw;     // 原始值 (deg*1e7)
    int32_t  latRaw;     // 原始值 (deg*1e7)
};

// ════════════════════════════════════════════════════════════════
//  同星/原极 CAN 扩展帧 — 表14 高程+周内秒 (0x19CCFF9B)
//  字节布局: [1..4]高程(int32, 椭球高) [5..8]周内秒(int32, ms)
//  换算：raw/1000 得 m（协议文档写 /1e7，实测该系数得到 0.001m 量级，与数据不符，
//        按 /1000 解码后与联适同历元海拔量级一致）
// ════════════════════════════════════════════════════════════════
struct TxHeightData {
    double   ascTime;    // ASC 行首时间戳 (s, 相对录制起点)
    double   height;     // 椭球高 (m)
    uint32_t weekMs;     // 周内秒 (ms)
    int32_t  heightRaw;  // 原始值 (/1000 得 m)
};

// ════════════════════════════════════════════════════════════════
//  同星/原极 CAN 扩展帧 — 表15 速度 (0x19FFD2xx)
//  字节布局: [1..2]北向 [3..4]东向 [5..6]地向 [7..8]地速(平面), int16
//  单位 cm/s，raw/100 = m/s
// ════════════════════════════════════════════════════════════════
struct TxVelData {
    double   ascTime;    // ASC 行首时间戳 (s, 相对录制起点)
    double   vn;         // 北向速度 (m/s)
    double   ve;         // 东向速度 (m/s)
    double   vd;         // 地向速度 (m/s)
    double   gspeed;     // 地速/平面速度 (m/s)
    int16_t  raw[4];     // 原始值 (cm/s)
};

// ════════════════════════════════════════════════════════════════
//  同星/原极 CAN 扩展帧 — 表16 通用数据流 (0x19D1FFxx, payload 8B)
//  字节布局: [1..2]PPS到达时间差 [3..4]BESTPOS到达时间差
//            [5..6]BESTVEL到达时间差 [7..8]主任务周期波动指标
//  四个字段均为 uint16 小端，前三个单位 ms，用于排查板卡报文周期及稳定性
// ════════════════════════════════════════════════════════════════
struct TxDiagData {
    double   ascTime;           // ASC 行首时间戳 (s, 相对录制起点)
    uint16_t ppsDiffMs;         // PPS 信号到达时间差值 (ms)
    uint16_t bestposDiffMs;     // BESTPOS 到达时间差值 (ms)
    uint16_t bestvelDiffMs;     // BESTVEL 到达时间差值 (ms)
    uint16_t mainCycleJitter;   // 主任务周期波动指标
};

// 诺瓦泰定位类型名称（posType，联适 DEBUG 流与本机 OEM 二进制共用同一张表）
inline QString novatelPosTypeName(int32_t v)
{
    switch (v) {
        case 0:  return QStringLiteral("NONE");
        case 1:  return QStringLiteral("FIXEDPOS");
        case 2:  return QStringLiteral("FIXEDHEIGHT");
        case 16: return QStringLiteral("单点(SINGLE)");
        case 17: return QStringLiteral("伪距差分(PSRDIFF)");
        case 18: return QStringLiteral("SBAS(WAAS)");
        case 32: return QStringLiteral("L1浮点(L1_FLOAT)");
        case 33: return QStringLiteral("无电离层浮点(IONOFREE_FLOAT)");
        case 34: return QStringLiteral("窄巷浮点(NARROW_FLOAT)");
        case 48: return QStringLiteral("L1固定(L1_INT)");
        case 49: return QStringLiteral("宽巷固定(WIDE_INT)");
        case 50: return QStringLiteral("窄巷固定(NARROW_INT)");
        case 69: return QStringLiteral("PPP");
        default: return QString::number(v);
    }
}

// 诺瓦泰解状态名称（solStatus）
inline QString novatelSolStatusName(int32_t v)
{
    switch (v) {
        case 0:  return QStringLiteral("SOL_COMPUTED");
        case 1:  return QStringLiteral("INSUFFICIENT_OBS");
        case 2:  return QStringLiteral("NO_CONVERGENCE");
        case 3:  return QStringLiteral("SINGULARITY");
        case 4:  return QStringLiteral("COV_TRACE");
        case 5:  return QStringLiteral("TEST_DIST");
        case 6:  return QStringLiteral("COLD_START");
        case 7:  return QStringLiteral("V_H_LIMIT");
        case 8:  return QStringLiteral("VARIANCE");
        case 9:  return QStringLiteral("RESIDUALS");
        case 10: return QStringLiteral("INTEGRITY_WARNING");
        case 13: return QStringLiteral("PENDING");
        case 18: return QStringLiteral("INVALID_FIX");
        default: return QString::number(v);
    }
}

// 诺瓦泰速度类型名称（velType）
inline QString novatelVelTypeName(int32_t v)
{
    switch (v) {
        case 0: return QStringLiteral("NO_VELOCITY");
        case 8: return QStringLiteral("DOPPLER_VELOCITY");
        default: return QString::number(v);
    }
}

// ════════════════════════════════════════════════════════════════
//  通用解析结果
// ════════════════════════════════════════════════════════════════
struct ParsedFrame {
    ProtocolID protocol;
    uint16_t   frameId;
    uint16_t   payloadLength;
    uint32_t   canId;           // CAN 原始 29 位 ID（非 CAN 帧为 0）
    uint32_t   crc32;           // 接收到的 CRC
    uint32_t   crc32Expected;   // 计算出的 CRC
    bool       crcOk;
    int        offsetInFile;    // 帧在文件中的起始位置

    union {
        AhRsBasic      ahrsBasic;
        AhRsExtended   ahrsExtended;
        QuaternionData quat;
        AGData         agData;
        FusionResult   fusion;
        NavAppendData  navAppend;
        TiltMeasure    tilt;
        LaserData      laser;
        NanfangLaserData nanfangLaser;
        ZhdLaserData   zhdLaser;
        AttitudeData   attitude;
        Quat614PData   quat614p;
        LaserCalibData laserCalib;
        CanRtkData     canRtk;
        LsNavImuData   lsNavImu;
        LsNavGpsData   lsNavGps;
        LsNavParamData lsNavParam;
        LsImuLogData   lsImuLog;
        NovatelBestPosData novatelBestPos;
        NovatelPsrVelData  novatelPsrVel;
        NovatelBestXyzData novatelBestXyz;
        A3ImuData          a3Imu;
        EpsonImuData       epsonImu;
        AhrsAa5Data        ahrsAa5;
        TxAttData          txAtt;
        TxGyroData         txGyro;
        TxAccelData        txAccel;
        TxSecData          txSec;
        TxPosData          txPos;
        TxHeightData       txHeight;
        TxVelData          txVel;
        TxDiagData         txDiag;
        Im19MemsData       im19Mems;
        Im19GnssData       im19Gnss;
        Im19NaviData       im19Navi;
        Im19NascData       im19Nasc;
        DebugImuData   debugImu;
        DebugGpsData   debugGps;
        DebugDrtkData  debugDrtk;
        DebugOdData    debugOd;
        DebugKfData    debugKf;
        DebugParamData debugParam;
        Eb614ImuData   eb614Imu;
        Eb614GpsData   eb614Gps;
        Eb614KfData    eb614Kf;
        DebugDrtkData      fs982uDrtk;      // 0x0112
        Fs982uKfData       fs982uKf;        // 0x0151
        Fs982uParamData    fs982uParam;     // 0x0160
        Fs982uIncrementData fs982uIncrement;// 0x0106
        RtcmRoverData      rtcmRover;       // 0x0188
        TdcpData           tdcp;            // 0x0199 (61B)
    };
};

#endif // PROTOCOLDEFS_H
