#ifndef CANPARSER_H
#define CANPARSER_H

#include "modules/parse/parser/parserbase.h"

// ════════════════════════════════════════════════════════════════
//  CAN 协议解析器（唯一入口「CAN协议」）
//  · 输入：BLF 二进制 / CAN 文本日志（逗号日志、TRC、ASC）/ A3 文本日志
//  · CAN ID 末字节是设备地址（9A/9B/C4…），只按报文类型高位分发：
//      CAN981 RTK、原极/菲曼 CAN 调试 NAVDATA、IMULOG、表9~表15、A3 CANFD 0x272
//  · 输出按报文类型分组，每类 CSV 首列为 CAN ID；丢包统计只在显示区按类型汇总
// ════════════════════════════════════════════════════════════════
class CanParser : public ParserBase
{
public:
    QString buttonLabel() const override { return QStringLiteral("CAN协议"); }
    QString category() const override { return QStringLiteral("CAN协议"); }
    ProtocolID protocolId() const override { return ProtocolID::Can_RTK; }

    QList<ParsedFrame> parse(const QByteArray &rawData) override;

    QString formatFrame(const ParsedFrame &f) const override
    {
        return formatFrameFor(f.protocol, f);
    }

    QString csvHeader() const override { return QString(); }

    ParseResult parseToResult(const QByteArray &rawData,
                              const QString &filePath) override;

    static QString csvHeaderFor(ProtocolID pid);
    static QString formatFrameFor(ProtocolID pid, const ParsedFrame &f);
    static const QList<ProtocolID> &pidOrder();
};

#endif // CANPARSER_H
