#include "modules/parse/parser/can/canparser.h"
#include "modules/parse/parser/can/canblfparser.h"
#include "modules/parse/parser/can/canrtkparser.h"
#include "modules/parse/parser/can/lsnavparser.h"
#include "modules/parse/parser/can/lsimulogparser.h"
#include "modules/parse/parser/can/txcanparser.h"
#include "modules/parse/parser/can/a3parser.h"

// ════════════════════════════════════════════════════════════════
//  CanParser — 统一 CAN 协议族解析器
// ════════════════════════════════════════════════════════════════

const QList<ProtocolID> &CanParser::pidOrder()
{
    static const QList<ProtocolID> order = {
        ProtocolID::Can_RTK,
        ProtocolID::LsNav_Imu, ProtocolID::LsNav_Gps, ProtocolID::LsNav_Param,
        ProtocolID::LsImuLog,
        ProtocolID::Tx_Att, ProtocolID::Tx_Gyro, ProtocolID::Tx_Accel,
        ProtocolID::Tx_Sec, ProtocolID::Tx_Pos, ProtocolID::Tx_Height, ProtocolID::Tx_Vel,
        ProtocolID::Tx_Diag,
        ProtocolID::A3_Imu
    };
    return order;
}

QList<ParsedFrame> CanParser::parse(const QByteArray &rawData)
{
    QList<ParsedFrame> out;
    if (rawData.isEmpty()) return out;

    const bool isBlf = rawData.startsWith("LOGG");

    // 原极系 CAN 日志（BLF 或 逗号分隔文本日志）
    CanBlfParser blf;
    int canFrames = 0, validGroups = 0;
    out += blf.parseBlfFile(rawData, canFrames, validGroups);
    out += blf.parseLsNav(rawData, canFrames, validGroups);
    out += blf.parseLsImuLog(rawData, canFrames, validGroups);

    if (!isBlf) {
        // 文本 CAN 日志：TRC/ASC（表9~表15）与 A3 0x272 文本日志
        TxCanParser tx;
        out += tx.parse(rawData);
        A3Parser a3;
        out += a3.parse(rawData);
    }
    return out;
}

ParseResult CanParser::parseToResult(const QByteArray &rawData,
                                     const QString &filePath)
{
    Q_UNUSED(filePath);
    const QList<ParsedFrame> frames = parse(rawData);
    return groupedParseResult(frames, protocolId(), pidOrder(),
                              &CanParser::csvHeaderFor,
                              &CanParser::formatFrameFor);
}

QString CanParser::csvHeaderFor(ProtocolID pid)
{
    switch (pid) {
    case ProtocolID::Can_RTK:    return CanRtkParser().csvHeader();
    case ProtocolID::LsNav_Imu:
    case ProtocolID::LsNav_Gps:
    case ProtocolID::LsNav_Param: return LsNavParser::csvHeaderFor(pid);
    case ProtocolID::LsImuLog:   return LsImuLogParser().csvHeader();
    case ProtocolID::A3_Imu:     return A3Parser().csvHeader();
    case ProtocolID::Tx_Att:
    case ProtocolID::Tx_Gyro:
    case ProtocolID::Tx_Accel:
    case ProtocolID::Tx_Sec:
    case ProtocolID::Tx_Pos:
    case ProtocolID::Tx_Height:
    case ProtocolID::Tx_Vel:
    case ProtocolID::Tx_Diag:    return TxCanParser::csvHeaderFor(pid);
    default: return QString();
    }
}

QString CanParser::formatFrameFor(ProtocolID pid, const ParsedFrame &f)
{
    switch (pid) {
    case ProtocolID::Can_RTK:    return CanRtkParser().formatFrame(f);
    case ProtocolID::LsNav_Imu:
    case ProtocolID::LsNav_Gps:
    case ProtocolID::LsNav_Param: return LsNavParser::formatFrameFor(pid, f);
    case ProtocolID::LsImuLog:   return LsImuLogParser().formatFrame(f);
    case ProtocolID::A3_Imu:     return A3Parser().formatFrame(f);
    case ProtocolID::Tx_Att:
    case ProtocolID::Tx_Gyro:
    case ProtocolID::Tx_Accel:
    case ProtocolID::Tx_Sec:
    case ProtocolID::Tx_Pos:
    case ProtocolID::Tx_Height:
    case ProtocolID::Tx_Vel:
    case ProtocolID::Tx_Diag:    return TxCanParser::formatFrameFor(pid, f);
    default: return QString();
    }
}
