#ifndef PARSERFACTORY_H
#define PARSERFACTORY_H

#include "modules/parse/parser/parserbase.h"
#include "modules/parse/parser/aa55/frameprotocolparser.h"
#include "modules/parse/parser/aa55/protocolregistry.h"
#include "modules/parse/parser/aa55/debugparser.h"
#include "modules/parse/parser/rtcm/rtcmframeparser.h"
#include "modules/parse/parser/can/canparser.h"
#include "modules/parse/parser/serial/novatelparser.h"
#include "modules/parse/parser/serial/epsonparser.h"
#include "modules/parse/parser/serial/ahrsaa5parser.h"
#include "modules/parse/parser/serial/im19parser.h"
#include "modules/parse/parser/external/kaixinframeparser.h"
#include "modules/parse/parser/external/aimrtbagparser.h"
#include <QList>

// ════════════════════════════════════════════════════════════════
//  解析器工厂 — 按协议族组织：AA55 / 串口协议 / CAN / RTCM / 外部解析
//  （同族解析器连续排列，面板据此生成分类分组）
// ════════════════════════════════════════════════════════════════
class ParserFactory
{
public:
    static QList<ParserBase*> createAll()
    {
        QList<ParserBase*> result;
        // AA55 协议族：标准单协议入口 + 统一 DEBUG 数据入口
        for (const auto &desc : protocolRegistry())
            result.append(new FrameProtocolParser(desc));
        result.append(new DebugParser);
        // CAN 协议族（唯一入口）
        result.append(new CanParser);
        // 串口/厂商专有协议
        result.append(new NovatelBestPosParser);
        result.append(new NovatelPsrVelParser);
        result.append(new NovatelBestXyzParser);
        result.append(new EpsonParser);
        result.append(new AhrsAa5Parser);
        result.append(new Im19MemsParser);
        result.append(new Im19GnssParser);
        result.append(new Im19NaviParser);
        result.append(new Im19NascParser);
        // RTCM 协议族
        result.append(new RtcmFrameParser);
        // 外部脚本/非帧格式解析
        result.append(new KaixinFrameParser);
        result.append(new AimrtBagParser);
        return result;
    }
};

#endif // PARSERFACTORY_H
