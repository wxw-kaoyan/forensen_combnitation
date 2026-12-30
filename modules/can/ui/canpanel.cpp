#include "modules/can/ui/canpanel.h"
#include "modules/can/core/canworker.h"
#include "common/pcanconnection.h"
#include "modules/parse/parser/can/canrealtimedecoder.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QCheckBox>
#include <QSpinBox>
#include <QLabel>
#include <QTableWidget>
#include <QHeaderView>
#include <QTextEdit>
#include <QTimer>
#include <QThread>
#include <QMetaObject>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QDateTime>
#include <QSettings>
#include <QCoreApplication>
#include <cstring>

namespace {

QString quickStorePath()
{
    return QCoreApplication::applicationDirPath() + QStringLiteral("/can_quick_commands.ini");
}

QString quickLabel(const QString &entry)
{
    const QStringList p = entry.split(QLatin1Char('|'));
    if (p.size() < 3)
        return entry;
    QString label = QStringLiteral("%1  [%2]  %3")
        .arg(p.at(0), p.at(1) == QStringLiteral("1") ? QStringLiteral("扩展") : QStringLiteral("标准"),
             p.at(2).isEmpty() ? QStringLiteral("-") : p.at(2));
    const QString note = p.value(3).trimmed();
    if (!note.isEmpty())
        label += QStringLiteral("  #") + note;
    return label;
}

QString formatParsedDisplay(const ParsedFrame &f)
{
    switch (f.protocol) {
    case ProtocolID::Can_RTK: {
        const auto &d = f.canRtk;
        return QStringLiteral("定位 %1  卫星 %2  纬 %3  经 %4  高 %5 m  前向速度 %6 m/s  航向 %7")
            .arg(d.fixType).arg(d.numSatellites)
            .arg(d.latitude, 0, 'f', 7).arg(d.longitude, 0, 'f', 7)
            .arg(d.altitude, 0, 'f', 3).arg(d.forwardSpeed, 0, 'f', 3)
            .arg(d.sdRaw != 0xFFFF ? QString::number(d.speedDirection, 'f', 2) : QStringLiteral("N/A"));
    }
    case ProtocolID::LsNav_Imu: {
        const auto &d = f.lsNavImu;
        return QStringLiteral("周内毫秒 %1  加表(%2,%3,%4) g  陀螺(%5,%6,%7) °/s  温度 %8 C")
            .arg(d.timeGpsMs)
            .arg(d.accel[0], 0, 'f', 4).arg(d.accel[1], 0, 'f', 4).arg(d.accel[2], 0, 'f', 4)
            .arg(d.gyro[0], 0, 'f', 3).arg(d.gyro[1], 0, 'f', 3).arg(d.gyro[2], 0, 'f', 3)
            .arg(d.temperature, 0, 'f', 1);
    }
    case ProtocolID::LsNav_Gps: {
        const auto &d = f.lsNavGps;
        return QStringLiteral("周内毫秒 %1  定位 %2  星 %3/%4  纬 %5  经 %6  高 %7 m  地速 %8 m/s  航向 %9")
            .arg(d.itow).arg(d.fixType).arg(d.numSV).arg(d.multiSVs)
            .arg(d.lat, 0, 'f', 7).arg(d.lon, 0, 'f', 7).arg(d.alt, 0, 'f', 3)
            .arg(d.gspeed, 0, 'f', 3).arg(d.headMot, 0, 'f', 2);
    }
    case ProtocolID::LsNav_Param: {
        const auto &d = f.lsNavParam;
        return QStringLiteral("主天线杆臂(%1,%2,%3) m  后轮杆臂(%4,%5,%6) m  版本 %7  重启原因 %8")
            .arg(d.gpsPosX / 100.0, 0, 'f', 2)
            .arg(d.gpsPosY / 100.0, 0, 'f', 2)
            .arg(d.gpsPosZ / 100.0, 0, 'f', 2)
            .arg(d.odPosX / 100.0, 0, 'f', 2)
            .arg(d.odPosY / 100.0, 0, 'f', 2)
            .arg(d.odPosZ / 100.0, 0, 'f', 2)
            .arg(d.version).arg(d.resetReason);
    }
    case ProtocolID::LsImuLog: {
        const auto &d = f.lsImuLog;
        return QStringLiteral("滤波状态 %1  重置 %2  静态 %3  初始化航向 %4°  陀螺Z零偏 %5 deg/h  安装偏差 %6°/%7°  残差(%8,%9,%10) m")
            .arg(d.filterState).arg(d.resetFlag).arg(d.staticFlag)
            .arg(d.initHeading, 0, 'f', 2).arg(d.gyroZBias, 0, 'f', 0)
            .arg(d.yawInstallBias, 0, 'f', 2).arg(d.pitchInstallBias, 0, 'f', 2)
            .arg(d.resN, 0, 'f', 2).arg(d.resE, 0, 'f', 2).arg(d.resU, 0, 'f', 2);
    }
    case ProtocolID::A3_Imu: {
        const auto &a = f.a3Imu;
        return QStringLiteral("Cycle %1  GPS周 %2  周内毫秒 %3  陀螺(%4,%5,%6) °/s  加表(%7,%8,%9) m/s²  温度 %10 C  Q(%11,%12,%13,%14)  状态 0x%15")
            .arg(a.cycle).arg(a.gpsWeek).arg(a.gpsWeekMs)
            .arg(a.gyro[0], 0, 'f', 3).arg(a.gyro[1], 0, 'f', 3).arg(a.gyro[2], 0, 'f', 3)
            .arg(a.accel[0], 0, 'f', 3).arg(a.accel[1], 0, 'f', 3).arg(a.accel[2], 0, 'f', 3)
            .arg(a.temperature, 0, 'f', 2)
            .arg(a.quat[0], 0, 'f', 4).arg(a.quat[1], 0, 'f', 4)
            .arg(a.quat[2], 0, 'f', 4).arg(a.quat[3], 0, 'f', 4)
            .arg(a.runStatus, 0, 16);
    }
    case ProtocolID::Tx_Att: {
        const auto &a = f.txAtt;
        return QStringLiteral("横滚 %1°  俯仰 %2°  航向 %3°  航迹 %4°")
            .arg(a.roll, 0, 'f', 2).arg(a.pitch, 0, 'f', 2)
            .arg(a.yaw, 0, 'f', 2).arg(a.track, 0, 'f', 2);
    }
    case ProtocolID::Tx_Gyro: {
        const auto &g = f.txGyro;
        return QStringLiteral("X %1  Y %2  Z %3  °/s")
            .arg(g.gyro[0], 0, 'f', 3).arg(g.gyro[1], 0, 'f', 3).arg(g.gyro[2], 0, 'f', 3);
    }
    case ProtocolID::Tx_Accel: {
        const auto &a = f.txAccel;
        return QStringLiteral("X %1  Y %2  Z %3  g  状态 0x%4")
            .arg(a.accel[0], 0, 'f', 3).arg(a.accel[1], 0, 'f', 3).arg(a.accel[2], 0, 'f', 3)
            .arg(a.status, 4, 16, QLatin1Char('0'));
    }
    case ProtocolID::Tx_Sec: {
        const auto &s = f.txSec;
        return QStringLiteral("周内秒 %1 ms  安装偏差 %2  方向 %3")
            .arg(s.weekMs).arg(s.antBiasRaw).arg(txVelDirText(s.velDirection));
    }
    case ProtocolID::Tx_Pos: {
        const auto &p = f.txPos;
        return QStringLiteral("纬度 %1  经度 %2")
            .arg(p.lat, 0, 'f', 7).arg(p.lon, 0, 'f', 7);
    }
    case ProtocolID::Tx_Height: {
        const auto &h = f.txHeight;
        return QStringLiteral("椭球高 %1 m  周内秒 %2 ms")
            .arg(h.height, 0, 'f', 3).arg(h.weekMs);
    }
    case ProtocolID::Tx_Vel: {
        const auto &v = f.txVel;
        return QStringLiteral("北 %1  东 %2  地 %3  地速 %4  m/s")
            .arg(v.vn, 0, 'f', 3).arg(v.ve, 0, 'f', 3)
            .arg(v.vd, 0, 'f', 3).arg(v.gspeed, 0, 'f', 3);
    }
    case ProtocolID::Tx_Diag: {
        const auto &d = f.txDiag;
        return QStringLiteral("PPS差 %1 ms  BESTPOS差 %2 ms  BESTVEL差 %3 ms  主任务波动 %4")
            .arg(d.ppsDiffMs).arg(d.bestposDiffMs)
            .arg(d.bestvelDiffMs).arg(d.mainCycleJitter);
    }
    default:
        return QString();
    }
}

// 解析十六进制 ID（允许 "0x" 前缀）
bool parseHexIdText(const QString &text, quint32 *id)
{
    QString s = text.trimmed();
    if (s.isEmpty())
        return false;
    if (s.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive))
        s = s.mid(2);
    bool ok = false;
    const uint v = s.toUInt(&ok, 16);
    if (!ok)
        return false;
    *id = quint32(v);
    return true;
}

constexpr int kMaxRxRows = 2000;

} // namespace

CanPanel::CanPanel(QWidget *parent)
    : QWidget(parent)
    , m_decoder(std::make_unique<CanRealtimeDecoder>())
{
    buildUi();
    loadQuickCommands();
    startWorker();

    // 周期发送定时器（UI 线程触发，经队列投递到工作线程）
    m_periodTimer = new QTimer(this);
    connect(m_periodTimer, &QTimer::timeout, this, &CanPanel::onSendClicked);

    // 接收速率统计（1s 刷新）
    m_rateTimer = new QTimer(this);
    connect(m_rateTimer, &QTimer::timeout, this, &CanPanel::updateRate);
    m_rateTimer->start(1000);

    // 解析/界面刷新默认 10Hz（勾选「原始采样率」时按每帧实时刷新）
    m_refreshTimer = new QTimer(this);
    connect(m_refreshTimer, &QTimer::timeout, this, &CanPanel::flushPendingRows);
    m_refreshTimer->start(100);

    // 保存写缓冲的定时落盘（实际保存时才启动）
    m_saveFlushTimer = new QTimer(this);
    m_saveFlushTimer->setInterval(kSaveFlushMs);
    connect(m_saveFlushTimer, &QTimer::timeout, this, [this]() {
        if (m_saving && !flushSaveBuffer())
            stopSavingWithError(m_saveLastError);
    });
}

CanPanel::~CanPanel()
{
    // 先停工作线程（不再产生新帧），再刷完写缓冲并关文件，避免尾部数据丢失
    stopWorker();
    if (m_saveFlushTimer)
        m_saveFlushTimer->stop();
    flushSaveBuffer();
    if (m_saveFile.isOpen()) {
        m_saveFile.flush();
        m_saveFile.close();
    }
}

void CanPanel::buildUi()
{
    auto *root = new QVBoxLayout(this);

    // ── 连接设置 ──
    auto *connGroup = new QGroupBox(QStringLiteral("PCAN 连接"), this);
    auto *connLay = new QHBoxLayout(connGroup);

    m_channelCombo = new QComboBox;
    m_channelCombo->setMinimumWidth(150);
    m_baudCombo = new QComboBox;
    m_fdCheck = new QCheckBox(QStringLiteral("CANFD"));
    m_fdBaudCombo = new QComboBox;
    m_refreshBtn = new QPushButton(QStringLiteral("刷新"));
    m_connectBtn = new QPushButton(QStringLiteral("连接"));
    m_statusLabel = new QLabel(QStringLiteral("未连接"));

    connLay->addWidget(new QLabel(QStringLiteral("通道:")));
    connLay->addWidget(m_channelCombo);
    connLay->addWidget(new QLabel(QStringLiteral("波特率:")));
    connLay->addWidget(m_baudCombo);
    connLay->addWidget(m_fdCheck);
    connLay->addWidget(m_fdBaudCombo);
    connLay->addWidget(m_refreshBtn);
    connLay->addWidget(m_connectBtn);
    connLay->addWidget(m_statusLabel);
    connLay->addStretch();
    root->addWidget(connGroup);

    m_driverLabel = new QLabel(this);
    root->addWidget(m_driverLabel);

    // 波特率列表（固定表）；通道列表由 refreshChannelList() 真实探测填充
    for (const auto &bd : PcanConnection::availableBaudrates())
        m_baudCombo->addItem(bd.name, bd.code);
    for (const auto &fd : PcanConnection::availableFdBaudrates())
        m_fdBaudCombo->addItem(fd.name, fd.bitrate);
    m_fdBaudCombo->setVisible(false);
    refreshChannelList();

    // ── 发送 ──
    auto *txGroup = new QGroupBox(QStringLiteral("发送"), this);
    auto *txRoot = new QVBoxLayout(txGroup);
    auto *txLay = new QHBoxLayout;

    m_txIdEdit = new QLineEdit;
    m_txIdEdit->setMaximumWidth(110);
    m_txIdEdit->setPlaceholderText(QStringLiteral("如 19FFCC9A"));
    m_txTypeCombo = new QComboBox;
    m_txTypeCombo->addItem(QStringLiteral("扩展帧"), true);
    m_txTypeCombo->addItem(QStringLiteral("标准帧"), false);
    m_txDataEdit = new QLineEdit;
    m_txDataEdit->setPlaceholderText(QStringLiteral("最多 8 字节，如 01 02 03 04"));
    m_periodicCheck = new QCheckBox(QStringLiteral("周期发送"));
    m_periodSpin = new QSpinBox;
    m_periodSpin->setRange(1, 60000);
    m_periodSpin->setValue(100);
    m_periodSpin->setSuffix(QStringLiteral(" ms"));
    m_periodSpin->setEnabled(false);
    m_sendBtn = new QPushButton(QStringLiteral("发送"));

    txLay->addWidget(new QLabel(QStringLiteral("ID(hex):")));
    txLay->addWidget(m_txIdEdit);
    txLay->addWidget(m_txTypeCombo);
    txLay->addWidget(new QLabel(QStringLiteral("数据(hex):")));
    txLay->addWidget(m_txDataEdit, 1);
    txLay->addWidget(m_periodicCheck);
    txLay->addWidget(m_periodSpin);
    txLay->addWidget(m_sendBtn);
    txRoot->addLayout(txLay);

    // 快捷指令：常用发送帧可保存到本地，选中即回填
    auto *quickLay = new QHBoxLayout;
    m_quickCombo = new QComboBox;
    m_quickCombo->setMinimumWidth(320);
    m_quickSaveBtn = new QPushButton(QStringLiteral("保存快捷指令"));
    m_quickDelBtn  = new QPushButton(QStringLiteral("删除快捷指令"));
    quickLay->addWidget(new QLabel(QStringLiteral("快捷指令:")));
    quickLay->addWidget(m_quickCombo, 1);
    quickLay->addWidget(m_quickSaveBtn);
    quickLay->addWidget(m_quickDelBtn);
    txRoot->addLayout(quickLay);
    root->addWidget(txGroup);

    connect(m_fdCheck, &QCheckBox::toggled, this, [this](bool checked) {
        m_baudCombo->setVisible(!checked);
        m_fdBaudCombo->setVisible(checked);
        m_txDataEdit->setPlaceholderText(checked
            ? QStringLiteral("最多 64 字节（CANFD），如 01 02 03 04")
            : QStringLiteral("最多 8 字节，如 01 02 03 04"));
    });

    // ── 接收 / 实时解析（同一个容器：左接收，右解析结果）──
    auto *rxGroup = new QGroupBox(QStringLiteral("接收 / 实时解析"), this);
    auto *rxLay = new QVBoxLayout(rxGroup);

    auto *rxBar = new QHBoxLayout;
    m_pauseCheck = new QCheckBox(QStringLiteral("暂停刷新"));
    m_scrollCheck = new QCheckBox(QStringLiteral("自动滚动"));
    m_scrollCheck->setChecked(true);
    m_clearBtn = new QPushButton(QStringLiteral("清空"));
    m_saveBtn = new QPushButton(QStringLiteral("保存"));
    m_countLabel = new QLabel(QStringLiteral("总计: 0"));
    m_rateLabel = new QLabel(QStringLiteral("速率: 0 帧/s"));
    m_parseCheck = new QCheckBox(QStringLiteral("启用解析"));
    m_parseCheck->setChecked(true);
    m_rawRateCheck = new QCheckBox(QStringLiteral("原始采样率"));
    m_rawRateCheck->setToolTip(QStringLiteral("默认按 10Hz 刷新，勾选后按每帧原始采样率刷新"));
    m_parseCountLabel = new QLabel(QStringLiteral("已解析: 0 帧"));
    rxBar->addWidget(m_pauseCheck);
    rxBar->addWidget(m_scrollCheck);
    rxBar->addWidget(m_clearBtn);
    rxBar->addWidget(m_saveBtn);
    rxBar->addSpacing(16);
    rxBar->addWidget(m_countLabel);
    rxBar->addWidget(m_rateLabel);
    rxBar->addSpacing(16);
    rxBar->addWidget(m_parseCheck);
    rxBar->addWidget(m_rawRateCheck);
    rxBar->addWidget(m_parseCountLabel);
    rxBar->addStretch();
    rxLay->addLayout(rxBar);

    m_rxTable = new QTableWidget(0, 6);
    m_rxTable->setHorizontalHeaderLabels(
        {QStringLiteral("数据频率(Hz)"), QStringLiteral("ID"),
         QStringLiteral("类型"), QStringLiteral("长度"),
         QStringLiteral("数据"), QStringLiteral("解析结果")});
    m_rxTable->verticalHeader()->setVisible(false);
    m_rxTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_rxTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_rxTable->horizontalHeader()->setStretchLastSection(true);
    m_rxTable->setColumnWidth(0, 100);
    m_rxTable->setColumnWidth(1, 110);
    m_rxTable->setColumnWidth(2, 90);
    m_rxTable->setColumnWidth(3, 60);
    m_rxTable->setColumnWidth(4, 240);
    rxLay->addWidget(m_rxTable);
    root->addWidget(rxGroup, 1);

    // ── 日志 ──
    auto *logGroup = new QGroupBox(QStringLiteral("日志"), this);
    auto *logLay = new QVBoxLayout(logGroup);
    m_logEdit = new QTextEdit;
    m_logEdit->setReadOnly(true);
    m_logEdit->setMaximumHeight(110);
    logLay->addWidget(m_logEdit);
    root->addWidget(logGroup);

    // ── 信号 ──
    connect(m_refreshBtn, &QPushButton::clicked, this, &CanPanel::onRefreshChannels);
    connect(m_connectBtn, &QPushButton::clicked, this, &CanPanel::onConnectClicked);
    connect(m_sendBtn,    &QPushButton::clicked, this, &CanPanel::onSendClicked);
    connect(m_periodicCheck, &QCheckBox::toggled, this, &CanPanel::onPeriodicToggled);
    connect(m_periodSpin, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int v) {
        if (m_periodTimer)
            m_periodTimer->setInterval(v);
    });
    connect(m_clearBtn, &QPushButton::clicked, this, &CanPanel::onClearRx);
    connect(m_saveBtn,  &QPushButton::clicked, this, &CanPanel::onSaveClicked);
    connect(m_rawRateCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (checked)
            flushPendingRows();
    });
    connect(m_pauseCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (checked)
            m_pendingRows.clear();
    });
    connect(m_quickCombo, QOverload<int>::of(&QComboBox::activated),
            this, &CanPanel::applyQuickCommand);
    connect(m_quickSaveBtn, &QPushButton::clicked,
            this, &CanPanel::saveCurrentQuickCommand);
    connect(m_quickDelBtn, &QPushButton::clicked,
            this, &CanPanel::deleteCurrentQuickCommand);
}

void CanPanel::startWorker()
{
    m_thread = new QThread(this);
    m_worker = new CanWorker;              // 无 parent，moveToThread 后由本类管理生命周期
    m_worker->moveToThread(m_thread);

    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(this, &CanPanel::requestOpen,  m_worker, &CanWorker::open);
    connect(this, &CanPanel::requestClose, m_worker, &CanWorker::close);
    connect(this, &CanPanel::requestSend,  m_worker, &CanWorker::sendFrame);

    connect(m_worker, &CanWorker::connected,    this, &CanPanel::onConnected);
    connect(m_worker, &CanWorker::disconnected, this, &CanPanel::onDisconnected);
    connect(m_worker, &CanWorker::frameReceived, this, &CanPanel::onFrameReceived);
    connect(m_worker, &CanWorker::logMessage,   this, &CanPanel::onLog);
    connect(m_worker, &CanWorker::errorOccurred, this, &CanPanel::onError);

    m_thread->start();
}

void CanPanel::stopWorker()
{
    if (!m_thread)
        return;
    if (m_periodTimer)
        m_periodTimer->stop();
    if (m_thread->isRunning()) {
        QMetaObject::invokeMethod(m_worker, "close", Qt::BlockingQueuedConnection);
        m_thread->quit();
        m_thread->wait(3000);
        m_worker = nullptr;    // 已由 deleteLater 释放
    } else {
        delete m_worker;
        m_worker = nullptr;
    }
    delete m_thread;
    m_thread = nullptr;
}

void CanPanel::refreshChannelList()
{
    const int prev = m_channelCombo->currentData().toInt();

    m_channelCombo->blockSignals(true);
    m_channelCombo->clear();
    const QList<PcanConnection::ChannelInfo> chans = PcanConnection::availableChannels();
    for (const auto &ch : chans)
        m_channelCombo->addItem(ch.name, ch.handle);
    m_channelCombo->blockSignals(false);

    // 尽量恢复原来的选择（按句柄匹配）
    if (prev != 0) {
        const int idx = m_channelCombo->findData(prev);
        if (idx >= 0)
            m_channelCombo->setCurrentIndex(idx);
    }

    const bool driverOk = PcanConnection::isDriverAvailable();
    if (!driverOk) {
        m_driverLabel->setStyleSheet(QStringLiteral("color: #c0392b;"));
        m_driverLabel->setText(
            QStringLiteral("⚠ 未检测到 PCANBasic.dll，请先安装 PEAK PCAN 驱动"));
        m_connectBtn->setEnabled(false);
    } else if (chans.isEmpty()) {
        m_driverLabel->setStyleSheet(QStringLiteral("color: #c0392b;"));
        m_driverLabel->setText(
            QStringLiteral("未检测到 PCAN 硬件（请确认设备已插入、驱动已安装）"));
        m_connectBtn->setEnabled(false);
    } else {
        m_driverLabel->setStyleSheet(QStringLiteral("color: #666;"));
        m_driverLabel->setText(QStringLiteral("检测到 %1 个在线 CAN 通道").arg(chans.size()));
        if (!m_connected)
            m_connectBtn->setEnabled(true);
    }
}

void CanPanel::onRefreshChannels()
{
    refreshChannelList();
}

void CanPanel::onConnectClicked()
{
    if (m_connected) {
        emit requestClose();
        return;
    }
    const bool canFd = m_fdCheck->isChecked();
    QComboBox *rateCombo = canFd ? m_fdBaudCombo : m_baudCombo;
    if (m_channelCombo->currentIndex() < 0 || rateCombo->currentIndex() < 0) {
        appendLog(QStringLiteral("请先选择通道与波特率"));
        return;
    }
    if (canFd && !PcanConnection::isFdSupported()) {
        appendLog(QStringLiteral("当前 PCAN 驱动不支持 CANFD（缺少 CAN_InitializeFD 等接口）"));
        return;
    }
    const int ch = m_channelCombo->currentData().toInt();
    const int bd = m_baudCombo->currentData().toInt();
    const QString fdRate = m_fdBaudCombo->currentData().toString();
    emit requestOpen(ch, bd, canFd, fdRate);
}

bool CanPanel::parseTxId(quint32 *id) const
{
    if (!parseHexIdText(m_txIdEdit->text(), id)) {
        return false;
    }
    // 标准帧 ID 上限 0x7FF，扩展帧 0x1FFFFFFF
    const bool ext = m_txTypeCombo->currentData().toBool();
    return ext ? (*id <= 0x1FFFFFFFu) : (*id <= 0x7FFu);
}

bool CanPanel::parseTxData(QByteArray *data) const
{
    QString compact;
    const QString text = m_txDataEdit->text();
    for (const QChar c : text) {
        if (c.isSpace() || c == QLatin1Char(',') || c == QLatin1Char('-'))
            continue;
        compact.append(c);
    }
    if (compact.isEmpty()) {
        data->clear();
        return true;
    }
    if (compact.size() % 2 != 0)
        return false;
    const int maxBytes = m_fdCheck->isChecked() ? 64 : 8;
    if (compact.size() > maxBytes * 2)
        return false;

    QByteArray out;
    out.reserve(compact.size() / 2);
    for (int i = 0; i < compact.size(); i += 2) {
        bool ok = false;
        const int v = compact.mid(i, 2).toInt(&ok, 16);
        if (!ok)
            return false;
        out.append(char(v));
    }
    *data = out;
    return true;
}

void CanPanel::onSendClicked()
{
    if (!m_connected) {
        appendLog(QStringLiteral("未连接，无法发送"));
        return;
    }
    quint32 id = 0;
    if (!parseTxId(&id)) {
        appendLog(QStringLiteral("ID 非法（标准帧 ≤0x7FF，扩展帧 ≤0x1FFFFFFF）"));
        return;
    }
    QByteArray data;
    if (!parseTxData(&data)) {
        appendLog(m_fdCheck->isChecked()
            ? QStringLiteral("数据非法（十六进制、最多 64 字节）")
            : QStringLiteral("数据非法（十六进制、最多 8 字节）"));
        return;
    }
    emit requestSend(id, data, m_txTypeCombo->currentData().toBool());

    QString hex;
    for (int i = 0; i < data.size(); ++i) {
        if (i) hex += QLatin1Char(' ');
        hex += QStringLiteral("%1").arg(quint8(data.at(i)), 2, 16, QLatin1Char('0')).toUpper();
    }
    const QString idText = QStringLiteral("0x")
        + QString::number(id, 16).toUpper().rightJustified(8, QLatin1Char('0'));
    appendLog(QStringLiteral("TX  %1 [%2] %3")
                  .arg(idText)
                  .arg(data.size())
                  .arg(hex.isEmpty() ? QStringLiteral("-") : hex));
}

void CanPanel::onPeriodicToggled(bool checked)
{
    m_periodSpin->setEnabled(checked);
    if (checked) {
        if (!m_connected) {
            appendLog(QStringLiteral("未连接，无法周期发送"));
            m_periodicCheck->setChecked(false);
            return;
        }
        m_periodTimer->setInterval(m_periodSpin->value());
        m_periodTimer->start();
        onSendClicked();
    } else {
        m_periodTimer->stop();
    }
}

void CanPanel::onConnected()
{
    setConnectedState(true);
    appendLog(QStringLiteral("已连接"));
}

void CanPanel::onDisconnected()
{
    setConnectedState(false);
    appendLog(QStringLiteral("已断开"));
}

void CanPanel::setConnectedState(bool connected)
{
    m_connected = connected;
    m_connectBtn->setText(connected ? QStringLiteral("断开") : QStringLiteral("连接"));
    m_channelCombo->setEnabled(!connected);
    m_baudCombo->setEnabled(!connected);
    m_fdCheck->setEnabled(!connected);
    m_fdBaudCombo->setEnabled(!connected);
    m_refreshBtn->setEnabled(!connected);
    m_statusLabel->setText(connected ? QStringLiteral("已连接") : QStringLiteral("未连接"));
    m_statusLabel->setStyleSheet(connected
        ? QStringLiteral("color: #27ae60; font-weight: bold;")
        : QStringLiteral("color: #888;"));
    if (!connected && m_periodicCheck->isChecked())
        m_periodicCheck->setChecked(false);
}

void CanPanel::onFrameReceived(quint32 id, const QByteArray &data,
                               quint8 msgType, quint64 timestampUs)
{
    quint64 rowKey = 0;
    const QString parsedText = handleParsedFrame(id, data, timestampUs, &rowKey);

    // 录制原始帧：与界面暂停刷新无关，暂停时仍持续写入文件
    if (m_saving)
        writeSaveFrame(id, data, msgType, timestampUs);

    if (m_pauseCheck->isChecked())
        return;

    ++m_rxCount;
    if (m_rawRateCheck->isChecked()) {
        appendRxRow(rowKey, id, data, msgType, timestampUs, parsedText);
        m_countLabel->setText(QStringLiteral("总计: %1").arg(m_rxCount));
        updateParsedLabel();
    } else {
        PendingRow row;
        row.rowKey = rowKey;
        row.id = id;
        row.data = data;
        row.msgType = msgType;
        row.timestampUs = timestampUs;
        row.parsedText = parsedText;
        m_pendingRows.append(row);
    }
}

void CanPanel::flushPendingRows()
{
    if (m_pauseCheck->isChecked()) {
        m_pendingRows.clear();
        return;
    }
    if (m_pendingRows.isEmpty())
        return;

    const QList<PendingRow> rows = m_pendingRows;
    m_pendingRows.clear();
    for (const PendingRow &r : rows)
        appendRxRow(r.rowKey, r.id, r.data, r.msgType, r.timestampUs, r.parsedText);

    m_countLabel->setText(QStringLiteral("总计: %1").arg(m_rxCount));
    updateParsedLabel();
}

void CanPanel::updateParsedLabel()
{
    m_parseCountLabel->setText(
        QStringLiteral("已解析: %1 帧（未识别 %2）")
            .arg(m_parsedCount).arg(m_unknownCount));
}

// 实时解析一帧：走统一 CAN 协议解码（忽略设备地址、按报文类型分发、多帧自动组包）
QString CanPanel::handleParsedFrame(quint32 id, const QByteArray &data, quint64 timestampUs,
                                    quint64 *rowKey)
{
    // 行键：已识别的按报文类型聚合，未识别的按 CAN ID 聚合，保证同类只占一行
    const uint8_t packetIdx = data.isEmpty() ? 0 : static_cast<uint8_t>(data.at(0));
    const ProtocolID cls = CanRealtimeDecoder::classifyCanId(id, packetIdx);
    *rowKey = (cls != ProtocolID::Unknown)
                  ? (0x100000000ULL | static_cast<quint16>(cls))
                  : (0x200000000ULL | id);

    if (!m_parseCheck->isChecked())
        return QStringLiteral("-");
    if (data.size() < 8)
        return QStringLiteral("-");

    const QList<ParsedFrame> frames = m_decoder->feed(id, data, double(timestampUs) / 1e6);
    if (frames.isEmpty()) {
        if (cls == ProtocolID::Unknown)
            ++m_unknownCount;
        return QStringLiteral("-");
    }

    QStringList texts;
    for (const ParsedFrame &f : frames) {
        const QString text = formatParsedDisplay(f);
        if (!text.isEmpty())
            texts << text;
        ++m_parsedCount;
    }
    return texts.isEmpty() ? QStringLiteral("-") : texts.join(QStringLiteral("  |  "));
}

void CanPanel::appendRxRow(quint64 rowKey, quint32 id, const QByteArray &data,
                           quint8 msgType, quint64 timestampUs, const QString &parsedText)
{
    if (m_firstTs == 0)
        m_firstTs = timestampUs;
    // 用同 ID 相邻两帧时间差换算数据频率
    double freq = -1.0;
    auto it = m_lastIdTs.find(id);
    if (it != m_lastIdTs.end() && timestampUs > it.value())
        freq = 1e6 / double(timestampUs - it.value());
    m_lastIdTs.insert(id, timestampUs);

    QString hex;
    for (int i = 0; i < data.size(); ++i) {
        if (i) hex += QLatin1Char(' ');
        hex += QStringLiteral("%1").arg(quint8(data.at(i)), 2, 16, QLatin1Char('0')).toUpper();
    }
    QString type = (msgType & 0x04) ? QStringLiteral("FD ") : QString();
    type += (msgType & 0x02) ? QStringLiteral("扩展") : QStringLiteral("标准");
    if (msgType & 0x01)
        type += QStringLiteral(" RTR");
    const QString idText = (msgType & 0x02)
        ? QStringLiteral("0x") + QString::number(id, 16).toUpper().rightJustified(8, QLatin1Char('0'))
        : QStringLiteral("0x") + QString::number(id, 16).toUpper().rightJustified(3, QLatin1Char('0'));

    const QString freqText = freq >= 0.0 ? QString::number(freq, 'f', 1) : QStringLiteral("-");
    const QString lenText = QString::number(data.size());

    // 同类报文只保留一行，收到新帧就地更新，不再追加重复行
    auto rowIt = m_rowByKey.constFind(rowKey);
    if (rowIt != m_rowByKey.constEnd()) {
        const int row = rowIt.value();
        m_rxTable->item(row, 0)->setText(freqText);
        m_rxTable->item(row, 1)->setText(idText);
        m_rxTable->item(row, 2)->setText(type);
        m_rxTable->item(row, 3)->setText(lenText);
        m_rxTable->item(row, 4)->setText(hex);
        if (parsedText != QStringLiteral("-"))
            m_rxTable->item(row, 5)->setText(parsedText);
        return;
    }

    // 超限丢弃最旧行，避免长时间运行内存膨胀
    if (m_rxTable->rowCount() >= kMaxRxRows) {
        m_rxTable->removeRow(0);
        m_rowByKey.clear();
        for (int r = 0; r < m_rxTable->rowCount(); ++r) {
            const QString keyText = m_rxTable->item(r, 1)->data(Qt::UserRole).toString();
            m_rowByKey.insert(keyText.toULongLong(), r);
        }
    }

    const int row = m_rxTable->rowCount();
    m_rxTable->insertRow(row);
    m_rxTable->setItem(row, 0, new QTableWidgetItem(freqText));
    m_rxTable->setItem(row, 1, new QTableWidgetItem(idText));
    m_rxTable->item(row, 1)->setData(Qt::UserRole, QString::number(rowKey));
    m_rxTable->setItem(row, 2, new QTableWidgetItem(type));
    m_rxTable->setItem(row, 3, new QTableWidgetItem(lenText));
    m_rxTable->setItem(row, 4, new QTableWidgetItem(hex));
    m_rxTable->setItem(row, 5, new QTableWidgetItem(parsedText));
    m_rowByKey.insert(rowKey, row);
    if (m_scrollCheck->isChecked())
        m_rxTable->scrollToBottom();
}

void CanPanel::onClearRx()
{
    m_rxTable->setRowCount(0);
    m_rowByKey.clear();
    m_pendingRows.clear();
    m_rxCount = 0;
    m_lastRate = 0;
    m_firstTs = 0;
    m_lastIdTs.clear();
    m_countLabel->setText(QStringLiteral("总计: 0"));
    m_rateLabel->setText(QStringLiteral("速率: 0 帧/s"));

    // 解析状态一并清空
    if (m_decoder)
        m_decoder->reset();
    m_parsedCount = 0;
    m_unknownCount = 0;
    updateParsedLabel();
}

// 保存原始 CAN 帧：点击开始录制（选文件），再次点击停止并关闭
void CanPanel::onSaveClicked()
{
    if (m_saving) {
        const bool ok = flushSaveBuffer();
        m_saving = false;
        if (m_saveFlushTimer)
            m_saveFlushTimer->stop();
        m_saveBuf.clear();
        if (m_saveFile.isOpen()) {
            m_saveFile.flush();
            m_saveFile.close();
        }
        m_saveBtn->setText(QStringLiteral("保存"));
        if (!ok) {
            const QString err = m_saveLastError;
            appendLog(QStringLiteral("[错误] 保存失败已停止（已写入 %1 帧）：%2")
                          .arg(m_saveFrames).arg(err));
            QMessageBox::warning(this, QStringLiteral("保存失败"),
                                 QStringLiteral("写入文件失败，已停止保存。\n%1\n已写入 %2 帧")
                                     .arg(err).arg(m_saveFrames));
        } else {
            appendLog(QStringLiteral("已停止保存，共写入 %1 帧").arg(m_saveFrames));
        }
        return;
    }

    const QString defaultName = QStringLiteral("can_recv_%1.csv")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("保存 CAN 原始帧"), defaultName,
        QStringLiteral("CSV 文件 (*.csv);;所有文件 (*)"));
    if (path.isEmpty())
        return;

    m_saveFile.setFileName(path);
    if (!m_saveFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, QStringLiteral("保存"),
                             QStringLiteral("无法写入文件: %1").arg(m_saveFile.errorString()));
        return;
    }

    // UTF-8 BOM + 表头；写不进去直接报错退出，避免后面误以为在正常保存
    const QByteArray header = QByteArray("\xEF\xBB\xBF")
        + QByteArray("相对时间(s),设备时间戳(us),ID,帧类型,长度,数据(hex)\r\n");
    if (m_saveFile.write(header) != header.size() || !m_saveFile.flush()) {
        const QString err = m_saveFile.errorString();
        m_saveFile.close();
        QMessageBox::warning(this, QStringLiteral("保存"),
                             QStringLiteral("无法写入文件: %1").arg(err));
        return;
    }

    m_saving = true;
    m_saveBuf.clear();
    m_saveLastError.clear();
    m_saveFrames = 0;
    m_saveFirstTs = 0;
    m_saveFlushTimer->start();
    m_saveBtn->setText(QStringLiteral("停止保存"));
    appendLog(QStringLiteral("开始保存到 %1").arg(path));
}

// 把写缓冲落盘；成功返回 true，失败记录错误信息并返回 false（由调用方决定停止保存）
bool CanPanel::flushSaveBuffer()
{
    if (m_saveBuf.isEmpty())
        return true;
    if (!m_saveFile.isOpen()) {
        m_saveBuf.clear();
        m_saveLastError = QStringLiteral("文件未打开");
        return false;
    }
    const qint64 written = m_saveFile.write(m_saveBuf);
    const bool ok = (written == m_saveBuf.size()) && m_saveFile.flush();
    if (!ok) {
        m_saveLastError = m_saveFile.errorString();
        m_saveBuf.clear();
        return false;
    }
    m_saveBuf.clear();
    return true;
}

// 写失败时停止保存并提示
void CanPanel::stopSavingWithError(const QString &why)
{
    m_saving = false;
    if (m_saveFlushTimer)
        m_saveFlushTimer->stop();
    m_saveBuf.clear();
    if (m_saveFile.isOpen()) {
        m_saveFile.flush();
        m_saveFile.close();
    }
    m_saveBtn->setText(QStringLiteral("保存"));
    appendLog(QStringLiteral("[错误] 保存失败已停止（已写入 %1 帧）：%2")
                  .arg(m_saveFrames).arg(why));
    QMessageBox::warning(this, QStringLiteral("保存失败"),
                         QStringLiteral("写入文件失败，已停止保存。\n%1\n已写入 %2 帧")
                             .arg(why).arg(m_saveFrames));
}

// 写入一帧原始数据到当前保存文件（先追加到写缓冲，批量落盘）
void CanPanel::writeSaveFrame(quint32 id, const QByteArray &data,
                              quint8 msgType, quint64 timestampUs)
{
    if (!m_saving || !m_saveFile.isOpen())
        return;
    if (m_saveFirstTs == 0)
        m_saveFirstTs = timestampUs;
    const double t = (timestampUs >= m_saveFirstTs)
                         ? double(timestampUs - m_saveFirstTs) / 1e6
                         : 0.0;

    QString hex;
    for (int i = 0; i < data.size(); ++i) {
        if (i) hex += QLatin1Char(' ');
        hex += QStringLiteral("%1").arg(quint8(data.at(i)), 2, 16, QLatin1Char('0')).toUpper();
    }
    QString type = (msgType & 0x04) ? QStringLiteral("FD ") : QString();
    type += (msgType & 0x02) ? QStringLiteral("扩展") : QStringLiteral("标准");
    if (msgType & 0x01)
        type += QStringLiteral(" RTR");
    const QString idText = (msgType & 0x02)
        ? QStringLiteral("0x") + QString::number(id, 16).toUpper().rightJustified(8, QLatin1Char('0'))
        : QStringLiteral("0x") + QString::number(id, 16).toUpper().rightJustified(3, QLatin1Char('0'));

    const QString row = QStringLiteral("%1,%2,%3,%4,%5,%6\r\n")
        .arg(t, 0, 'f', 6).arg(timestampUs).arg(idText).arg(type)
        .arg(data.size()).arg(hex);
    m_saveBuf.append(row.toUtf8());
    ++m_saveFrames;
    if (m_saveBuf.size() >= kSaveBatchBytes) {
        if (!flushSaveBuffer())
            stopSavingWithError(m_saveLastError);
    }
}

void CanPanel::loadQuickCommands()
{
    QSettings s(quickStorePath(), QSettings::IniFormat);
    m_quickCommands = s.value(QStringLiteral("quick/commands")).toStringList();
    m_quickCombo->clear();
    for (const QString &entry : m_quickCommands) {
        if (entry.split(QLatin1Char('|')).size() < 3)
            continue;
        m_quickCombo->addItem(quickLabel(entry), entry);
    }
}

void CanPanel::saveQuickCommands()
{
    QSettings s(quickStorePath(), QSettings::IniFormat);
    s.setValue(QStringLiteral("quick/commands"), m_quickCommands);
    s.sync();
}

void CanPanel::appendQuickCommand(const QString &idText, bool ext, const QString &dataText,
                                  const QString &note)
{
    const QString base = idText + QLatin1Char('|') + (ext ? QStringLiteral("1") : QStringLiteral("0"))
                       + QLatin1Char('|') + dataText;
    const QString entry = base + QLatin1Char('|') + note.trimmed();
    for (const QString &e : m_quickCommands) {
        const QStringList ep = e.split(QLatin1Char('|'));
        if (ep.size() >= 3 && ep.at(0) == idText
            && ep.at(1) == (ext ? QStringLiteral("1") : QStringLiteral("0"))
            && ep.at(2) == dataText) {
            appendLog(QStringLiteral("快捷指令已存在：%1").arg(quickLabel(e)));
            return;
        }
    }
    m_quickCommands.append(entry);
    saveQuickCommands();
    m_quickCombo->addItem(quickLabel(entry), entry);
    m_quickCombo->setCurrentIndex(m_quickCombo->count() - 1);
    appendLog(QStringLiteral("已保存快捷指令：%1").arg(quickLabel(entry)));
}

void CanPanel::applyQuickCommand(int index)
{
    if (index < 0)
        return;
    const QString entry = m_quickCombo->itemData(index).toString();
    const QStringList p = entry.split(QLatin1Char('|'));
    if (p.size() < 3)
        return;
    m_txIdEdit->setText(p.at(0));
    m_txTypeCombo->setCurrentIndex(p.at(1) == QStringLiteral("1") ? 0 : 1);
    m_txDataEdit->setText(p.at(2));
    appendLog(QStringLiteral("已载入快捷指令：%1").arg(quickLabel(entry)));
}

void CanPanel::saveCurrentQuickCommand()
{
    quint32 id = 0;
    if (!parseTxId(&id)) {
        appendLog(QStringLiteral("ID 非法，无法保存快捷指令"));
        return;
    }
    QByteArray data;
    if (!parseTxData(&data)) {
        appendLog(QStringLiteral("数据非法，无法保存快捷指令"));
        return;
    }
    const bool ext = m_txTypeCombo->currentData().toBool();
    const QString idText = QStringLiteral("0x") + QString::number(id, 16).toUpper();
    QString dataText;
    for (int i = 0; i < data.size(); ++i) {
        if (i) dataText += QLatin1Char(' ');
        dataText += QStringLiteral("%1").arg(quint8(data.at(i)), 2, 16, QLatin1Char('0')).toUpper();
    }

    // 备注可选：留空则只保存 ID/类型/数据
    bool ok = false;
    const QString note = QInputDialog::getText(
        this, QStringLiteral("快捷指令备注"),
        QStringLiteral("备注（可留空）："), QLineEdit::Normal,
        QString(), &ok).trimmed();
    if (!ok)
        return;

    appendQuickCommand(idText, ext, dataText, note);
}

void CanPanel::deleteCurrentQuickCommand()
{
    const int index = m_quickCombo->currentIndex();
    if (index < 0)
        return;
    const QString entry = m_quickCombo->itemData(index).toString();
    m_quickCommands.removeAll(entry);
    saveQuickCommands();
    m_quickCombo->removeItem(index);
    appendLog(QStringLiteral("已删除快捷指令：%1").arg(quickLabel(entry)));
}

void CanPanel::updateRate()
{
    const quint64 delta = m_rxCount - m_lastRate;
    m_lastRate = m_rxCount;
    m_rateLabel->setText(QStringLiteral("速率: %1 帧/s").arg(delta));
    m_countLabel->setText(QStringLiteral("总计: %1").arg(m_rxCount));
}

void CanPanel::onLog(const QString &msg)
{
    appendLog(msg);
}

void CanPanel::onError(const QString &msg)
{
    appendLog(QStringLiteral("[错误] ") + msg);
}

void CanPanel::appendLog(const QString &msg)
{
    m_logEdit->append(msg);
}
