#ifndef OTAPANEL_H
#define OTAPANEL_H

#include <QWidget>
#include "modules/ota/core/otaworker.h"

class CommTool;
class QLineEdit;
class QPushButton;
class QCheckBox;
class QProgressBar;
class QLabel;
class QTextEdit;
class QThread;

// ════════════════════════════════════════════════════════════════
//  OtaPanel — 串口 OTA 升级面板（位于串口助手「附加功能」页签）
//  链路固定为串口，直接复用串口助手主界面的「连接」：
//  未连接时不能升级 / 读取版本；升级期间锁定主连接，结束后恢复原波特率。
//  （CAN / CANFD 升级已放到「CAN通讯」页面）
// ════════════════════════════════════════════════════════════════
class OtaPanel : public QWidget
{
    Q_OBJECT
public:
    explicit OtaPanel(CommTool *comm, QWidget *parent = nullptr);
    ~OtaPanel() override;

private slots:
    void onBrowseFirmware();
    void onStart();
    void onReadVersion();
    void onCancel();
    void appendLog(const QString &msg);
    void onVersionRead(const QString &raw);
    void onPhaseChanged(OtaWorker::Phase phase, const QString &text);
    void onFinished(bool success, const QString &summary);
    void onMainConnectionChanged();

private:
    void startWorker(bool versionOnly);
    void updateControls();
    void updateFirmwareInfo(const QString &path);

    CommTool *m_comm = nullptr;

    QLabel      *m_mainConnLabel = nullptr;

    // 固件
    QCheckBox   *m_allowNoCrcCheck = nullptr;   // 固件名可无 #CRC
    QPushButton *m_browseBtn   = nullptr;
    QLineEdit   *m_fwEdit      = nullptr;
    QLabel      *m_fwInfoLabel = nullptr;

    QCheckBox   *m_autoResetCheck = nullptr;
    QPushButton *m_startBtn    = nullptr;
    QPushButton *m_versionBtn  = nullptr;
    QPushButton *m_cancelBtn   = nullptr;
    QProgressBar*m_progress    = nullptr;
    QLabel      *m_phaseLabel  = nullptr;
    QLabel      *m_versionLabel= nullptr;
    QTextEdit   *m_logEdit     = nullptr;

    QThread   *m_workerThread = nullptr;
    OtaWorker *m_worker       = nullptr;

    bool m_versionOnly = false;        // 当前任务是否为「读取版本」
    bool m_usedMainSerial = false;     // 当前任务是否复用主串口连接
    int  m_origBaud = 115200;          // 升级前主串口波特率，结束后恢复
};

#endif // OTAPANEL_H
