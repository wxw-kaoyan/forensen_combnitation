#include "modules/can/ui/canpanel.h"
#include "modules/can/core/canworker.h"
#include "common/pcanconnection.h"
#include "modules/parse/parser/can/txcanparser.h"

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
#include <QMessageBox>
#include <QDateTime>
#include <cstring>

namespace {

// 解析表固定行序：姿态/陀螺/加表/周内秒/经纬度/高程/速度
int rowForProtocol(ProtocolID pid)
{
    switch (pid) {
    case ProtocolID::Tx_Att:    return 0;
    case ProtocolID::Tx_Gyro:   return 1;
    case ProtocolID::Tx_Accel:  return 2;
    case ProtocolID::Tx_Sec:    return 3;
    case ProtocolID::Tx_Pos:    return 4;
    case ProtocolID::Tx_Height: return 5;
    case ProtocolID::Tx_Vel:    return 6;
    default:                    return -1;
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
{
    buildUi();
    startWorker();

    // 周期发送定时器（UI 线程触发，经队列投递到工作线程）
    m_periodTimer = new QTimer(this);
    connect(m_periodTimer, &QTimer::timeout, this, &CanPanel::onSendClicked);

    // 接收速率统计（1s 刷新）
    m_rateTimer = new QTimer(this);
    connect(m_rateTimer, &QTimer::timeout, this, &CanPanel::updateRate);
    m_rateTimer->start(1000);

    // 解析结果表刷新（100ms，避免逐帧刷新表格拖慢 UI）
    m_parseTimer = new QTimer(this);
    connect(m_parseTimer, &QTimer::timeout, this, &CanPanel::refreshParsedTable);
    m_parseTimer->start(100);
}

CanPanel::~CanPanel()
{
    if (m_saveFile.isOpen()) {
        m_saveFile.flush();
        m_saveFile.close();
    }
    stopWorker();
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
    m_refreshBtn = new QPushButton(QStringLiteral("刷新"));
    m_connectBtn = new QPushButton(QStringLiteral("连接"));
    m_statusLabel = new QLabel(QStringLiteral("未连接"));

    connLay->addWidget(new QLabel(QStringLiteral("通道:")));
    connLay->addWidget(m_channelCombo);
    connLay->addWidget(new QLabel(QStringLiteral("波特率:")));
    connLay->addWidget(m_baudCombo);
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
    refreshChannelList();

    // ── 发送 ──
    auto *txGroup = new QGroupBox(QStringLiteral("发送"), this);
    auto *txLay = new QHBoxLayout(txGroup);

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
    root->addWidget(txGroup);

    // ── 接收 ──
    auto *rxGroup = new QGroupBox(QStringLiteral("接收"), this);
    auto *rxLay = new QVBoxLayout(rxGroup);

    auto *rxBar = new QHBoxLayout;
    m_pauseCheck = new QCheckBox(QStringLiteral("暂停刷新"));
    m_scrollCheck = new QCheckBox(QStringLiteral("自动滚动"));
    m_scrollCheck->setChecked(true);
    m_clearBtn = new QPushButton(QStringLiteral("清空"));
    m_saveBtn = new QPushButton(QStringLiteral("保存"));
    m_countLabel = new QLabel(QStringLiteral("总计: 0"));
    m_rateLabel = new QLabel(QStringLiteral("速率: 0 帧/s"));
    rxBar->addWidget(m_pauseCheck);
    rxBar->addWidget(m_scrollCheck);
    rxBar->addWidget(m_clearBtn);
    rxBar->addWidget(m_saveBtn);
    rxBar->addSpacing(16);
    rxBar->addWidget(m_countLabel);
    rxBar->addWidget(m_rateLabel);
    rxBar->addStretch();
    rxLay->addLayout(rxBar);

    m_rxTable = new QTableWidget(0, 5);
    m_rxTable->setHorizontalHeaderLabels(
        {QStringLiteral("时间(s)"), QStringLiteral("ID"),
         QStringLiteral("类型"), QStringLiteral("长度"),
         QStringLiteral("数据")});
    m_rxTable->verticalHeader()->setVisible(false);
    m_rxTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_rxTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_rxTable->horizontalHeader()->setStretchLastSection(true);
    m_rxTable->setColumnWidth(0, 110);
    m_rxTable->setColumnWidth(1, 110);
    m_rxTable->setColumnWidth(2, 70);
    m_rxTable->setColumnWidth(3, 60);
    rxLay->addWidget(m_rxTable);
    root->addWidget(rxGroup, 1);

    // ── 实时解析（同星/原极 CAN，末字节=设备地址）──
    auto *parseGroup = new QGroupBox(QStringLiteral("实时解析（同星/原极 CAN）"), this);
    auto *parseLay = new QVBoxLayout(parseGroup);

    auto *parseBar = new QHBoxLayout;
    m_parseCheck = new QCheckBox(QStringLiteral("启用解析"));
    m_parseCheck->setChecked(true);
    m_parseCountLabel = new QLabel(QStringLiteral("已解析: 0 帧"));
    parseBar->addWidget(m_parseCheck);
    parseBar->addSpacing(16);
    parseBar->addWidget(m_parseCountLabel);
    parseBar->addStretch();
    parseLay->addLayout(parseBar);

    m_parseTable = new QTableWidget(kParseRows, 4);
    m_parseTable->setHorizontalHeaderLabels(
        {QStringLiteral("类型"), QStringLiteral("帧ID(设备地址)"),
         QStringLiteral("解析值"), QStringLiteral("帧数")});
    m_parseTable->verticalHeader()->setVisible(false);
    m_parseTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_parseTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_parseTable->horizontalHeader()->setStretchLastSection(true);
    m_parseTable->setColumnWidth(0, 90);
    m_parseTable->setColumnWidth(1, 190);
    m_parseTable->setColumnWidth(2, 520);
    const QStringList rowNames = {
        QStringLiteral("姿态"), QStringLiteral("陀螺"), QStringLiteral("加表"),
        QStringLiteral("周内秒"), QStringLiteral("经纬度"),
        QStringLiteral("高程"), QStringLiteral("速度")};
    for (int r = 0; r < kParseRows; ++r) {
        m_parseTable->setItem(r, 0, new QTableWidgetItem(rowNames.at(r)));
        m_parseTable->setItem(r, 1, new QTableWidgetItem(QStringLiteral("-")));
        m_parseTable->setItem(r, 2, new QTableWidgetItem(QStringLiteral("-")));
        m_parseTable->setItem(r, 3, new QTableWidgetItem(QStringLiteral("0")));
    }
    m_parseTable->setMinimumHeight(190);
    parseLay->addWidget(m_parseTable);
    root->addWidget(parseGroup);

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
    if (m_channelCombo->currentIndex() < 0 || m_baudCombo->currentIndex() < 0) {
        appendLog(QStringLiteral("请先选择通道与波特率"));
        return;
    }
    const int ch = m_channelCombo->currentData().toInt();
    const int bd = m_baudCombo->currentData().toInt();
    emit requestOpen(ch, bd);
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
    if (compact.size() > 16)   // 8 字节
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
        appendLog(QStringLiteral("数据非法（十六进制、最多 8 字节）"));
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
    handleParsedFrame(id, data, timestampUs);

    // 录制原始帧：与界面暂停刷新无关，暂停时仍持续写入文件
    if (m_saving)
        writeSaveFrame(id, data, msgType, timestampUs);

    if (m_pauseCheck->isChecked())
        return;
    appendRxRow(id, data, msgType, timestampUs);

    ++m_rxCount;
    m_countLabel->setText(QStringLiteral("总计: %1").arg(m_rxCount));
}

// 实时解析一帧：按扩展帧 ID 末字节判定协议 → 解码 → 存入对应行的最新值
void CanPanel::handleParsedFrame(quint32 id, const QByteArray &data, quint64 timestampUs)
{
    Q_UNUSED(timestampUs);
    if (!m_parseCheck->isChecked())
        return;
    if (data.size() < 8)
        return;

    const ProtocolID pid = TxCanParser::classifyByCanId(id);
    if (pid == ProtocolID::Unknown) {
        ++m_unknownCount;
        return;
    }
    const int row = rowForProtocol(pid);
    if (row < 0)
        return;

    uint8_t d[8];
    for (int i = 0; i < 8; ++i)
        d[i] = static_cast<uint8_t>(data.at(i));

    ParsedFrame f;
    std::memset(&f, 0, sizeof(f));
    f.protocol      = pid;
    f.frameId       = static_cast<uint16_t>(id & 0xFFFFu);
    f.payloadLength = 8;
    f.crcOk         = true;
    if (!TxCanParser::decodeFrame(pid, d, 0.0, f))
        return;

    QStringList v;
    switch (pid) {
    case ProtocolID::Tx_Att: {
        const auto &a = f.txAtt;
        v << QStringLiteral("横滚 %1°   俯仰 %2°   航向 %3°   航迹 %4°")
                 .arg(a.roll, 0, 'f', 2).arg(a.pitch, 0, 'f', 2)
                 .arg(a.yaw, 0, 'f', 2).arg(a.track, 0, 'f', 2);
        break;
    }
    case ProtocolID::Tx_Gyro: {
        const auto &g = f.txGyro;
        v << QStringLiteral("X %1   Y %2   Z %3  (°/s)")
                 .arg(g.gyro[0], 0, 'f', 3).arg(g.gyro[1], 0, 'f', 3)
                 .arg(g.gyro[2], 0, 'f', 3);
        break;
    }
    case ProtocolID::Tx_Accel: {
        const auto &a = f.txAccel;
        const QString st = QString::number(a.status, 16).toUpper()
                               .rightJustified(4, QLatin1Char('0'));
        v << QStringLiteral("X %1   Y %2   Z %3  (g)   状态 0x%4")
                 .arg(a.accel[0], 0, 'f', 3).arg(a.accel[1], 0, 'f', 3)
                 .arg(a.accel[2], 0, 'f', 3).arg(st);
        break;
    }
    case ProtocolID::Tx_Sec: {
        const auto &s = f.txSec;
        v << QStringLiteral("周内秒 %1 ms   安装偏差 %2   方向 %3")
                 .arg(s.weekMs).arg(s.antBiasRaw)
                 .arg(txVelDirText(s.velDirection));
        break;
    }
    case ProtocolID::Tx_Pos: {
        const auto &p = f.txPos;
        v << QStringLiteral("纬度 %1   经度 %2")
                 .arg(p.lat, 0, 'f', 7).arg(p.lon, 0, 'f', 7);
        break;
    }
    case ProtocolID::Tx_Height: {
        const auto &h = f.txHeight;
        v << QStringLiteral("椭球高 %1 m   周内秒 %2 ms")
                 .arg(h.height, 0, 'f', 3).arg(h.weekMs);
        break;
    }
    case ProtocolID::Tx_Vel: {
        const auto &vv = f.txVel;
        v << QStringLiteral("北 %1   东 %2   地 %3   地速 %4  (m/s)")
                 .arg(vv.vn, 0, 'f', 3).arg(vv.ve, 0, 'f', 3)
                 .arg(vv.vd, 0, 'f', 3).arg(vv.gspeed, 0, 'f', 3);
        break;
    }
    default:
        return;
    }

    m_parsedId[row]     = id;
    m_parsedValues[row] = v;
    m_parsedValid[row]  = true;
    ++m_parsedN[row];
    ++m_parsedCount;
}

// 100ms 定时刷新解析表（只刷新数值，不重建行）
void CanPanel::refreshParsedTable()
{
    for (int r = 0; r < kParseRows; ++r) {
        if (!m_parsedValid[r])
            continue;
        const uint8_t addr = static_cast<uint8_t>(m_parsedId[r] & 0xFFu);
        const QString idText = QStringLiteral("0x%1（设备 0x%2）")
            .arg(QString::number(m_parsedId[r], 16).toUpper()
                     .rightJustified(8, QLatin1Char('0')))
            .arg(QString::number(addr, 16).toUpper()
                     .rightJustified(2, QLatin1Char('0')));
        m_parseTable->item(r, 1)->setText(idText);
        m_parseTable->item(r, 2)->setText(m_parsedValues[r].join(QStringLiteral("  ")));
        m_parseTable->item(r, 3)->setText(QString::number(m_parsedN[r]));
    }
    m_parseCountLabel->setText(
        QStringLiteral("已解析: %1 帧（未识别 %2）")
            .arg(m_parsedCount).arg(m_unknownCount));
}

void CanPanel::appendRxRow(quint32 id, const QByteArray &data,
                           quint8 msgType, quint64 timestampUs)
{
    if (m_firstTs == 0)
        m_firstTs = timestampUs;
    const double t = (timestampUs >= m_firstTs)
                         ? double(timestampUs - m_firstTs) / 1e6
                         : 0.0;

    QString hex;
    for (int i = 0; i < data.size(); ++i) {
        if (i) hex += QLatin1Char(' ');
        hex += QStringLiteral("%1").arg(quint8(data.at(i)), 2, 16, QLatin1Char('0')).toUpper();
    }
    QString type = (msgType & 0x02) ? QStringLiteral("扩展") : QStringLiteral("标准");
    if (msgType & 0x01)
        type += QStringLiteral(" RTR");
    const QString idText = (msgType & 0x02)
        ? QStringLiteral("0x") + QString::number(id, 16).toUpper().rightJustified(8, QLatin1Char('0'))
        : QStringLiteral("0x") + QString::number(id, 16).toUpper().rightJustified(3, QLatin1Char('0'));

    // 超限丢弃最旧行，避免长时间运行内存膨胀
    if (m_rxTable->rowCount() >= kMaxRxRows)
        m_rxTable->removeRow(0);

    const int row = m_rxTable->rowCount();
    m_rxTable->insertRow(row);
    m_rxTable->setItem(row, 0, new QTableWidgetItem(QStringLiteral("%1").arg(t, 0, 'f', 6)));
    m_rxTable->setItem(row, 1, new QTableWidgetItem(idText));
    m_rxTable->setItem(row, 2, new QTableWidgetItem(type));
    m_rxTable->setItem(row, 3, new QTableWidgetItem(QString::number(data.size())));
    m_rxTable->setItem(row, 4, new QTableWidgetItem(hex));

    if (m_scrollCheck->isChecked())
        m_rxTable->scrollToBottom();
}

void CanPanel::onClearRx()
{
    m_rxTable->setRowCount(0);
    m_rxCount = 0;
    m_lastRate = 0;
    m_firstTs = 0;
    m_countLabel->setText(QStringLiteral("总计: 0"));
    m_rateLabel->setText(QStringLiteral("速率: 0 帧/s"));

    // 解析结果一并清空
    m_parsedCount = 0;
    m_unknownCount = 0;
    for (int r = 0; r < kParseRows; ++r) {
        m_parsedValid[r] = false;
        m_parsedId[r] = 0;
        m_parsedN[r] = 0;
        m_parsedValues[r].clear();
        m_parseTable->item(r, 1)->setText(QStringLiteral("-"));
        m_parseTable->item(r, 2)->setText(QStringLiteral("-"));
        m_parseTable->item(r, 3)->setText(QStringLiteral("0"));
    }
    m_parseCountLabel->setText(QStringLiteral("已解析: 0 帧"));
}

// 保存原始 CAN 帧：点击开始录制（选文件），再次点击停止并关闭
void CanPanel::onSaveClicked()
{
    if (m_saving) {
        m_saving = false;
        if (m_saveFile.isOpen()) {
            m_saveFile.flush();
            m_saveFile.close();
        }
        m_saveBtn->setText(QStringLiteral("保存"));
        appendLog(QStringLiteral("已停止保存，共写入 %1 帧").arg(m_saveFrames));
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

    // UTF-8 BOM，避免 Excel 打开中文表头乱码
    m_saveFile.write("\xEF\xBB\xBF");
    m_saveFile.write("相对时间(s),设备时间戳(us),ID,帧类型,长度,数据(hex)\r\n");

    m_saving = true;
    m_saveFrames = 0;
    m_saveFirstTs = 0;
    m_saveBtn->setText(QStringLiteral("停止保存"));
    appendLog(QStringLiteral("开始保存到 %1").arg(path));
}

// 写入一帧原始数据到当前保存文件
void CanPanel::writeSaveFrame(quint32 id, const QByteArray &data,
                              quint8 msgType, quint64 timestampUs)
{
    if (!m_saveFile.isOpen())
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
    QString type = (msgType & 0x02) ? QStringLiteral("扩展") : QStringLiteral("标准");
    if (msgType & 0x01)
        type += QStringLiteral(" RTR");
    const QString idText = (msgType & 0x02)
        ? QStringLiteral("0x") + QString::number(id, 16).toUpper().rightJustified(8, QLatin1Char('0'))
        : QStringLiteral("0x") + QString::number(id, 16).toUpper().rightJustified(3, QLatin1Char('0'));

    const QString row = QStringLiteral("%1,%2,%3,%4,%5,%6\r\n")
        .arg(t, 0, 'f', 6).arg(timestampUs).arg(idText).arg(type)
        .arg(data.size()).arg(hex);
    m_saveFile.write(row.toUtf8());
    m_saveFile.flush();
    ++m_saveFrames;
}

void CanPanel::updateRate()
{
    const quint64 delta = m_rxCount - m_lastRate;
    m_lastRate = m_rxCount;
    m_rateLabel->setText(QStringLiteral("速率: %1 帧/s").arg(delta));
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
