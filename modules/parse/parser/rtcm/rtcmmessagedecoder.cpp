#include "modules/parse/parser/rtcm/rtcmmessagedecoder.h"

#include <QMap>
#include <QTextStream>
#include <QStringList>
#include <QVector>
#include <algorithm>
#include <cmath>

namespace {

constexpr double kCLight   = 299792458.0;
constexpr double kRangeMs  = kCLight * 0.001;      // 1 ms 光程 (m)
constexpr double kP2_10    = 1.0 / 1024.0;
constexpr double kP2_24    = 1.0 / 16777216.0;
constexpr double kP2_29    = 1.0 / 536870912.0;

// GLONASS 时（UTC+3h，日+日内秒）→ GPST 周内秒：减 3 h 再加 GPS-UTC 闰秒
constexpr double kGloToGps = -10800.0 + 18.0;

// ── 位读取器（RTCM 为大端位序）──
struct BitReader {
    const uint8_t *data = nullptr;
    int nbits = 0;
    int pos   = 0;
    bool ok   = true;

    BitReader(const QByteArray &b)
        : data(reinterpret_cast<const uint8_t *>(b.constData())), nbits(b.size() * 8) {}

    quint32 u(int n)
    {
        if (n <= 0)
            return 0;
        if (pos + n > nbits) { ok = false; pos = nbits; return 0; }
        quint32 v = 0;
        for (int i = 0; i < n; ++i) {
            const int bit = pos + i;
            v = (v << 1) | ((data[bit >> 3] >> (7 - (bit & 7))) & 1u);
        }
        pos += n;
        return v;
    }

    // 有符号（二进制补码）
    qint32 s(int n)
    {
        const quint32 v = u(n);
        if (!ok || n <= 0 || n >= 32)
            return qint32(v);
        const quint32 signBit = 1u << (n - 1);
        return (v & signBit) ? qint32(v | ~((1u << n) - 1u)) : qint32(v);
    }

    void skip(int n)
    {
        pos += n;
        if (pos > nbits) { ok = false; pos = nbits; }
    }
};

// ── 系统判定（按消息号段）──
char sysOfMessage(uint16_t type)
{
    if (type >= 1071 && type <= 1077) return 'G';
    if (type >= 1081 && type <= 1087) return 'R';
    if (type >= 1091 && type <= 1097) return 'E';
    if (type >= 1101 && type <= 1107) return 'S';
    if (type >= 1111 && type <= 1117) return 'J';
    if (type >= 1121 && type <= 1127) return 'C';
    return 0;
}

// ── 一个信号的属性 ──
struct SigInfo {
    int    band = 0;      // 1/2/3 → 输出槽位 0/1/2；0 = 不输出
    double freq = 0.0;    // 载波频率 (Hz)；0 = 未知（GLONASS 频分）
    QString code;         // 如 "1C"、"5Q"
};

// 按 RINEX 频段把信号归到 3 个槽位：
//   band1: L1 / G1 / E1 / B1I / SBAS-L1
//   band2: L2 / G2 / E5b / B2I
//   band3: L5 / G3 / E5a / B3I
SigInfo signalInfo(char sys, int id)
{
    SigInfo si;
    si.code = QString::number(id);        // 未知 ID 先填数字，查到再覆盖

    switch (sys) {
    case 'G':
    case 'J': {
        static const double kL1 = 1575.42e6, kL2 = 1227.60e6, kL5 = 1176.45e6;
        switch (id) {
            case 2:  si = {1, kL1, "1C"}; break;
            case 3:  si = {1, kL1, "1P"}; break;
            case 4:  si = {1, kL1, "1W"}; break;
            case 5:  si = {1, kL1, "1Y"}; break;
            case 6:  si = {1, kL1, "1M"}; break;
            case 8:  si = {2, kL2, "2C"}; break;
            case 9:  si = {2, kL2, "2P"}; break;
            case 10: si = {2, kL2, "2W"}; break;
            case 11: si = {2, kL2, "2Y"}; break;
            case 12: si = {2, kL2, "2M"}; break;
            case 15: si = {2, kL2, "2S"}; break;
            case 16: si = {2, kL2, "2L"}; break;
            case 17: si = {2, kL2, "2X"}; break;
            case 22: si = {3, kL5, "5I"}; break;
            case 23: si = {3, kL5, "5Q"}; break;
            case 24: si = {3, kL5, "5X"}; break;
            case 30: si = {1, kL1, "1S"}; break;
            case 31: si = {1, kL1, "1L"}; break;
            case 32: si = {1, kL1, "1X"}; break;
            default: break;
        }
        break;
    }
    case 'R': {
        // 频分多址：波长随卫星频点号变化，MSM4 不携带，相位留空
        switch (id) {
            case 2:  si = {1, 0.0, "1C"}; break;
            case 3:  si = {1, 0.0, "1P"}; break;
            case 8:  si = {2, 0.0, "2C"}; break;
            case 9:  si = {2, 0.0, "2P"}; break;
            case 11: si = {3, 0.0, "3I"}; break;
            case 12: si = {3, 0.0, "3Q"}; break;
            case 13: si = {3, 0.0, "3X"}; break;
            default: break;
        }
        break;
    }
    case 'E': {
        static const double kE1 = 1575.42e6, kE5b = 1207.14e6, kE5a = 1176.45e6;
        switch (id) {
            case 2:  si = {1, kE1,  "1C"}; break;
            case 3:  si = {1, kE1,  "1A"}; break;
            case 4:  si = {1, kE1,  "1B"}; break;
            case 5:  si = {1, kE1,  "1X"}; break;
            case 6:  si = {1, kE1,  "1Z"}; break;
            case 15: si = {2, kE5b, "7Q"}; break;
            case 16: si = {2, kE5b, "7I"}; break;
            case 17: si = {2, kE5b, "7X"}; break;
            case 22: si = {3, kE5a, "5I"}; break;
            case 23: si = {3, kE5a, "5Q"}; break;
            case 24: si = {3, kE5a, "5X"}; break;
            default: break;          // E6 / E5 AltBOC 不进 3 槽
        }
        break;
    }
    case 'C': {
        static const double kB1I = 1561.098e6, kB2I = 1207.14e6, kB3I = 1268.52e6;
        switch (id) {
            case 2:  si = {1, kB1I, "1I"}; break;
            case 3:  si = {1, kB1I, "1Q"}; break;
            case 4:  si = {1, kB1I, "1X"}; break;
            case 8:  si = {3, kB3I, "6I"}; break;
            case 9:  si = {3, kB3I, "6Q"}; break;
            case 10: si = {3, kB3I, "6X"}; break;
            case 14: si = {2, kB2I, "7I"}; break;
            case 15: si = {2, kB2I, "7Q"}; break;
            case 16: si = {2, kB2I, "7X"}; break;
            default: break;          // B1C / B2a 不进 3 槽
        }
        break;
    }
    case 'S': {
        static const double kL1 = 1575.42e6, kL5 = 1176.45e6;
        switch (id) {
            case 2:  si = {1, kL1, "1C"}; break;
            case 22: si = {3, kL5, "5I"}; break;
            case 23: si = {3, kL5, "5Q"}; break;
            case 24: si = {3, kL5, "5X"}; break;
            default: break;
        }
        break;
    }
    default:
        break;
    }
    return si;
}

// RTCM 卫星号 → RINEX 卫星号（'S' 按 RINEX 习惯 +19，即 S20 起）
int rinexPrn(char sys, int id)
{
    if (sys == 'S')
        return id + 19;
    return id;
}

} // namespace

// ════════════════════════════════════════════════════════════════
//  历元归并
// ════════════════════════════════════════════════════════════════
RtcmObsEpoch *RtcmObsDecoder::epochFor(double tow)
{
    // 各系统换算到 GPST 后有几十毫秒差异，按 0.5 s 容差归并
    for (int i = m_epochs.size() - 1; i >= 0 && i >= m_epochs.size() - 4; --i) {
        if (std::fabs(m_epochs[i].tow - tow) < 0.5)
            return &m_epochs[i];
    }
    RtcmObsEpoch e;
    e.tow = tow;
    m_epochs.append(e);
    return &m_epochs.last();
}

void RtcmObsDecoder::mergeSat(RtcmObsEpoch &epoch, const RtcmSatObs &sat)
{
    for (auto &s : epoch.sats) {
        if (s.sys == sat.sys && s.prn == sat.prn) {
            for (int f = 0; f < 3; ++f) {
                if (sat.P[f] != 0.0) { s.P[f] = sat.P[f]; s.code[f] = sat.code[f]; }
                if (sat.L[f] != 0.0)   s.L[f] = sat.L[f];
                if (sat.D[f] != 0.0)   s.D[f] = sat.D[f];
                if (sat.S[f] != 0)     s.S[f] = sat.S[f];
            }
            return;
        }
    }
    epoch.sats.append(sat);
}

// ════════════════════════════════════════════════════════════════
//  MSM4 解码
// ════════════════════════════════════════════════════════════════
bool RtcmObsDecoder::decodeMsm4(const RtcmFrame &f, RtcmObsEpoch &epoch)
{
    const char sys = sysOfMessage(f.messageType);
    if (sys == 0)
        return false;

    BitReader br(f.payload);

    const uint16_t type = uint16_t(br.u(12));
    br.skip(12);                        // 测站 ID
    if (sys == 'R') {
        const quint32 dow = br.u(3);
        const double tod  = br.u(27) * 0.001;
        epoch.tow = dow * 86400.0 + tod + kGloToGps;
    } else {
        double tow = br.u(30) * 0.001;
        if (sys == 'C')
            tow += 14.0;                // BDT → GPST
        epoch.tow = tow;
    }

    const quint32 sync = br.u(1);
    br.skip(3 + 7 + 2 + 2 + 1 + 3);     // IODS / 保留 / 钟参数 / 平滑

    // 卫星掩码 64 bit
    QList<int> sats;
    for (int j = 1; j <= 64; ++j)
        if (br.u(1))
            sats.append(j);

    // 信号掩码 32 bit
    QList<int> sigs;
    for (int j = 1; j <= 32; ++j)
        if (br.u(1))
            sigs.append(j);

    const int nsat = sats.size();
    const int nsig = sigs.size();
    if (nsat == 0 || nsig == 0 || nsat * nsig > 64)   // 与 RTKLIB 同一合理性门限
        return false;

    // 单元格掩码（数据按「置位单元格」压缩存放，ord 给出压缩后的序号）
    QVector<bool> cell(nsat * nsig);
    QVector<int>  ord(nsat * nsig, -1);
    int ncell = 0;
    for (int i = 0; i < nsat * nsig; ++i) {
        cell[i] = br.u(1) != 0;
        if (cell[i])
            ord[i] = ncell++;
    }
    if (!br.ok || ncell == 0)
        return false;

    // 卫星级粗伪距：8 bit 整毫秒 + 10 bit 小数
    QVector<double> r(nsat, 0.0);
    for (int j = 0; j < nsat; ++j) {
        const quint32 v = br.u(8);
        if (v != 255)
            r[j] = v * kRangeMs;
    }
    for (int j = 0; j < nsat; ++j) {
        const quint32 v = br.u(10);
        if (r[j] != 0.0)
            r[j] += v * kP2_10 * kRangeMs;
    }

    // 信号级：伪距 15 bit、相位 22 bit、锁定时 4 bit、半周 1 bit、载噪比 6 bit
    QVector<double> pr(ncell, -1e16), cp(ncell, -1e16);
    QVector<int>    snr(ncell, 0);
    for (int j = 0; j < ncell; ++j) {
        const qint32 v = br.s(15);
        if (v != -16384)
            pr[j] = v * kP2_24 * kRangeMs;
    }
    for (int j = 0; j < ncell; ++j) {
        const qint32 v = br.s(22);
        if (v != -2097152)
            cp[j] = v * kP2_29 * kRangeMs;
    }
    br.skip(ncell * 4);                 // 锁定时
    br.skip(ncell * 1);                 // 半周模糊
    for (int j = 0; j < ncell; ++j)
        snr[j] = int(br.u(6));

    if (!br.ok)
        return false;

    // 组装：每个频段取信号 ID 最小者（对应表内顺序，与 RTKLIB 默认优先级一致）
    QVector<int> slotSig(nsat * 3, 0);  // 每颗星每槽位选中的信号 ID
    QVector<int> slotIdx(nsat * 3, -1); // 对应 pr/cp/snr 的压缩下标
    for (int i = 0; i < nsat; ++i) {
        for (int k = 0; k < nsig; ++k) {
            const int cellPos = i * nsig + k;
            if (!cell[cellPos])
                continue;
            const SigInfo si = signalInfo(sys, sigs[k]);
            if (si.band < 1 || si.band > 3)
                continue;
            const int slot = si.band - 1;
            if (slotIdx[i * 3 + slot] < 0 || sigs[k] < slotSig[i * 3 + slot]) {
                slotSig[i * 3 + slot] = sigs[k];
                slotIdx[i * 3 + slot] = ord[cellPos];
            }
        }
    }

    for (int i = 0; i < nsat; ++i) {
        if (r[i] == 0.0)                // 无粗伪距，整星不可用
            continue;

        RtcmSatObs sat;
        sat.sys = QChar(QLatin1Char(sys));
        sat.prn = rinexPrn(sys, sats[i]);

        bool any = false;
        for (int slot = 0; slot < 3; ++slot) {
            const int ci = slotIdx[i * 3 + slot];
            if (ci < 0)
                continue;
            const SigInfo si = signalInfo(sys, slotSig[i * 3 + slot]);

            if (pr[ci] > -1e12) {
                sat.P[slot]     = r[i] + pr[ci];
                sat.code[slot]  = si.code;
                any = true;
            }
            if (cp[ci] > -1e12 && si.freq > 0.0) {
                const double wl = kCLight / si.freq;
                sat.L[slot] = (r[i] + cp[ci]) / wl;      // 米 → 周
                any = true;
            }
            sat.S[slot] = snr[ci];                       // dBHz
        }
        if (any)
            mergeSat(epoch, sat);
    }

    Q_UNUSED(type);
    Q_UNUSED(sync);
    return true;
}

// ════════════════════════════════════════════════════════════════
//  入口
// ════════════════════════════════════════════════════════════════
QList<RtcmObsEpoch> RtcmObsDecoder::decode(const QList<RtcmFrame> &frames)
{
    m_epochs.clear();

    for (const RtcmFrame &f : frames) {
        // 只处理 MSM4；MSM5/7 与星历等暂不支持（结构不同，避免误解码）
        switch (f.messageType) {
            case 1074: case 1084: case 1094:
            case 1104: case 1114: case 1124: {
                RtcmObsEpoch tmp;
                if (!decodeMsm4(f, tmp))
                    continue;
                RtcmObsEpoch *ep = epochFor(tmp.tow);
                for (const auto &s : tmp.sats)
                    mergeSat(*ep, s);
                break;
            }
            default:
                break;
        }
    }

    // 排序：历元按时间，卫星按系统+号
    std::sort(m_epochs.begin(), m_epochs.end(),
              [](const RtcmObsEpoch &a, const RtcmObsEpoch &b) { return a.tow < b.tow; });
    for (auto &ep : m_epochs) {
        std::sort(ep.sats.begin(), ep.sats.end(), [](const RtcmSatObs &a, const RtcmSatObs &b) {
            if (a.sys != b.sys) return a.sys < b.sys;
            return a.prn < b.prn;
        });
    }
    return m_epochs;
}

QString RtcmObsDecoder::satId(const RtcmSatObs &o)
{
    return QStringLiteral("%1%2").arg(o.sys).arg(o.prn, 2, 10, QLatin1Char('0'));
}

QString RtcmObsDecoder::messageSummary(const QList<RtcmFrame> &frames)
{
    QMap<uint16_t, int> cnt;
    for (const RtcmFrame &f : frames)
        ++cnt[f.messageType];

    QStringList parts;
    for (auto it = cnt.constBegin(); it != cnt.constEnd(); ++it) {
        parts << QStringLiteral("%1×%2").arg(it.key()).arg(it.value());
    }
    return parts.join(QLatin1Char(' '));
}

QString RtcmObsDecoder::toRinexText(const QList<RtcmObsEpoch> &epochs)
{
    if (epochs.isEmpty())
        return QStringLiteral("（无有效观测值）\n");

    QString out;
    QTextStream s(&out);

    int totalObs = 0;
    for (const auto &ep : epochs) totalObs += ep.sats.size();

    s << QStringLiteral("═══════════════════════════════════════════════════════════\n");
    s << QStringLiteral("  RTCM 3.x 深解码 — 观测值（自研解码器）\n");
    s << QStringLiteral("  历元数: %1   卫星观测总数: %2\n").arg(epochs.size()).arg(totalObs);
    s << QStringLiteral("  时间基准: MSM 不含日期，仅给出 GPS 周内秒\n");
    s << QStringLiteral("═══════════════════════════════════════════════════════════\n");

    for (const auto &ep : epochs) {
        s << QStringLiteral("\n> TOW %1  sat=%2\n")
                 .arg(ep.tow, 0, 'f', 4)
                 .arg(ep.sats.size());

        for (const auto &o : ep.sats) {
            s << satId(o);
            for (int f = 0; f < 3; ++f) {
                const QString blank = QStringLiteral("                    ");
                if (o.P[f] != 0.0) {
                    s << QStringLiteral("  %1").arg(o.P[f], 14, 'f', 3)
                      << QStringLiteral(" %1").arg(o.code[f].isEmpty() ? QStringLiteral("--")
                                                                      : o.code[f]);
                } else {
                    s << blank << QStringLiteral(" --");
                }
                if (o.L[f] != 0.0)
                    s << QStringLiteral("  %1").arg(o.L[f], 14, 'f', 3);
                else
                    s << blank;
                if (o.S[f] != 0)
                    s << QStringLiteral("  %1").arg(o.S[f]);
            }
            s << QStringLiteral("\n");
        }
    }

    s.flush();
    return out;
}

QString RtcmObsDecoder::toCsvText(const QList<RtcmObsEpoch> &epochs)
{
    if (epochs.isEmpty())
        return QStringLiteral("（无有效观测值）\n");

    QString out;
    QTextStream s(&out);

    s << QStringLiteral("GPS周内秒,卫星,"
                        "P1(m),码1,L1(cyc),S1(dBHz),"
                        "P2(m),码2,L2(cyc),S2(dBHz),"
                        "P3(m),码3,L3(cyc),S3(dBHz)\n");

    for (const auto &ep : epochs) {
        for (const auto &o : ep.sats) {
            s << QString::number(ep.tow, 'f', 3) << QLatin1Char(',') << satId(o);
            for (int f = 0; f < 3; ++f) {
                s << QLatin1Char(',') << (o.P[f] != 0.0 ? QString::number(o.P[f], 'f', 3) : QString())
                  << QLatin1Char(',') << o.code[f]
                  << QLatin1Char(',') << (o.L[f] != 0.0 ? QString::number(o.L[f], 'f', 3) : QString())
                  << QLatin1Char(',') << (o.S[f] != 0 ? QString::number(o.S[f]) : QString());
            }
            s << QLatin1Char('\n');
        }
    }

    s.flush();
    return out;
}
