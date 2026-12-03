#ifndef EB614DEBUGPARSER_H
#define EB614DEBUGPARSER_H

#include "modules/parse/parser/debugstream/multiidframeparser.h"

// ════════════════════════════════════════════════════════════════
//  614E-B 调试数据流解析器 (0x0101/0x0111/0x0131) — 与 DEBUG 并列
//  一个按钮聚合解析三帧；界面显示 0x0101 主轴，导出 3 个 CSV
// ════════════════════════════════════════════════════════════════
class Eb614DebugParser : public MultiIdFrameParser
{
public:
    QString buttonLabel() const override { return QStringLiteral("614E-B调试数据流"); }
    QString category() const override { return QStringLiteral("614E-B调试数据流"); }
    ProtocolID protocolId() const override { return ProtocolID::Eb614_IMU; }

    // 按帧 ID 生成单个 CSV 表头/行（导出 3 个 CSV；实时面板也直接调用）
    static QString csvHeaderFor(ProtocolID pid);
    static QString formatFrameFor(ProtocolID pid, const ParsedFrame &f);

protected:
    bool containsPid(ProtocolID pid) const override { return isEb614Protocol(pid); }
    ProtocolID mainPid() const override { return ProtocolID::Eb614_IMU; }
    QString groupHeader(ProtocolID pid) const override { return csvHeaderFor(pid); }
    QString groupRow(ProtocolID pid, const ParsedFrame &f) const override
    {
        return formatFrameFor(pid, f);
    }
};

#endif // EB614DEBUGPARSER_H
