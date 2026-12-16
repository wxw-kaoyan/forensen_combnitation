#ifndef CANREALTIMEDECODER_H
#define CANREALTIMEDECODER_H

#include "modules/parse/parser/core/protocoldefs.h"
#include "modules/parse/parser/can/canblfparser.h"
#include "modules/parse/parser/can/a3parser.h"
#include "modules/parse/parser/can/txcanparser.h"
#include <QByteArray>
#include <QList>
#include <cstring>

// ════════════════════════════════════════════════════════════════
//  CAN 协议族实时逐帧解码器（供 CAN 通讯页复用）
//  · CAN ID 末字节为设备地址，统一只比较高 24 位报文类型
//  · 覆盖全部 CAN 报文：CAN-RTK、GNSS/IMU/参数、IMULOG、A3 CANFD、
//    姿态/陀螺/加表/周内秒/经纬度/高程/速度
//  · 多帧报文在内部按包序号缓存，凑齐后输出一条 ParsedFrame
// ════════════════════════════════════════════════════════════════
class CanRealtimeDecoder
{
public:
    CanRealtimeDecoder() = default;

    // 按报文类型归类：忽略设备地址（末字节），多包报文按包序号细分
    static ProtocolID classifyCanId(uint32_t canId, uint8_t packetIdx)
    {
        const uint32_t grp = canId & 0xFFFFFF00u;
        if (grp == 0x1CEBFF00u)
            return ProtocolID::Can_RTK;
        if (grp == 0x1CFF9B00u) {
            if (packetIdx >= 1 && packetIdx <= 3)   return ProtocolID::LsNav_Imu;
            if (packetIdx >= 4 && packetIdx <= 11)  return ProtocolID::LsNav_Gps;
            if (packetIdx >= 12 && packetIdx <= 14) return ProtocolID::LsNav_Param;
            return ProtocolID::LsNav_Gps;
        }
        if (grp == 0x1FFFFF00u)
            return ProtocolID::LsImuLog;
        if (canId == 0x272u)
            return ProtocolID::A3_Imu;
        return TxCanParser::classifyByCanId(canId);
    }

    static bool isKnownCanId(uint32_t canId)
    {
        return classifyCanId(canId, 0) != ProtocolID::Unknown;
    }

    void reset()
    {
        std::memset(m_rtkHas, 0, sizeof(m_rtkHas));
        m_rtkN = 0;
        std::memset(m_imuLogHas, 0, sizeof(m_imuLogHas));
        m_imuLogN = 0;
        std::memset(m_lsImuHas, 0, sizeof(m_lsImuHas));
        m_lsImuN = 0;
        std::memset(m_lsGpsHas, 0, sizeof(m_lsGpsHas));
        m_lsGpsN = 0;
        std::memset(m_lsParamHas, 0, sizeof(m_lsParamHas));
        m_lsParamN = 0;
    }

    QList<ParsedFrame> feed(uint32_t canId, const QByteArray &data, double ts = 0.0)
    {
        QList<ParsedFrame> out;
        if (data.size() < 8)
            return out;

        const uint8_t *d = reinterpret_cast<const uint8_t *>(data.constData());
        const uint32_t grp = canId & 0xFFFFFF00u;

        // CAN-RTK（0x1CEBFFxx）：5×8B 组一历元
        if (grp == 0x1CEBFF00u) {
            const int idx = d[0];
            if (idx < 1 || idx > 5)
                return out;
            const int slot = idx - 1;
            if (!m_rtkHas[slot]) { m_rtkHas[slot] = true; ++m_rtkN; }
            std::memcpy(m_rtkBuf[slot], d, 8);
            if (slot == 0) m_rtkId = canId;
            if (m_rtkN == 5) {
                uint8_t merged[40];
                for (int i = 0; i < 5; ++i)
                    std::memcpy(merged + i * 8, m_rtkBuf[i], 8);
                ParsedFrame f;
                std::memset(&f, 0, sizeof(f));
                f.protocol = ProtocolID::Can_RTK;
                f.frameId = static_cast<uint16_t>(ProtocolID::Can_RTK);
                f.payloadLength = 40;
                f.canId = m_rtkId;
                f.crcOk = true;
                f.canRtk = CanBlfParser::decodeRtkData(merged);
                out.append(f);
                std::memset(m_rtkHas, 0, sizeof(m_rtkHas));
                m_rtkN = 0;
            }
            return out;
        }

        // DEBUG 导航数据流（0x1CFF9Bxx）：包 1~3 IMU / 4~11 GNSS / 12~14 参数
        if (grp == 0x1CFF9B00u) {
            const int idx = d[0];
            auto fill = [canId, d](CanBlfParser::CanFrame &fr) {
                std::memset(&fr, 0, sizeof(fr));
                fr.id = canId & 0x1FFFFFFFu;
                std::memcpy(fr.data, d, 8);
            };
            if (idx >= 1 && idx <= 3) {
                const int s = idx - 1;
                if (!m_lsImuHas[s]) { m_lsImuHas[s] = true; ++m_lsImuN; }
                fill(m_lsImuBuf[s]);
                if (m_lsImuN == 3) {
                    ParsedFrame f;
                    std::memset(&f, 0, sizeof(f));
                    f.protocol = ProtocolID::LsNav_Imu;
                    f.frameId = static_cast<uint16_t>(ProtocolID::LsNav_Imu);
                    f.payloadLength = 24;
                    f.canId = m_lsImuBuf[0].id;
                    f.crcOk = true;
                    f.lsNavImu = CanBlfParser::decodeLsNavImu(m_lsImuBuf);
                    out.append(f);
                    std::memset(m_lsImuHas, 0, sizeof(m_lsImuHas));
                    m_lsImuN = 0;
                }
            } else if (idx >= 4 && idx <= 11) {
                const int s = idx - 4;
                if (!m_lsGpsHas[s]) { m_lsGpsHas[s] = true; ++m_lsGpsN; }
                fill(m_lsGpsBuf[s]);
                if (m_lsGpsN == 8) {
                    ParsedFrame f;
                    std::memset(&f, 0, sizeof(f));
                    f.protocol = ProtocolID::LsNav_Gps;
                    f.frameId = static_cast<uint16_t>(ProtocolID::LsNav_Gps);
                    f.payloadLength = 64;
                    f.canId = m_lsGpsBuf[0].id;
                    f.crcOk = true;
                    f.lsNavGps = CanBlfParser::decodeLsNavGps(m_lsGpsBuf);
                    out.append(f);
                    std::memset(m_lsGpsHas, 0, sizeof(m_lsGpsHas));
                    m_lsGpsN = 0;
                }
            } else if (idx >= 12 && idx <= 14) {
                const int s = idx - 12;
                if (!m_lsParamHas[s]) { m_lsParamHas[s] = true; ++m_lsParamN; }
                fill(m_lsParamBuf[s]);
                if (m_lsParamN == 3) {
                    ParsedFrame f;
                    std::memset(&f, 0, sizeof(f));
                    f.protocol = ProtocolID::LsNav_Param;
                    f.frameId = static_cast<uint16_t>(ProtocolID::LsNav_Param);
                    f.payloadLength = 24;
                    f.canId = m_lsParamBuf[0].id;
                    f.crcOk = true;
                    f.lsNavParam = CanBlfParser::decodeLsNavParam(m_lsParamBuf);
                    out.append(f);
                    std::memset(m_lsParamHas, 0, sizeof(m_lsParamHas));
                    m_lsParamN = 0;
                }
            }
            return out;
        }

        // 排查数据帧（0x1FFFFFxx）：6×8B 组一条记录
        if (grp == 0x1FFFFF00u) {
            const int idx = d[0];
            if (idx < 1 || idx > 6)
                return out;
            const int slot = idx - 1;
            if (!m_imuLogHas[slot]) { m_imuLogHas[slot] = true; ++m_imuLogN; }
            std::memcpy(m_imuLogBuf[slot], d, 8);
            if (slot == 0) m_imuLogId = canId;
            if (m_imuLogN == 6) {
                uint8_t merged[48];
                for (int i = 0; i < 6; ++i)
                    std::memcpy(merged + i * 8, m_imuLogBuf[i], 8);
                ParsedFrame f;
                std::memset(&f, 0, sizeof(f));
                f.protocol = ProtocolID::LsImuLog;
                f.frameId = static_cast<uint16_t>(ProtocolID::LsImuLog);
                f.payloadLength = 48;
                f.canId = m_imuLogId;
                f.crcOk = true;
                f.lsImuLog = CanBlfParser::decodeLsImuLog(merged);
                out.append(f);
                std::memset(m_imuLogHas, 0, sizeof(m_imuLogHas));
                m_imuLogN = 0;
            }
            return out;
        }

        // A3 CANFD IMU（0x272，64B）
        if (canId == 0x272u && data.size() >= 64) {
            ParsedFrame f;
            std::memset(&f, 0, sizeof(f));
            f.protocol = ProtocolID::A3_Imu;
            f.frameId = 0x272;
            f.payloadLength = 64;
            f.canId = canId;
            f.crcOk = true;
            f.a3Imu = A3Parser::decodeA3(d);
            out.append(f);
            return out;
        }

        // 其余 CAN 报文（姿态/陀螺/加表/周内秒/经纬度/高程/速度）
        const ProtocolID pid = TxCanParser::classifyByCanId(canId);
        if (pid == ProtocolID::Unknown)
            return out;
        uint8_t frameData[8];
        std::memcpy(frameData, d, 8);
        ParsedFrame f;
        std::memset(&f, 0, sizeof(f));
        f.protocol = pid;
        f.frameId = static_cast<uint16_t>(canId & 0xFFFFu);
        f.payloadLength = 8;
        f.canId = canId;
        f.crcOk = true;
        if (!TxCanParser::decodeFrame(pid, frameData, ts, f))
            return out;
        out.append(f);
        return out;
    }

private:
    bool     m_rtkHas[5] = {};
    uint8_t  m_rtkBuf[5][8] = {};
    int      m_rtkN = 0;
    uint32_t m_rtkId = 0;

    bool     m_imuLogHas[6] = {};
    uint8_t  m_imuLogBuf[6][8] = {};
    int      m_imuLogN = 0;
    uint32_t m_imuLogId = 0;

    bool     m_lsImuHas[3] = {};
    CanBlfParser::CanFrame m_lsImuBuf[3] = {};
    int      m_lsImuN = 0;

    bool     m_lsGpsHas[8] = {};
    CanBlfParser::CanFrame m_lsGpsBuf[8] = {};
    int      m_lsGpsN = 0;

    bool     m_lsParamHas[3] = {};
    CanBlfParser::CanFrame m_lsParamBuf[3] = {};
    int      m_lsParamN = 0;
};

#endif // CANREALTIMEDECODER_H
