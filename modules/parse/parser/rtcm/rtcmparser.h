#ifndef RTCMPARSER_H
#define RTCMPARSER_H

#include <QByteArray>
#include <QList>
#include <QString>
#include <cstdint>

// ════════════════════════════════════════════════════════════════
//  RTCM 3.x 帧层（同步 / 长度 / CRC-24Q）
//  帧格式: 0xD3 | [6bit reserved + 10bit length] | payload | CRC-24Q(3B)
//  只做帧切分与校验，消息内容解码见 rtcmmessagedecoder.h
// ════════════════════════════════════════════════════════════════

static constexpr uint8_t kRtcmPreamble   = 0xD3;
static constexpr int     kRtcmHeaderSize = 3;   // preamble + reserved + length
static constexpr int     kRtcmCrcSize    = 3;   // CRC-24Q

// 一帧 RTCM 的帧层信息（不含 payload 解包结果）
struct RtcmFrame {
    int      offsetInFile = 0;
    uint16_t messageType  = 0;      // 12-bit 消息类型（1074/1084/…）
    uint16_t payloadLength = 0;     // 变长数据字节数
    uint32_t crcReceived  = 0;      // 收到的 CRC-24Q
    uint32_t crcExpected  = 0;      // 计算的 CRC-24Q
    bool     crcOk        = false;
    QByteArray payload;             // 消息内容（解码用）
};

// CRC-24Q（多项式 0x864CFB，初值 0），输入含 preamble 与 length
uint32_t computeRtcmCrc24Q(const uint8_t *data, int len);

// 常见 RTCM 消息类型名称
const char *rtcmMessageName(uint16_t msgType);

class RtcmParser
{
public:
    // 扫描全部 RTCM 帧；skipCrc=true 时保留 CRC 错帧
    QList<RtcmFrame> parseAll(const QByteArray &data, bool skipCrc = false) const;

    static int  findNextFrame(const QByteArray &data, int startPos = 0);
    static bool isFrameComplete(const uint8_t *p, int availableBytes);
    static RtcmFrame parseOneFrame(const uint8_t *p, int availableBytes, int fileOffset);
    static uint16_t extractMessageType(const uint8_t *payload);
    static uint16_t extractPayloadLength(const uint8_t *header);
};

#endif // RTCMPARSER_H
