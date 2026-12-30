#include "modules/parse/parser/parserbase.h"
#include <QTextStream>
#include <QHash>
#include <algorithm>

// ════════════════════════════════════════════════════════════════
//  丢数统计 — 从「帧内时间戳」判断是否有帧丢失，适用于所有带时间戳的协议
//    各协议的时间字段不同，这里统一换算成毫秒：
//      · 周内毫秒类 → 跨周时补 604800000 ms
//      · AHRS/四元数 timer 实测为毫秒（100Hz 记录步长 10，见 100HZ存储.log）
//      · µs 计数器类 → 2^32 µs 回绕时补 4294967 ms
//      · 秒类（CAN ASC/TRC 行首时间、CAN-RTK 天内秒）→ ×1000
//    正常间隔取相邻间隔的中位数（自适应，不写死帧率），
//    dt > 1.5×间隔 判为丢数，丢帧数 = round(dt/间隔) - 1
//    统计口径（2026-12 修正）：
//      ① 只统计帧数最多的那一种协议，不把 IMU/GNSS/KF 混在一个时间池里比；
//      ② 时间基准跳变（未授时本地计数 → GPS 周内毫秒、设备重启）切段处理，
//         不计入时长与丢帧，单独报告次数。
// ════════════════════════════════════════════════════════════════
static bool frameTimeMs(const ParsedFrame &f, qint64 &ms, bool &usTimer)
{
    usTimer = false;
    switch (f.protocol) {
    case ProtocolID::AHRS_Basic:      ms = qint64(f.ahrsBasic.timer);          return true;
    case ProtocolID::AHRS_Extended:   ms = qint64(f.ahrsExtended.basic.timer); return true;
    case ProtocolID::Quaternion:      ms = qint64(f.quat.timer);               return true;
    case ProtocolID::AG_Data:         ms = f.agData.gpsTime;                   return true;
    case ProtocolID::FusionResult:    ms = f.fusion.gpsWeekSecond;             return true;
    case ProtocolID::Nav_Append:      ms = f.navAppend.gpsWeekMs;              return true;
    case ProtocolID::TiltMeasure:     ms = f.tilt.timestamp;                   return true;
    case ProtocolID::Laser:           ms = f.laser.timestamp;                  return true;
    case ProtocolID::NanfangLaser:    ms = f.nanfangLaser.timestamp;          return true;
    case ProtocolID::ZhdLaser:        ms = f.zhdLaser.timestamp;               return true;
    case ProtocolID::Attitude:        ms = f.attitude.timestamp;               return true;
    case ProtocolID::Quat614P:        ms = f.quat614p.gpsWeekMs;               return true;
    case ProtocolID::Debug_IMU:       ms = f.debugImu.time_gps_ms;             return true;
    case ProtocolID::Debug_GPS:       ms = f.debugGps.itow;                    return true;
    case ProtocolID::Debug_DRTK:      ms = f.debugDrtk.itow;                   return true;
    case ProtocolID::Debug_OD:        ms = f.debugOd.time_gps_ms;              return true;
    case ProtocolID::Eb614_IMU:       ms = f.eb614Imu.time_gps_ms;             return true;
    case ProtocolID::Eb614_GPS:       ms = f.eb614Gps.itow_pos;                return true;
    case ProtocolID::Eb614_KF:        ms = f.eb614Kf.itow;                     return true;
    case ProtocolID::Fs982u_DRTK:     ms = f.fs982uDrtk.itow;                  return true;
    case ProtocolID::Fs982u_KF:       ms = f.fs982uKf.itow;                    return true;
    case ProtocolID::Fs982u_Increment: ms = f.fs982uIncrement.time_gps_ms;     return true;
    case ProtocolID::Tdcp:            ms = qint64(f.tdcp.sow) * 1000;          return true;
    case ProtocolID::Can_RTK:         ms = qint64(f.canRtk.secondsOfDay * 1000.0);  return true;
    case ProtocolID::LsNav_Imu:       ms = f.lsNavImu.timeGpsMs;               return true;
    case ProtocolID::LsNav_Gps:       ms = f.lsNavGps.itow;                    return true;
    case ProtocolID::A3_Imu:          ms = f.a3Imu.gpsWeekMs;                  return true;
    case ProtocolID::Novatel_BestPos: ms = f.novatelBestPos.gpsWeekMs;         return true;
    case ProtocolID::Novatel_PsrVel:  ms = f.novatelPsrVel.gpsWeekMs;          return true;
    case ProtocolID::Tx_Att:          ms = qint64(f.txAtt.ascTime * 1000.0);   return true;
    case ProtocolID::Tx_Gyro:         ms = qint64(f.txGyro.ascTime * 1000.0);  return true;
    case ProtocolID::Tx_Accel:        ms = qint64(f.txAccel.ascTime * 1000.0); return true;
    case ProtocolID::Tx_Sec:          ms = qint64(f.txSec.ascTime * 1000.0);   return true;
    case ProtocolID::Tx_Pos:          ms = qint64(f.txPos.ascTime * 1000.0);   return true;
    case ProtocolID::Tx_Height:       ms = qint64(f.txHeight.ascTime * 1000.0); return true;
    case ProtocolID::Tx_Vel:          ms = qint64(f.txVel.ascTime * 1000.0);   return true;
    case ProtocolID::Tx_Diag:         ms = qint64(f.txDiag.ascTime * 1000.0);  return true;
    case ProtocolID::Im19_Mems:       ms = qRound64(f.im19Mems.timeSec * 1000.0); return true;
    case ProtocolID::Im19_Gnss:       ms = qRound64(f.im19Gnss.timeSec * 1000.0); return true;
    case ProtocolID::Im19_Navi:       ms = qRound64(f.im19Navi.timeSec * 1000.0); return true;
    case ProtocolID::Im19_Nasc:       ms = qRound64(f.im19Nasc.timeSec * 1000.0); return true;
    default: return false;
    }
}

// 单个协议 ID 的丢数统计块；无可统计时间戳时输出为空
static QString gapBlockForPid(ProtocolID pid, const QList<qint64> &raw, bool usTimer)
{
    const int n = raw.size();
    if (n < 2)
        return QString();

    // 剔除坏段：日志撕裂 / 误同步会产生「跳到 0 或 3e9、随后又恢复正常」的时间戳块，
    // 直接参与统计会把时间跨度、丢帧数放大成天文数字。
    // 做法：以「最近一个有效帧」为基准，若某帧偏离基准超过 limit，
    //       就向后找一个能回到基准的帧；两者之间的整段判为坏段剔除。
    //       找不到回归（真实长间隔 / 设备重启）则保留，按其真实回退处理。
    QList<qint64> positive;
    positive.reserve(raw.size());
    for (int i = 1; i < raw.size(); ++i) {
        const qint64 d = raw[i] - raw[i - 1];
        if (d > 0) positive.append(d);
    }
    qint64 baseStep = 0;
    if (!positive.isEmpty()) {
        std::sort(positive.begin(), positive.end());
        baseStep = positive[positive.size() / 2];
    }
    // 合理步长上限：正常步长的 1 万倍；无基准时放宽到 24h
    const qint64 limit = baseStep > 0 ? baseStep * 10000
                                      : qint64(24) * 3600 * 1000;

    const int m = raw.size();
    QList<char> bad(m, 0);
    int dropped = 0;
    int lastGood = 0;
    for (int i = 1; i < m; ++i) {
        if (qAbs(raw[i] - raw[lastGood]) <= limit) {
            lastGood = i;
            continue;
        }
        int j = -1;
        const int scanEnd = qMin(m, i + 2001);   // 坏段一般很短，限 2000 帧内找回归
        for (int k = i + 1; k < scanEnd; ++k) {
            if (qAbs(raw[k] - raw[lastGood]) <= limit) { j = k; break; }
        }
        if (j > 0) {
            for (int t = i; t < j; ++t) {
                if (!bad[t]) { bad[t] = 1; ++dropped; }
            }
            lastGood = j;
            i = j;                    // 回归帧本身有效，循环 ++i 后从 j+1 继续
        } else {
            lastGood = i;             // 真实长间隔或设备重启：保留该帧
        }
    }

    QList<qint64> ts;
    ts.reserve(m - dropped);
    for (int i = 0; i < m; ++i)
        if (!bad[i]) ts.append(raw[i]);

    const int tn = ts.size();
    if (tn < 2)
        return QString();

    // ② 回绕修正 + 分段。
    //    · µs 计数器回绕 / GPS 周回绕 → 直接补偿，仍属同一段
    //    · 其余时间回退、以及小时级正向跳变（未授时本地计数 → GPS 周内毫秒、
    //      设备重启等）→ 切段。这类跳变不是数据丢失，不能计入跨度与丢帧，
    //      否则会出现「时间跨度 457811 s、丢帧 9000 万」这种假结论。
    const qint64 jumpLimit = qint64(3600) * 1000;        // 1 h
    QList<int> segBegin;
    segBegin.reserve(4);
    segBegin.append(0);
    int backCount = 0;      // 时间回退（非回绕）
    int baseJumps = 0;      // 时间基准跳变
    for (int i = 1; i < tn; ++i) {
        const qint64 dt = ts[i] - ts[i - 1];
        if (dt >= 0 && dt < jumpLimit)
            continue;
        if (dt < 0) {
            if (usTimer && -dt < 4500000) {
                ts[i] += 4294967;                       // µs 计数器回绕（2^32 µs）
                continue;
            }
            if (ts[i - 1] >= 600000000 && ts[i] < 5000000) {
                ts[i] += 604800000;                     // GPS 周回绕（前帧确在周界附近）
                continue;
            }
            ++backCount;
        } else {
            ++baseJumps;
        }
        segBegin.append(i);
    }
    const int segCount = segBegin.size();

    // ③ 段内统计：间隔、丢帧、跨度都只在段内累计
    QList<qint64> dts;
    dts.reserve(tn - segCount + 1);
    for (int s = 0; s < segCount; ++s) {
        const int e = (s + 1 < segCount) ? segBegin[s + 1] : tn;
        for (int i = segBegin[s] + 1; i < e; ++i)
            dts.append(ts[i] - ts[i - 1]);
    }
    std::sort(dts.begin(), dts.end());

    const qint64 interval = dts.isEmpty() ? 0 : dts[dts.size() / 2];   // 中位间隔
    qint64 span = 0, maxGap = 0, totalLost = 0;
    int abnormal = 0, validFrames = 0;
    for (int s = 0; s < segCount; ++s) {
        const int b = segBegin[s];
        const int e = (s + 1 < segCount) ? segBegin[s + 1] : tn;
        if (e - b < 2)              // 单帧碎段（撕裂/误同步）不计时长
            continue;
        span += ts[e - 1] - ts[b];
        validFrames += e - b;
        for (int i = b + 1; i < e; ++i) {
            const qint64 dt = ts[i] - ts[i - 1];
            if (dt > maxGap) maxGap = dt;
            if (interval > 0 && dt * 2 > interval * 3) {
                ++abnormal;
                totalLost += (dt + interval / 2) / interval - 1;
            }
        }
    }
    const double hz = span > 0
            ? 1000.0 * qMax(validFrames - 1, 0) / double(span) : 0.0;

    const QString verdict = (interval <= 0)
            ? QStringLiteral("时间戳无变化，无法判定")
            : (totalLost > 0
               ? QStringLiteral("存在丢数")
               : ((baseJumps > 0 || backCount > 0)
                  ? QStringLiteral("无丢帧（存在时间基准跳变/回退）")
                  : QStringLiteral("无丢数，数据完整")));

    return QStringLiteral(
        "────────────────────────────────────────\n"
        "丢数统计（按 %1 帧内时间戳判定）\n"
        "  总帧数     : %2\n"
        "  有效时长   : %3 s\n"
        "  平均帧率   : %4 Hz\n"
        "  正常间隔   : %5 ms（中位数）\n"
        "  最大间隔   : %6 ms\n"
        "  异常间隔   : %7 处\n"
        "  时间基准跳变 : %8 次\n"
        "  时间回退   : %9 次\n"
        "  剔除坏帧   : %10 个\n"
        "  丢帧总数   : %11\n"
        "  结论       : %12\n"
        "────────────────────────────────────────\n")
            .arg(ParserBase::protocolNameStatic(pid))
            .arg(n)
            .arg(span / 1000.0, 0, 'f', 1)
            .arg(hz, 0, 'f', 3)
            .arg(interval)
            .arg(maxGap)
            .arg(abnormal)
            .arg(baseJumps)
            .arg(backCount)
            .arg(dropped)
            .arg(totalLost)
            .arg(verdict);
}

// 生成按协议 ID 分组的丢数统计块（只进显示区，不写 CSV、不进状态栏）
static void gapSummary(const QList<ParsedFrame> &frames, QString &block)
{
    if (frames.size() < 2)
        return;

    QHash<quint16, QList<qint64>> perId;
    QHash<quint16, bool> usFlag;
    QList<quint16> order;
    for (const auto &f : frames) {
        qint64 ms = 0;
        bool us = false;
        if (!frameTimeMs(f, ms, us))
            continue;                       // 该协议没有可用时间戳
        const quint16 key = quint16(f.protocol);
        auto it = perId.find(key);
        if (it == perId.end()) {
            order.append(key);
            perId.insert(key, {});
            usFlag.insert(key, us);
        }
        perId[key].append(ms);
    }

    for (quint16 key : order) {
        const QList<qint64> &raw = perId[key];
        if (raw.size() < 2)
            continue;
        const QString b = gapBlockForPid(ProtocolID(key), raw, usFlag.value(key));
        if (!b.isEmpty())
            block += b;
    }
}

// ════════════════════════════════════════════════════════════════
//  默认统一入口：走「帧解析」路径（标准帧 / CAN / DEBUG 流）
//  外部脚本（凯芯）与深解码（RTCM）子类重写此方法
// ════════════════════════════════════════════════════════════════

// 输出区只保留前 maxFrames 帧的文本行（表头等额外行由 extraHeadLines 指定），
// 完整文本仍留在 fullText 里供「导出」使用。
// 几十万帧一次性灌进 QTextEdit 会在 GUI 线程建几十万个文本块而卡死界面。
static QString firstFramesOnly(const QString &text, int totalFrames,
                               int extraHeadLines, int maxFrames)
{
    if (totalFrames <= maxFrames)
        return text;

    const int keepLines = extraHeadLines + maxFrames;
    qsizetype pos = 0;
    for (int i = 0; i < keepLines; ++i) {
        const qsizetype nl = text.indexOf(QLatin1Char('\n'), pos);
        if (nl < 0)
            return text;              // 行数不足，不截断
        pos = nl + 1;
    }
    return text.left(pos)
         + QStringLiteral("……（仅显示前 %1 帧，共 %2 帧；完整数据请用「导出」保存）……\n")
               .arg(maxFrames).arg(totalFrames);
}

ParseResult ParserBase::parseToResult(const QByteArray &rawData,
                                      const QString &filePath)
{
    Q_UNUSED(filePath);

    // 解析结果输出区最多显示 200 帧
    constexpr int kMaxDisplayFrames = 200;

    ParseResult result;
    result.protocolId = protocolId();
    result.frames = parse(rawData);
    result.hasCsvHeader = !csvHeader().isEmpty();

    QString text;
    QTextStream s(&text);
    if (result.hasCsvHeader) {
        s << csvHeader();
        for (const auto &f : result.frames)
            s << formatFrame(f);
    } else {
        for (const auto &f : result.frames) {
            s << QStringLiteral("[#%1] %2\n")
                 .arg(f.offsetInFile)
                 .arg(formatFrame(f));
        }
    }
    s.flush();

    if (text.isEmpty())
        text = QStringLiteral("（无匹配帧）\n");

    int crcErr = 0;
    for (const auto &f : result.frames) {
        if (!f.crcOk)
            ++crcErr;
    }

    result.fullText = text;   // 完整内容（导出用）
    result.displayText = firstFramesOnly(text, result.frames.size(),
                                         result.hasCsvHeader ? 1 : 0,
                                         kMaxDisplayFrames);
    result.infoText = QStringLiteral("帧:%1 (CRC错:%2)")
                          .arg(result.frames.size()).arg(crcErr);

    // 解析完成后追加丢数统计：只进显示区，导出文本 fullText 保持纯净
    QString block;
    gapSummary(result.frames, block);
    if (!block.isEmpty())
        result.displayText += QLatin1Char('\n') + block;

    return result;
}

ParseResult ParserBase::groupedParseResult(
        const QList<ParsedFrame> &frames,
        ProtocolID resultPid,
        const QList<ProtocolID> &order,
        QString (*headerFn)(ProtocolID),
        QString (*formatFn)(ProtocolID, const ParsedFrame &))
{
    constexpr int kMaxDisplayFrames = 200;

    ParseResult result;
    result.protocolId = resultPid;
    result.frames = frames;
    result.hasCsvHeader = false;

    QHash<quint16, int> counts;
    counts.reserve(16);
    for (const auto &f : frames)
        ++counts[quint16(f.protocol)];

    QList<ProtocolID> pids;
    for (ProtocolID p : order) {
        if (counts.value(quint16(p)) > 0)
            pids.append(p);
    }
    for (const auto &f : frames) {
        if (!pids.contains(f.protocol))
            pids.append(f.protocol);
    }

    QString fullText;
    QString displayText;
    int shownRows = 0;
    bool truncated = false;

    for (ProtocolID pid : pids) {
        const int cnt = counts.value(quint16(pid));
        const QString header = headerFn ? headerFn(pid) : QString();
        const QString blockHead = QStringLiteral("\n===== %1 (%2 帧) =====\n")
                                      .arg(protocolNameStatic(pid)).arg(cnt);
        fullText += blockHead;
        fullText += header;
        if (!truncated) {
            displayText += blockHead;
            displayText += header;
        }
        for (const auto &f : frames) {
            if (f.protocol != pid)
                continue;
            const QString row = formatFn ? formatFn(pid, f) : QString();
            fullText += row;
            if (shownRows < kMaxDisplayFrames) {
                displayText += row;
                ++shownRows;
            } else {
                truncated = true;
            }
        }
    }

    if (fullText.isEmpty())
        fullText = QStringLiteral("（无匹配帧）\n");

    if (frames.isEmpty()) {
        displayText = fullText;
    } else if (truncated) {
        displayText += QStringLiteral(
            "……（仅显示前 %1 帧，共 %2 帧；完整数据请用「导出」保存）……\n")
            .arg(kMaxDisplayFrames).arg(frames.size());
    } else {
        displayText = fullText;
    }

    int crcErr = 0;
    for (const auto &f : frames) {
        if (!f.crcOk)
            ++crcErr;
    }

    result.fullText = fullText;
    result.displayText = displayText;
    result.infoText = QStringLiteral("帧:%1 (CRC错:%2)")
                          .arg(frames.size()).arg(crcErr);

    // 丢数统计只按协议 ID 汇总到显示区
    QString gap;
    gapSummary(frames, gap);
    if (!gap.isEmpty())
        result.displayText += QLatin1Char('\n') + gap;

    return result;
}

QString ParserBase::protocolNameStatic(ProtocolID pid)
{
    return QString::fromUtf8(protocolName(pid));
}

QString ParserBase::rtkStatusName(uint8_t s)
{
    switch (s) {
        // NMEA/组合导航融合帧(0x0166)及CAN-RTK 使用的定位质量码
        case 0: return QStringLiteral("未定位");
        case 1: return QStringLiteral("单点");
        case 2: return QStringLiteral("伪距差分");
        case 4: return QStringLiteral("固定解");
        case 5: return QStringLiteral("浮点解");
        // UM982 原始定位状态码，用于 NAV_APPEND(0x0167) 的 GNSS/双天线定位状态
        case 16: return QStringLiteral("单点定位");
        case 17: return QStringLiteral("伪距差分定位");
        case 34: return QStringLiteral("浮点解");
        case 50: return QStringLiteral("固定解");
        default: return QString::number(s);
    }
}

QString ParserBase::formatAttValid(uint8_t v)
{
    QStringList parts;
    if (v & 0x01) parts << QStringLiteral("姿态有效");
    if (v & 0x02) parts << QStringLiteral("RTK有效");
    if (v & 0x04) parts << QStringLiteral("已收敛");
    if (v & 0x08) parts << QStringLiteral("已初始化");

    if (parts.isEmpty()) return QStringLiteral("0x%1").arg(v, 0, 16);
    return QStringLiteral("0x%1[%2]").arg(v, 0, 16).arg(parts.join(','));
}

QString ParserBase::formatStatusFlags(uint32_t flags)
{
    QStringList parts;
    if (flags & 0x0001) parts << QStringLiteral("RTK有效");
    if (flags & 0x0002) parts << QStringLiteral("PPS有效");
    if (flags & 0x0004) parts << QStringLiteral("已初始化");
    if (flags & 0x0008) parts << QStringLiteral("前轮转角有效");
    if (flags & 0x0010) parts << QStringLiteral("已收敛");
    if (flags & 0x0020) parts << QStringLiteral("前轮陀螺有效");
    if (flags & 0x0040) parts << QStringLiteral("方向盘电机有效");

    uint8_t dir = (flags >> 7) & 0x03;
    if (dir == 1) parts << QStringLiteral("前进");
    else if (dir == 2) parts << QStringLiteral("后退");

    if (parts.isEmpty()) return QStringLiteral("0x%1").arg(flags, 0, 16);
    return QStringLiteral("0x%1[%2]").arg(flags, 0, 16).arg(parts.join(','));
}
