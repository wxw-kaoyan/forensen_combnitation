#ifndef MULTIIDFRAMEPARSER_H
#define MULTIIDFRAMEPARSER_H

#include "modules/parse/parser/parserbase.h"
#include "modules/parse/parser/core/frameparser.h"

// ════════════════════════════════════════════════════════════════
//  MultiIdFrameParser — 「一个入口 → 多帧 ID」调试数据流解析器基类
//  适用：AG(0x51~0x56)、614E-B(0x0101/0x0111/0x0131)
//  公共逻辑：parse() 全量切帧后按 containsPid() 过滤；
//            formatFrame()/csvHeader() 只输出主轴，其余帧留给按 ID 导出。
//  子类只需提供 pid 范围、主轴，以及每组的表头/行格式。
// ════════════════════════════════════════════════════════════════
class MultiIdFrameParser : public ParserBase
{
public:
    QList<ParsedFrame> parse(const QByteArray &rawData) override
    {
        FrameParser fp;
        const QList<ParsedFrame> all = fp.parseAll(rawData, m_skipCrc);
        QList<ParsedFrame> filtered;
        for (const auto &f : all) {
            if (containsPid(f.protocol))
                filtered.append(f);
        }
        return filtered;
    }

    // 界面只显示主轴（其余 ID 不显示，但仍留在 frames 中供导出）
    QString formatFrame(const ParsedFrame &f) const override
    {
        if (f.protocol != mainPid())
            return QString();
        return groupRow(f.protocol, f);
    }

    // 默认 CSV 表头 = 主轴
    QString csvHeader() const override { return groupHeader(mainPid()); }

protected:
    virtual bool containsPid(ProtocolID pid) const = 0;
    virtual ProtocolID mainPid() const = 0;
    virtual QString groupHeader(ProtocolID pid) const = 0;
    virtual QString groupRow(ProtocolID pid, const ParsedFrame &f) const = 0;
};

#endif // MULTIIDFRAMEPARSER_H
