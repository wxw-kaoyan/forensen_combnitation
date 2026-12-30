#include "modules/ota/ui/otapanel.h"
#include "modules/ota/core/otaprotocol.h"
#include "modules/commtool/commtool.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QCheckBox>
#include <QLabel>
#include <QProgressBar>
#include <QTextEdit>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QMessageBox>
#include <QThread>
#include <QDateTime>

OtaPanel::OtaPanel(CommTool *comm, QWidget *parent)
    : QWidget(parent)
    , m_comm(comm)
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);

    // ── 主串口连接状态（串口链路复用主界面「连接」） ──
    m_mainConnLabel = new QLabel;
    m_mainConnLabel->setWordWrap(true);
    m_mainConnLabel->setStyleSheet(QStringLiteral("font-size:12px;color:#617487;"));
    root->addWidget(m_mainConnLabel);

    // ── 固件 ──
    auto *fwRow = new QHBoxLayout;
    m_fwEdit = new QLineEdit;
    m_fwEdit->setReadOnly(true);
    m_fwEdit->setPlaceholderText(QStringLiteral("选择固件文件（.firmware）"));
    m_browseBtn = new QPushButton(QStringLiteral("浏览..."));
    fwRow->addWidget(m_fwEdit, 1);
    fwRow->addWidget(m_browseBtn);
    root->addLayout(fwRow);

    m_fwInfoLabel = new QLabel(QStringLiteral("未选择固件"));
    m_fwInfoLabel->setWordWrap(true);
    m_fwInfoLabel->setStyleSheet(QStringLiteral("font-size:11px;color:#617487;"));
    root->addWidget(m_fwInfoLabel);

    m_allowNoCrcCheck = new QCheckBox(QStringLiteral("允许固件名无 #CRC（跳过校验）"));
    m_allowNoCrcCheck->setToolTip(QStringLiteral("固件文件名可无 #CRC（不做 CRC32 校验）"));
    m_allowNoCrcCheck->setChecked(true);
    root->addWidget(m_allowNoCrcCheck);

    // ── 选项 / 按钮 ──
    m_autoResetCheck = new QCheckBox(QStringLiteral("自动发送进 BL 指令"));
    m_autoResetCheck->setToolTip(QStringLiteral("取消勾选 = 设备已手动进入 Bootloader，直接按 Bootloader 握手"));
    m_autoResetCheck->setChecked(true);
    root->addWidget(m_autoResetCheck);

    auto *btnRow = new QHBoxLayout;
    btnRow->setSpacing(4);
    m_startBtn = new QPushButton(QStringLiteral("开始升级"));
    m_versionBtn = new QPushButton(QStringLiteral("读取版本"));
    m_cancelBtn = new QPushButton(QStringLiteral("取消"));
    m_cancelBtn->setEnabled(false);
    btnRow->addWidget(m_startBtn);
    btnRow->addWidget(m_versionBtn);
    btnRow->addWidget(m_cancelBtn);
    root->addLayout(btnRow);

    m_versionLabel = new QLabel(QStringLiteral("版本: —"));
    m_versionLabel->setWordWrap(true);
    root->addWidget(m_versionLabel);

    m_progress = new QProgressBar;
    m_progress->setRange(0, 100);
    m_progress->setValue(0);
    root->addWidget(m_progress);

    m_phaseLabel = new QLabel(QStringLiteral("就绪"));
    m_phaseLabel->setWordWrap(true);
    root->addWidget(m_phaseLabel);

    m_logEdit = new QTextEdit;
    m_logEdit->setReadOnly(true);
    m_logEdit->setMinimumHeight(60);
    m_logEdit->setFont(QFont(QStringLiteral("Consolas"), 9));
    root->addWidget(m_logEdit, 1);

    connect(m_browseBtn, &QPushButton::clicked, this, &OtaPanel::onBrowseFirmware);
    connect(m_startBtn, &QPushButton::clicked, this, &OtaPanel::onStart);
    connect(m_versionBtn, &QPushButton::clicked, this, &OtaPanel::onReadVersion);
    connect(m_cancelBtn, &QPushButton::clicked, this, &OtaPanel::onCancel);

    if (m_comm) {
        connect(m_comm, &CommTool::mainConnectionChanged,
                this, &OtaPanel::onMainConnectionChanged);
    }
    updateControls();
}

OtaPanel::~OtaPanel()
{
    if (m_workerThread) {
        if (m_worker)
            QMetaObject::invokeMethod(m_worker, &OtaWorker::cancel, Qt::QueuedConnection);
        m_workerThread->quit();
        m_workerThread->wait(3000);
    }
    if (m_comm) {
        if (m_usedMainSerial)
            m_comm->otaSetSerialBaud(m_origBaud);
        m_comm->setOtaBusy(false);
    }
}

// ═══════════════════════════════════════════════════

void OtaPanel::updateControls()
{
    const bool running = (m_worker != nullptr);
    const bool serialConn = m_comm && m_comm->isSerialConnected();
    const bool tcpConn = m_comm && m_comm->isTcpConnected();

    if (serialConn) {
        m_mainConnLabel->setStyleSheet(QStringLiteral("font-size:12px;color:#1e8449;"));
        m_mainConnLabel->setText(QStringLiteral("主串口已连接：%1 @%2，可直接升级")
                                     .arg(m_comm->mainSerialPortName())
                                     .arg(m_comm->mainSerialBaud()));
    } else if (tcpConn) {
        m_mainConnLabel->setStyleSheet(QStringLiteral("font-size:12px;color:#b9770e;"));
        m_mainConnLabel->setText(QStringLiteral("主界面当前为 TCP 连接；OTA 仅支持串口连接，请先断开并改用串口连接"));
    } else {
        m_mainConnLabel->setStyleSheet(QStringLiteral("font-size:12px;color:#c0392b;"));
        m_mainConnLabel->setText(QStringLiteral("未连接：请先在左侧点「连接」建立串口连接，连接后才能升级"));
    }

    m_startBtn->setEnabled(!running && serialConn);
    m_versionBtn->setEnabled(!running && serialConn);
    m_cancelBtn->setEnabled(running);
    m_fwEdit->setEnabled(!running);
    m_browseBtn->setEnabled(!running);
    m_allowNoCrcCheck->setEnabled(!running);
    m_autoResetCheck->setEnabled(!running);

    const QString tip = serialConn ? QString() : QStringLiteral("请先在左侧建立串口连接");
    m_startBtn->setToolTip(tip);
    m_versionBtn->setToolTip(tip);
}

void OtaPanel::onMainConnectionChanged()
{
    updateControls();
    if (m_worker && m_usedMainSerial && m_comm && !m_comm->isSerialConnected()) {
        m_usedMainSerial = false;   // 连接已断，无需恢复波特率
        appendLog(QStringLiteral("主串口连接已断开，正在中断当前 OTA 操作..."));
        QMetaObject::invokeMethod(m_worker, &OtaWorker::cancel, Qt::QueuedConnection);
    }
}

void OtaPanel::onBrowseFirmware()
{
    QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("选择固件文件"), QString(),
        QStringLiteral("固件文件 (*.firmware);;所有文件 (*)"));
    if (path.isEmpty())
        return;
    m_fwEdit->setText(path);
    updateFirmwareInfo(path);
}

void OtaPanel::updateFirmwareInfo(const QString &path)
{
    QFileInfo fi(path);
    const QString name = fi.fileName();
    uint32_t nameCrc = OtaProtocol::extractCrcFromFileName(name);
    QString crcErr;
    uint32_t localCrc = OtaProtocol::crc32File(path, &crcErr);

    QString text = QStringLiteral("大小: %1 KB").arg(fi.size() / 1024.0, 0, 'f', 1);
    if (nameCrc) {
        text += QStringLiteral("　文件名 CRC: %1").arg(nameCrc);
    } else {
        text += QStringLiteral("　文件名 CRC: 未找到(#CRC)%1")
                    .arg(m_allowNoCrcCheck->isChecked()
                             ? QStringLiteral("（允许，跳过校验）")
                             : QStringLiteral("（升级会报错）"));
    }
    if (localCrc) {
        text += QStringLiteral("　本地 CRC: %1").arg(localCrc);
        if (nameCrc)
            text += (localCrc == nameCrc) ? QStringLiteral(" ✓一致")
                                          : QStringLiteral(" ✗不一致");
    } else if (!crcErr.isEmpty()) {
        text += QStringLiteral("　本地 CRC: %1").arg(crcErr);
    }
    m_fwInfoLabel->setText(text);
}

void OtaPanel::onStart()
{
    startWorker(false);
}

void OtaPanel::onReadVersion()
{
    startWorker(true);
}

void OtaPanel::startWorker(bool versionOnly)
{
    if (m_worker)
        return;

    if (!m_comm || !m_comm->isSerialConnected()) {
        QMessageBox::warning(this, QStringLiteral("提示"),
                             QStringLiteral("请先在左侧点「连接」建立串口连接，连接后才能升级。"));
        return;
    }

    OtaWorker::Config cfg;
    cfg.versionOnly = versionOnly;
    cfg.autoReset = m_autoResetCheck->isChecked();
    cfg.allowNoNameCrc   = m_allowNoCrcCheck->isChecked();
    m_usedMainSerial = false;

    // 串口链路固定复用串口助手主界面的串口连接
    cfg.transport = OtaWorker::Transport::Serial;
    cfg.useExternalSerial = true;
    cfg.port = m_comm->mainSerialPortName();
    cfg.appBaud = m_comm->mainSerialBaud() > 0 ? m_comm->mainSerialBaud() : 115200;

    if (!versionOnly) {
        const QString fw = m_fwEdit->text().trimmed();
        if (fw.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("提示"),
                                 QStringLiteral("请先选择固件文件。"));
            return;
        }
        cfg.firmwarePath = fw;
    }

    m_workerThread = new QThread(this);
    m_worker = new OtaWorker();
    m_worker->setConfig(cfg);
    m_worker->moveToThread(m_workerThread);

    connect(m_workerThread, &QThread::started, m_worker, &OtaWorker::start);
    connect(m_worker, &OtaWorker::logMessage, this, &OtaPanel::appendLog);
    connect(m_worker, &OtaWorker::progress, m_progress, &QProgressBar::setValue);
    connect(m_worker, &OtaWorker::versionRead, this, &OtaPanel::onVersionRead);
    connect(m_worker, &OtaWorker::phaseChanged, this, &OtaPanel::onPhaseChanged);
    connect(m_worker, &OtaWorker::finished, this, &OtaPanel::onFinished);
    connect(m_worker, &OtaWorker::finished, m_workerThread, &QThread::quit);
    connect(m_workerThread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_workerThread, &QThread::finished, m_workerThread, &QObject::deleteLater);

    // 外部串口：worker 的发送/切波特率请求转交主界面串口连接（主线程执行，安全）
    connect(m_worker, &OtaWorker::serialTxRequested, this,
            [this](const QByteArray &data) {
                if (m_comm) m_comm->otaSendSerial(data);
            }, Qt::QueuedConnection);
    connect(m_worker, &OtaWorker::serialBaudRequested, this,
            [this](int baud) {
                if (m_comm) m_comm->otaSetSerialBaud(baud);
            }, Qt::QueuedConnection);
    // 主串口收到的数据转发给 OTA worker 解码 ACK
    connect(m_comm, &CommTool::mainSerialData, m_worker,
            &OtaWorker::onTransportData, Qt::QueuedConnection);

    m_usedMainSerial = true;
    m_origBaud = cfg.appBaud;
    m_comm->setOtaBusy(true);   // 升级期间锁定主连接，防止误断开/误发送

    m_versionOnly = versionOnly;
    m_logEdit->clear();
    m_progress->setValue(0);
    updateControls();
    m_workerThread->start();
}

void OtaPanel::onCancel()
{
    if (m_worker) {
        appendLog(QStringLiteral("用户请求取消，等待当前操作退出..."));
        QMetaObject::invokeMethod(m_worker, &OtaWorker::cancel, Qt::QueuedConnection);
        m_cancelBtn->setEnabled(false);
    }
}

void OtaPanel::appendLog(const QString &msg)
{
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
    m_logEdit->append(QStringLiteral("[%1] %2").arg(ts, msg));
}

void OtaPanel::onVersionRead(const QString &raw)
{
    const QString text = raw.trimmed();
    m_versionLabel->setText(text.isEmpty() ? QStringLiteral("版本: —（无应答）")
                                            : QStringLiteral("版本: %1").arg(text));
}

void OtaPanel::onPhaseChanged(OtaWorker::Phase phase, const QString &text)
{
    QString phaseName;
    switch (phase) {
    case OtaWorker::Phase::Idle:         phaseName = QStringLiteral("就绪"); break;
    case OtaWorker::Phase::Connecting:   phaseName = QStringLiteral("连接"); break;
    case OtaWorker::Phase::Resetting:    phaseName = QStringLiteral("进Bootloader"); break;
    case OtaWorker::Phase::Handshaking:  phaseName = QStringLiteral("握手"); break;
    case OtaWorker::Phase::Erasing:      phaseName = QStringLiteral("擦除"); break;
    case OtaWorker::Phase::Programming:  phaseName = QStringLiteral("烧写"); break;
    case OtaWorker::Phase::Verifying:    phaseName = QStringLiteral("校验"); break;
    case OtaWorker::Phase::Rebooting:    phaseName = QStringLiteral("重启"); break;
    case OtaWorker::Phase::Done:         phaseName = QStringLiteral("完成"); break;
    case OtaWorker::Phase::Failed:       phaseName = QStringLiteral("失败"); break;
    }
    m_phaseLabel->setText(QStringLiteral("阶段: %1 — %2").arg(phaseName, text));
}

void OtaPanel::onFinished(bool success, const QString &summary)
{
    const bool wasVersion = m_versionOnly;
    const bool restoreBaud = m_usedMainSerial;
    const int origBaud = m_origBaud;
    m_versionOnly = false;
    m_usedMainSerial = false;
    m_worker = nullptr;
    m_workerThread = nullptr;

    if (m_comm) {
        if (restoreBaud)
            m_comm->otaSetSerialBaud(origBaud);   // 恢复升级前的主串口波特率
        m_comm->setOtaBusy(false);
    }
    updateControls();

    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
    if (success) {
        m_phaseLabel->setText(QStringLiteral("✓ %1").arg(summary));
        m_logEdit->append(QStringLiteral("[%1] ✓ %2").arg(ts, summary));
        QMessageBox::information(this,
                                 wasVersion ? QStringLiteral("版本读取完成") : QStringLiteral("升级完成"),
                                 summary);
    } else {
        m_phaseLabel->setText(QStringLiteral("✗ %1").arg(summary));
        m_logEdit->append(QStringLiteral("[%1] ✗ %2").arg(ts, summary));
        QMessageBox::warning(this,
                             wasVersion ? QStringLiteral("版本读取失败") : QStringLiteral("升级失败"),
                             summary);
    }
}
