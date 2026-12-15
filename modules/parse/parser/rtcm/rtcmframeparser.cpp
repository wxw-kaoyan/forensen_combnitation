#include "modules/parse/parser/rtcm/rtcmframeparser.h"
#include "modules/parse/parser/rtcm/rtcmmessagedecoder.h"

#include <QStringList>

// ════════════════════════════════════════════════════════════════
//  RtcmFrameParser
//  帧层：RtcmParser（同步/CRC-24Q）
//  消息层：RtcmObsDecoder（MSM4 自研解码）
// ════════════════════════════════════════════════════════════════

QString RtcmFrameParser::formatDeepDecode(const QByteArray &rawData)
{
    RtcmParser frameParser;
    const QList<RtcmFrame> frames = frameParser.parseAll(rawData, false);
    if (frames.isEmpty())
        return QString();

    RtcmObsDecoder decoder;
    const QList<RtcmObsEpoch> epochs = decoder.decode(frames);
    if (epochs.isEmpty())
        return QString();

    return RtcmObsDecoder::toRinexText(epochs);
}

ParseResult RtcmFrameParser::parseToResult(const QByteArray &rawData, const QString &filePath)
{
    Q_UNUSED(filePath);

    ParseResult result;
    result.protocolId = protocolId();

    RtcmParser frameParser;
    const QList<RtcmFrame> frames = frameParser.parseAll(rawData, false);

    RtcmObsDecoder decoder;
    const QList<RtcmObsEpoch> epochs = decoder.decode(frames);

    if (epochs.isEmpty()) {
        result.displayText = QStringLiteral("（RTCM 深解码：未发现有效观测值数据）\n");
        result.fullText    = result.displayText;
        result.infoText    = QStringLiteral("RTCM深解码:0历元（帧%1）").arg(frames.size());
        return result;
    }

    const QString fullText = RtcmObsDecoder::toRinexText(epochs);
    result.fullText = fullText;

    // 大结果只显示头尾，避免界面卡顿
    const QStringList lines = fullText.split(QLatin1Char('\n'));
    if (lines.size() <= 210) {
        result.displayText = fullText;
    } else {
        QStringList disp;
        for (int i = 0; i < 200 && i < lines.size(); ++i)
            disp.append(lines[i]);
        disp.append(QStringLiteral("\n  ... (省略 %1 行) ...\n").arg(lines.size() - 210));
        for (int i = qMax(200, lines.size() - 10); i < lines.size(); ++i)
            disp.append(lines[i]);
        result.displayText = disp.join(QLatin1Char('\n'));
    }

    result.infoText = QStringLiteral("RTCM深解码:%1历元（帧%2: %3）")
                          .arg(epochs.size())
                          .arg(frames.size())
                          .arg(RtcmObsDecoder::messageSummary(frames));

    return result;
}
