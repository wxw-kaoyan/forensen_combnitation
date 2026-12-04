#include "modules/can/ui/canpanel.h"
#include "modules/can/core/canworker.h"
#include "common/pcanconnection.h"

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

namespace {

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
}

CanPanel::~CanPanel()
{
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
    if (PcanConnection::isDriverAvailable())
        m_driverLabel->setStyleSheet(QStringLiteral("color: #666;"));
    else
        m_driverLabel->setStyleSheet(QStringLiteral("color: #c0392b;"));
    root->addWidget(m_driverLabel);

    // 通道 / 波特率列表
    for (const auto &ch : PcanConnection::availableChannels())
        m_channelCombo->addItem(ch.name, ch.handle);
    for (const auto &bd : PcanConnection::availableBaudrates())
        m_baudCombo->addItem(bd.name, bd.code);
    if (!PcanConnection::isDriverAvailable()) {
        m_driverLabel->setText(QStringLiteral("⚠ 未检测到 PCANBasic.dll，请先安装 PEAK PCAN 驱动"));
        m_connectBtn->setEnabled(false);
    } else {
        m_driverLabel->setText(QStringLiteral("PCAN 驱动可用"));
    }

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
    m_countLabel = new QLabel(QStringLiteral("总计: 0"));
    m_rateLabel = new QLabel(QStringLiteral("速率: 0 帧/s"));
    rxBar->addWidget(m_pauseCheck);
    rxBar->addWidget(m_scrollCheck);
    rxBar->addWidget(m_clearBtn);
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

void CanPanel::onRefreshChannels()
{
    const int cur = m_channelCombo->currentIndex();
    m_channelCombo->clear();
    for (const auto &ch : PcanConnection::availableChannels())
        m_channelCombo->addItem(ch.name, ch.handle);
    if (cur >= 0 && cur < m_channelCombo->count())
        m_channelCombo->setCurrentIndex(cur);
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
    if (m_pauseCheck->isChecked())
        return;
    appendRxRow(id, data, msgType, timestampUs);

    ++m_rxCount;
    m_countLabel->setText(QStringLiteral("总计: %1").arg(m_rxCount));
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
