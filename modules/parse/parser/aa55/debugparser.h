#ifndef DEBUGPARSER_H
#define DEBUGPARSER_H

#include "modules/parse/parser/parserbase.h"

// ════════════════════════════════════════════════════════════════
//  DEBUG 数据解析器（AA55 容器下的调试 ID 集合）
//  · 单一入口：扫描 AA55 流，识别并解析数据里出现的 DEBUG 帧
//    （AG 0x0051~0x0056、614E-B 0x0101/0x0111/0x0131、982U 0x0112/0x0151/0x0160/0x0106）
//  · 按帧 ID 分组展示；丢包统计只在显示区按 ID 汇总
// ════════════════════════════════════════════════════════════════
class DebugParser : public ParserBase
{
public:
    QString buttonLabel() const override { return QStringLiteral("DEBUG数据"); }
    QString category() const override { return QStringLiteral("AA55协议"); }
    ProtocolID protocolId() const override { return ProtocolID::Debug_IMU; }

    QList<ParsedFrame> parse(const QByteArray &rawData) override;

    QString formatFrame(const ParsedFrame &f) const override
    {
        return formatFrameFor(f.protocol, f);
    }

    // 多 ID 分组输出，无单一 CSV 表头
    QString csvHeader() const override { return QString(); }

    ParseResult parseToResult(const QByteArray &rawData,
                              const QString &filePath) override;

    // 按帧 ID 生成 CSV 表头/行（导出与实时面板共用）
    static QString csvHeaderFor(ProtocolID pid);
    static QString formatFrameFor(ProtocolID pid, const ParsedFrame &f);

    // DEBUG 帧的输出顺序（同时用于导出文件名/顺序）
    static const QList<ProtocolID> &pidOrder();
};

#endif // DEBUGPARSER_H
