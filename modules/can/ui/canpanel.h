#ifndef CANPANEL_H
#define CANPANEL_H

#include <QWidget>
#include <QByteArray>
#include <QStringList>
#include <QFile>
#include <QHash>
#include <QList>
#include <memory>
#include "modules/ota/core/otaworker.h"

class CanRealtimeDecoder;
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
class QGroupBox;
class QProgressBar;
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
    void requestOpen(int channelHandle, int baudCode, bool canFd, const QString &fdBitrate);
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

    // OTA 升级（CAN / CANFD，复用当前 PCAN 连接）
    void onOtaBrowseFirmware();
    void onOtaStart();
    void onOtaCancel();
    void onOtaLog(const QString &msg);
    void onOtaPhaseChanged(OtaWorker::Phase phase, const QString &text);
    void onOtaFinished(bool success, const QString &summary);

private:
    void buildUi();
    void refreshChannelList();
    void startWorker();
    void stopWorker();
    void appendLog(const QString &msg);
    void appendRxRow(quint64 rowKey, quint32 id, const QByteArray &data, quint8 msgType,
                     quint64 timestampUs, const QString &parsedText);
    void writeSaveFrame(quint32 id, const QByteArray &data, quint8 msgType,
                        quint64 timestampUs);
    bool flushSaveBuffer();
    void stopSavingWithError(const QString &why);
    QString handleParsedFrame(quint32 id, const QByteArray &data, quint64 timestampUs,
                              quint64 *rowKey);
    void setConnectedState(bool connected);
    bool parseTxId(quint32 *id) const;
    bool parseTxData(QByteArray *data) const;
    void loadQuickCommands();
    void saveQuickCommands();
    void appendQuickCommand(const QString &idText, bool ext, const QString &dataText,
                            const QString &note);
    void applyQuickCommand(int index);
    void saveCurrentQuickCommand();
    void deleteCurrentQuickCommand();
    void flushPendingRows();
    void updateParsedLabel();
    void updateOtaControls();
    void updateOtaFirmwareInfo(const QString &path);

    // 连接
    QGroupBox   *m_connGroup    = nullptr;
    QComboBox   *m_channelCombo = nullptr;
    QComboBox   *m_baudCombo    = nullptr;
    QCheckBox   *m_fdCheck       = nullptr;   // CANFD 模式
    QComboBox   *m_fdBaudCombo   = nullptr;   // CANFD 标称/数据波特率
    QPushButton *m_refreshBtn   = nullptr;
    QPushButton *m_connectBtn   = nullptr;
    QLabel      *m_statusLabel  = nullptr;
    QLabel      *m_driverLabel  = nullptr;

    // 发送
    QGroupBox   *m_txGroup      = nullptr;
    QLineEdit   *m_txIdEdit     = nullptr;
    QComboBox   *m_txTypeCombo  = nullptr;
    QLineEdit   *m_txDataEdit   = nullptr;
    QCheckBox   *m_periodicCheck = nullptr;
    QSpinBox    *m_periodSpin   = nullptr;
    QPushButton *m_sendBtn      = nullptr;
    QComboBox   *m_quickCombo   = nullptr;
    QPushButton *m_quickSaveBtn = nullptr;
    QPushButton *m_quickDelBtn  = nullptr;
    QTimer      *m_periodTimer  = nullptr;

    // 快捷指令列表（每项: id|ext|data）
    QStringList m_quickCommands;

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

    // 实时解析（解析结果直接追加在接收行右侧「解析结果」列）
    QCheckBox    *m_parseCheck      = nullptr;
    QCheckBox    *m_rawRateCheck    = nullptr;   // 勾选=按原始采样率刷新，否则 10Hz
    QLabel       *m_parseCountLabel = nullptr;
    std::unique_ptr<CanRealtimeDecoder> m_decoder;
    QTimer      *m_refreshTimer    = nullptr;   // 默认 10Hz 界面刷新
    struct PendingRow {
        quint64    rowKey = 0;
        quint32    id = 0;
        QByteArray data;
        quint8     msgType = 0;
        quint64    timestampUs = 0;
        QString    parsedText;
    };
    QList<PendingRow> m_pendingRows;
    // 接收表按报文类型（未知帧按 CAN ID）去重，每类只保留最新一行
    QHash<quint64, int> m_rowByKey;
    quint64       m_parsedCount     = 0;
    quint64       m_unknownCount    = 0;

    QThread   *m_thread = nullptr;
    CanWorker *m_worker = nullptr;

    // OTA 升级（CAN / CANFD）：复用 m_worker 的 PCAN 连接
    QLineEdit    *m_otaFwEdit      = nullptr;
    QPushButton  *m_otaBrowseBtn   = nullptr;
    QLabel       *m_otaFwInfoLabel = nullptr;
    QCheckBox    *m_otaAllowNoCrcCheck = nullptr;
    QCheckBox    *m_otaAutoResetCheck  = nullptr;
    QCheckBox    *m_otaScanCheck   = nullptr;   // A3 多设备扫描（仅 CANFD）
    QLineEdit    *m_otaTxIdEdit    = nullptr;
    QLineEdit    *m_otaRxIdEdit    = nullptr;
    QCheckBox    *m_otaExtCheck    = nullptr;
    QPushButton  *m_otaStartBtn    = nullptr;
    QPushButton  *m_otaCancelBtn   = nullptr;
    QProgressBar *m_otaProgress    = nullptr;
    QLabel       *m_otaPhaseLabel  = nullptr;
    QThread      *m_otaThread      = nullptr;
    OtaWorker    *m_otaWorker      = nullptr;
    bool          m_otaRunning     = false;

    // 原始帧保存（录制）
    QFile   m_saveFile;
    bool    m_saving      = false;
    quint64 m_saveFirstTs = 0;    // 保存起始首帧设备时间戳（微秒）
    quint64 m_saveFrames  = 0;    // 本次保存已写入帧数
    QByteArray m_saveBuf;         // 写缓冲：攒批落盘，避免每帧一次 I/O
    QTimer *m_saveFlushTimer = nullptr;  // 保存期间定时把写缓冲刷到文件
    QString m_saveLastError;      // 写失败时的错误信息
    static constexpr int    kSaveFlushMs    = 100;         // 写缓冲最长滞留时间
    static constexpr qint64 kSaveBatchBytes = 64 * 1024;   // 写缓冲批量落盘阈值

    quint64 m_firstTs   = 0;      // 首帧设备时间戳（微秒）
    quint64 m_rxCount   = 0;      // 累计接收帧数
    quint64 m_lastRate  = 0;      // 上一秒的帧数快照
    QHash<quint32, quint64> m_lastIdTs;  // 每个 CAN ID 的上一帧时间戳，用于算数据频率
    bool    m_connected = false;
};

#endif // CANPANEL_H
