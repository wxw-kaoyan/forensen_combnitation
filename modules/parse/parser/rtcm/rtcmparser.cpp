#include "modules/parse/parser/rtcm/rtcmparser.h"

// ════════════════════════════════════════════════════════════════
//  CRC-24Q 查找表（运行时生成，避免 256 行硬编码）
//  多项式: x^24+x^23+x^18+x^17+x^14+x^11+x^10+x^7+x^6+x^5+x^4+x^3+x+1
//          = 0x1864CFB，初值 0，无终异或
// ════════════════════════════════════════════════════════════════
static const uint32_t *crc24qTable()
{
    static uint32_t table[256];
    static bool built = false;
    if (!built) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i << 16;
            for (int k = 0; k < 8; ++k) {
                c <<= 1;
                if (c & 0x1000000u)
                    c ^= 0x1864CFBu;
            }
            table[i] = c & 0xFFFFFFu;
        }
        built = true;
    }
    return table;
}

uint32_t computeRtcmCrc24Q(const uint8_t *data, int len)
{
    const uint32_t *tab = crc24qTable();
    uint32_t crc = 0;
    for (int i = 0; i < len; ++i)
        crc = ((crc << 8) & 0xFFFFFFu) ^ tab[(crc >> 16) ^ data[i]];
    return crc;
}

// ════════════════════════════════════════════════════════════════
//  消息类型名称（显示用）
// ════════════════════════════════════════════════════════════════
const char *rtcmMessageName(uint16_t msgType)
{
    switch (msgType) {
        case 1005: return "基准站坐标";
        case 1006: return "基准站坐标(含天线高)";
        case 1019: return "GPS星历";
        case 1020: return "GLONASS星历";
        case 1033: return "接收机/天线描述";
        case 1042: return "BDS星历";
        case 1044: return "QZSS星历";
        case 1045: return "Galileo F/NAV星历";
        case 1046: return "Galileo I/NAV星历";
        case 1074: return "GPS MSM4";
        case 1075: return "GPS MSM5";
        case 1077: return "GPS MSM7";
        case 1084: return "GLONASS MSM4";
        case 1085: return "GLONASS MSM5";
        case 1087: return "GLONASS MSM7";
        case 1094: return "Galileo MSM4";
        case 1097: return "Galileo MSM7";
        case 1104: return "SBAS MSM4";
        case 1114: return "QZSS MSM4";
        case 1124: return "BDS MSM4";
        case 1125: return "BDS MSM5";
        case 1127: return "BDS MSM7";
        default:   return "其他";
    }
}

// ════════════════════════════════════════════════════════════════
//  帧同步 / 长度 / 校验
// ════════════════════════════════════════════════════════════════
int RtcmParser::findNextFrame(const QByteArray &data, int startPos)
{
    const int size = data.size();
    for (int i = startPos; i < size; ++i) {
        if (static_cast<uint8_t>(data[i]) == kRtcmPreamble)
            return i;
    }
    return -1;
}

uint16_t RtcmParser::extractPayloadLength(const uint8_t *header)
{
    // header[0]=preamble, header[1] 低 2 bit 是长度高 2 bit, header[2] 是低 8 bit
    return static_cast<uint16_t>((header[1] & 0x03) << 8) | header[2];
}

uint16_t RtcmParser::extractMessageType(const uint8_t *payload)
{
    // payload 前 12 bit 为消息号（大端）
    return static_cast<uint16_t>(static_cast<uint16_t>(payload[0]) << 4) | (payload[1] >> 4);
}

bool RtcmParser::isFrameComplete(const uint8_t *p, int availableBytes)
{
    if (availableBytes < kRtcmHeaderSize)
        return false;
    const int total = kRtcmHeaderSize + extractPayloadLength(p) + kRtcmCrcSize;
    return availableBytes >= total;
}

RtcmFrame RtcmParser::parseOneFrame(const uint8_t *p, int /*availableBytes*/, int fileOffset)
{
    RtcmFrame frame;
    frame.offsetInFile  = fileOffset;
    frame.payloadLength = extractPayloadLength(p);

    const uint8_t *payload = p + kRtcmHeaderSize;
    frame.messageType = extractMessageType(payload);
    frame.payload     = QByteArray(reinterpret_cast<const char *>(payload),
                                   static_cast<int>(frame.payloadLength));

    // CRC 覆盖 preamble + length(2) + payload
    const int crcInputLen = kRtcmHeaderSize + frame.payloadLength;
    frame.crcExpected = computeRtcmCrc24Q(p, crcInputLen);

    const uint8_t *crcPtr = p + crcInputLen;
    frame.crcReceived = (static_cast<uint32_t>(crcPtr[0]) << 16)
                      | (static_cast<uint32_t>(crcPtr[1]) << 8)
                      |  static_cast<uint32_t>(crcPtr[2]);
    frame.crcOk = (frame.crcReceived == frame.crcExpected);

    return frame;
}

QList<RtcmFrame> RtcmParser::parseAll(const QByteArray &data, bool skipCrc) const
{
    QList<RtcmFrame> results;
    const int size = data.size();

    // 上限保护：正常日志不会有 5 万帧以上，超出说明是误同步
    static const int kMaxFrames = 50000;

    int pos = 0;
    while (pos < size && results.size() < kMaxFrames) {
        const int frameStart = findNextFrame(data, pos);
        if (frameStart < 0)
            break;

        const uint8_t *p = reinterpret_cast<const uint8_t *>(data.constData()) + frameStart;
        const int remaining = size - frameStart;

        if (!isFrameComplete(p, remaining)) {
            pos = frameStart + 1;          // 半包/假头：逐字节重同步
            continue;
        }

        RtcmFrame frame = parseOneFrame(p, remaining, frameStart);
        const int totalLen = kRtcmHeaderSize + frame.payloadLength + kRtcmCrcSize;

        if (frame.crcOk || skipCrc) {
            results.append(frame);
            pos = frameStart + totalLen;
        } else {
            pos = frameStart + 1;          // CRC 错：可能是假头，重新找同步
        }
    }
    return results;
}
