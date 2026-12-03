#ifndef PARSEPANEL_H
#define PARSEPANEL_H

#include <QWidget>
#include <QPushButton>
#include <QByteArray>
#include <QList>
#include <QString>
#include "modules/parse/parser/parserbase.h"

class ParserBase;
class QFutureWatcherBase;

namespace Ui { class ParsePanel; }

class ParsePanel : public QWidget
{
    Q_OBJECT

public:
    explicit ParsePanel(QWidget *parent = nullptr);
    ~ParsePanel() override;

signals:

private slots:
    void onLoadFileClicked();
    void onProtocolComboActivated(int index);
    void onExportClicked();
    void onClearClicked();
    void onNewCodeClicked();
    void onDownsampleClicked();

private:
    void setupProtocolCombo();
    void updateFileInfo();
    void setComboEnabled(bool enabled);
    // 彻底释放上一次解析占用的内存（含容器 capacity，避免残留）
    void releaseParsedData();
    static ParseResult doParse(int protocolIndex, bool skipCrc,
                               const QByteArray &rawData,
                               const QString &filePath);

    // ── 导出分流（onExportClicked 的各分支）──
    void exportAimrtBags();
    void exportKaixinCsv();
    // 按帧 ID 列表拆分导出多个 CSV（DEBUG / 614E-B / 原极CAN / 原极CAN调试共用）
    void exportGroupedFrames(const QString &dialogTitle,
                             const QString &emptyHint,
                             const QList<ProtocolID> &pids,
                             const QList<QString> &names,
                             QString (*headerFn)(ProtocolID),
                             QString (*formatFn)(ProtocolID, const ParsedFrame &));
    void exportDefaultText();

    Ui::ParsePanel *ui;
    QByteArray       m_rawData;
    QString          m_filePath;
    QString          m_cachedFullText;
    QString          m_cachedCsvPath;    // 凯芯等外部生成的 CSV 路径
    ProtocolID       m_activeProtocolId = ProtocolID::Unknown;
    QList<ParsedFrame> m_cachedFrames;
    bool             m_cachedHasCsv = false;  // 当前解析结果是否为 CSV
    QList<int>       m_comboToParser;  // 下拉项索引 → 工厂解析器索引（分类头/占位项为 -1）
    bool m_parsing = false;
    bool m_recoveredFromText = false;   // 本次加载是否还原了「文本化保存」的日志
};

#endif // PARSEPANEL_H
