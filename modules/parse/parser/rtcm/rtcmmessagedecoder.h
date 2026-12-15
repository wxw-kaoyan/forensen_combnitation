#ifndef RTCMMESSAGEDECODER_H
#define RTCMMESSAGEDECODER_H

#include "modules/parse/parser/rtcm/rtcmparser.h"

#include <QList>
#include <QString>
#include <QChar>

// ════════════════════════════════════════════════════════════════
//  RTCM 3.x 消息层解码（自研，不依赖任何第三方 GNSS 库）
//
//  支持：MSM4 观测值（1074/1084/1094/1104/1114/1124）
//        其余消息（星历/测站坐标/描述符）只统计、不解析
//
//  频点槽位统一按「频段」排列，与系统无关：
//    槽0 = 第1频段  GPS L1 / GLO G1 / GAL E1 / BDS B1I / SBAS L1
//    槽1 = 第2频段  GPS L2 / GLO G2 / GAL E5b / BDS B2I / QZS L2
//    槽2 = 第3频段  GPS L5 / GLO G3 / GAL E5a / BDS B3I / QZS L5
//
//  说明：
//   · MSM4 不含多普勒，D 恒为 0；
//   · GLONASS 为 FDMA，载波波长取决于卫星频点号，MSM4 不携带该信息，
//     因此 GLO 只输出伪距与载噪比，载波相位留空（与 RTKLIB 行为一致）；
//   · MSM 消息不带日期，只能还原「GPS 周内秒」。
// ════════════════════════════════════════════════════════════════

struct RtcmSatObs {
    QChar   sys;            // 'G' 'R' 'E' 'J' 'C' 'S'
    int     prn = 0;        // RINEX 卫星号
    double  P[3] = {0, 0, 0};   // 伪距 (m)，0 = 无观测
    double  L[3] = {0, 0, 0};   // 载波相位 (cyc)，0 = 无观测
    double  D[3] = {0, 0, 0};   // 多普勒 (Hz)，MSM4 恒 0
    int     S[3] = {0, 0, 0};   // 载噪比 (dBHz)
    QString code[3];            // 信号标识，如 "1C" "2W" "5Q"
};

struct RtcmObsEpoch {
    double tow = 0.0;                   // GPS 周内秒
    QList<RtcmSatObs> sats;
};

class RtcmObsDecoder
{
public:
    // 输入帧层结果，输出按历元归并的观测值（不可用消息自动跳过）
    QList<RtcmObsEpoch> decode(const QList<RtcmFrame> &frames);

    // RINEX 观测量文本（历元行以 '>' 开头）
    static QString toRinexText(const QList<RtcmObsEpoch> &epochs);

    // 简化 CSV（每行一条卫星观测，三频段 P/码/L/S）
    static QString toCsvText(const QList<RtcmObsEpoch> &epochs);

    // 消息类型统计，如 "1074×425 1084×425 1005×43"
    static QString messageSummary(const QList<RtcmFrame> &frames);

    static QString satId(const RtcmSatObs &o);   // "G01" "C07"

private:
    // 解码一条 MSM4，成功返回 true
    bool decodeMsm4(const RtcmFrame &f, RtcmObsEpoch &epoch);

    // 把卫星观测并入对应历元（按 tow 归并，容差 0.5 s）
    RtcmObsEpoch *epochFor(double tow);
    void mergeSat(RtcmObsEpoch &epoch, const RtcmSatObs &sat);

    QList<RtcmObsEpoch> m_epochs;
};

#endif // RTCMMESSAGEDECODER_H
