#ifndef CANPANEL_H
#define CANPANEL_H

#include <QWidget>
#include <QByteArray>
#include <QStringList>
#include <QFile>

class QComboBox;
class QLineEdit;
class QPushButton;
class QCheckBox;
class QSpinBox;
class QLabel;
class QTableWidget;
class QTextEdit;
class QTimer;
class QThread;
class CanWorker;

// ════════════════════════════════════════════════════════════════
//  CanPanel — 「CAN通讯」页面
//  基于 common/PcanConnection：通道/波特率选择、连接/断开、
//  单帧与周期发送、实时接收列表、发送/接收日志。
// ════════════════════════════════════════════════════════════════
class CanPanel : public QWidget
{
    Q_OBJECT
public:
    explicit CanPanel(QWidget *parent = nullptr);
    ~CanPanel() override;

signals:
    void requestOpen(int channelHandle, int baudCode);
    void requestClose();
    void requestSend(quint32 id, const QByteArray &data, bool extended);

private slots:
    void onRefreshChannels();
    void onConnectClicked();
    void onSendClicked();
    void onPeriodicToggled(bool checked);
    void onConnected();
    void onDisconnected();
    void onFrameReceived(quint32 id, const QByteArray &data,
                         quint8 msgType, quint64 timestampUs);
    void onLog(const QString &msg);
    void onError(const QString &msg);
    void onClearRx();
    void onSaveClicked();
    void updateRate();
    void refreshParsedTable();

private:
    void buildUi();
    void refreshChannelList();
    void startWorker();
    void stopWorker();
    void appendLog(const QString &msg);
    void appendRxRow(quint32 id, const QByteArray &data, quint8 msgType,
                     quint64 timestampUs);
    void writeSaveFrame(quint32 id, const QByteArray &data, quint8 msgType,
                        quint64 timestampUs);
    void handleParsedFrame(quint32 id, const QByteArray &data, quint64 timestampUs);
    void setConnectedState(bool connected);
    bool parseTxId(quint32 *id) const;
    bool parseTxData(QByteArray *data) const;

    // 连接
    QComboBox   *m_channelCombo = nullptr;
    QComboBox   *m_baudCombo    = nullptr;
    QPushButton *m_refreshBtn   = nullptr;
    QPushButton *m_connectBtn   = nullptr;
    QLabel      *m_statusLabel  = nullptr;
    QLabel      *m_driverLabel  = nullptr;

    // 发送
    QLineEdit   *m_txIdEdit     = nullptr;
    QComboBox   *m_txTypeCombo  = nullptr;
    QLineEdit   *m_txDataEdit   = nullptr;
    QCheckBox   *m_periodicCheck = nullptr;
    QSpinBox    *m_periodSpin   = nullptr;
    QPushButton *m_sendBtn      = nullptr;
    QTimer      *m_periodTimer  = nullptr;

    // 接收
    QCheckBox   *m_pauseCheck   = nullptr;
    QCheckBox   *m_scrollCheck  = nullptr;
    QPushButton *m_clearBtn     = nullptr;
    QPushButton *m_saveBtn      = nullptr;
    QLabel      *m_countLabel   = nullptr;
    QLabel      *m_rateLabel    = nullptr;
    QTableWidget *m_rxTable     = nullptr;
    QTimer      *m_rateTimer    = nullptr;

    QTextEdit   *m_logEdit      = nullptr;

    // 实时解析（同星/原极 CAN，7 类最新值）
    enum { kParseRows = 7 };
    QCheckBox    *m_parseCheck      = nullptr;
    QLabel       *m_parseCountLabel = nullptr;
    QTableWidget *m_parseTable      = nullptr;
    QTimer       *m_parseTimer      = nullptr;
    quint64       m_parsedCount     = 0;
    quint64       m_unknownCount    = 0;
    bool          m_parsedValid[kParseRows] = {};
    quint32       m_parsedId[kParseRows]    = {};
    quint64       m_parsedN[kParseRows]     = {};
    QStringList   m_parsedValues[kParseRows];

    QThread   *m_thread = nullptr;
    CanWorker *m_worker = nullptr;

    // 原始帧保存（录制）
    QFile   m_saveFile;
    bool    m_saving      = false;
    quint64 m_saveFirstTs = 0;    // 保存起始首帧设备时间戳（微秒）
    quint64 m_saveFrames  = 0;    // 本次保存已写入帧数

    quint64 m_firstTs   = 0;      // 首帧设备时间戳（微秒）
    quint64 m_rxCount   = 0;      // 累计接收帧数
    quint64 m_lastRate  = 0;      // 上一秒的帧数快照
    bool    m_connected = false;
};

#endif // CANPANEL_H
