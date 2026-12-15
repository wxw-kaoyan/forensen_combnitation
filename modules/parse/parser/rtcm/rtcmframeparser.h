#ifndef RTCMFRAMEPARSER_H
#define RTCMFRAMEPARSER_H

#include "modules/parse/parser/parserbase.h"

// ════════════════════════════════════════════════════════════════
//  RTCM 3.x 解析器
// ════════════════════════════════════════════════════════════════
class RtcmFrameParser : public ParserBase
{
public:
    QString buttonLabel() const override { return QStringLiteral("RTCM 3.x"); }
    QString category() const override { return QStringLiteral("RTCM协议"); }
    ProtocolID protocolId() const override { return ProtocolID::Unknown; }

    QList<ParsedFrame> parse(const QByteArray &) override { return {}; }
    QString formatFrame(const ParsedFrame &) const override { return {}; }

    // 深解码路径（非帧解析），重写统一入口
    ParseResult parseToResult(const QByteArray &rawData, const QString &filePath) override;

    static QString formatDeepDecode(const QByteArray &rawData);
};

#endif // RTCMFRAMEPARSER_H
