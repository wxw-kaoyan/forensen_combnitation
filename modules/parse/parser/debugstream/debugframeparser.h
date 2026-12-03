#ifndef DEBUGFRAMEPARSER_H
#define DEBUGFRAMEPARSER_H

#include "modules/parse/parser/debugstream/multiidframeparser.h"

// ════════════════════════════════════════════════════════════════
//  DEBUG 调试数据流解析器 (0x51~0x56) — 与 CAN/RTCM 并列
//  一次性解析所有调试帧；界面只显示 0x51 主轴，导出 6 个 CSV
// ════════════════════════════════════════════════════════════════
class DebugFrameParser : public MultiIdFrameParser
{
public:
    QString buttonLabel() const override { return QStringLiteral("AG调试数据流"); }
    QString category() const override { return QStringLiteral("AG调试数据流"); }
    ProtocolID protocolId() const override { return ProtocolID::Debug_IMU; }

    // 按帧 ID 生成单个 CSV 表头/行（导出 6 个 CSV；实时面板也直接调用）
    static QString csvHeaderFor(ProtocolID pid);
    static QString formatFrameFor(ProtocolID pid, const ParsedFrame &f);

protected:
    bool containsPid(ProtocolID pid) const override { return isDebugProtocol(pid); }
    ProtocolID mainPid() const override { return ProtocolID::Debug_IMU; }
    QString groupHeader(ProtocolID pid) const override { return csvHeaderFor(pid); }
    QString groupRow(ProtocolID pid, const ParsedFrame &f) const override
    {
        return formatFrameFor(pid, f);
    }
};

#endif // DEBUGFRAMEPARSER_H
