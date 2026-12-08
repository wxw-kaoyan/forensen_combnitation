// ════════════════════════════════════════════════════════════════
//  parsepanel.cpp — 数据解析面板：加载 / 预处理 / 后台解析 / 导出
//  入口：ParsePanel（UI 槽函数）；解析走 ParserFactory + ParserBase
//  预处理：hex 文本转换、文本化保存的 AA55 日志还原
//  文档：modules/parse/架构说明.md §7
// ════════════════════════════════════════════════════════════════
#include "parsepanel.h"
#include "ui_parsepanel.h"
#include "modules/parse/parser/parserbase.h"
#include "modules/parse/parser/parserfactory.h"
#include "modules/parse/parser/debugstream/debugframeparser.h"
#include "modules/parse/parser/debugstream/eb614debugparser.h"
#include "modules/parse/parser/single/protocolregistry.h"
#include "modules/parse/parser/can/txcanparser.h"
#include "modules/parse/parser/core/frameparser.h"
#include "modules/parse/parser/core/byteorder.h"
#include "columnextract.h"
#include "downsampledialog.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QFile>
#include <QDir>
#include <QMessageBox>
#include <QTextStream>
#include <QDebug>
#include <QtConcurrent/QtConcurrent>
#include <QFutureWatcher>
#include <QDialog>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QComboBox>
#include <QStandardItemModel>
#include <QCheckBox>
#include <QLineEdit>
#include <QGroupBox>
#include <QLabel>
#include <QScrollArea>
#include <QTemporaryFile>
#include <QVector>

// ── 将 hex 文本转换为二进制；非 hex 文本原样返回 ──
// 纯文本记录仪（如 FAIL.DAT）每行是 "aa,55,66,01,..." 的十六进制字节，
// 但整份文件里可能夹着设备命令回显（如 "@SYS CONFIG OK"）等文字行。
// 因此按行解码：只跳过文字行，不影响其余帧；并先做二进制判据防止误转。
static int hexDigitValue(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool isHexSeparator(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == ',' || c == ';' || c == ':';
}

static QByteArray tryDecodeHexText(const QByteArray &raw)
{
    // 二进制判据：出现高位字节即视为二进制，原样返回。
    // 纯二进制帧文件一定含 0xAA(>=0x80) 等高位字节；
    // 文本 hex 记录（即使夹杂设备回显的 ANSI 转义序列 0x1B[..m）全是 ASCII。
    // 控制字符不再拦截：ESC 等终端控制码会随设备回显行一起被按行解析跳过。
    for (char c : raw) {
        if (static_cast<unsigned char>(c) >= 0x80)
            return raw;
    }

    QByteArray bin;
    bin.reserve(raw.size() / 3 + 1);
    int hexLines = 0, textLines = 0;
    const QList<QByteArray> lines = raw.split('\n');
    for (const QByteArray &line : lines) {
        QByteArray hex;
        bool hexOnly = true;
        for (char c : line) {
            if (isHexSeparator(c)) continue;
            if (hexDigitValue(c) < 0) { hexOnly = false; break; }
            hex.append(c);
        }
        // 非 hex 行（设备回显等文字）：跳过，不计入帧数据
        if (!hexOnly || hex.isEmpty() || (hex.size() % 2) != 0) {
            if (!line.trimmed().isEmpty()) ++textLines;
            continue;
        }
        for (int i = 0; i + 1 < hex.size(); i += 2)
            bin.append(static_cast<char>((hexDigitValue(hex.at(i)) << 4)
                                         | hexDigitValue(hex.at(i + 1))));
        ++hexLines;
    }
    // 只要有 >=2 行 hex 就转换：纯文本文件里几乎不会出现连续多行纯 hex，
    // 而串口 hex 记录常夹杂大量设备回显（如本文件 90 行 hex / 236 行文本），
    // 若用 textLines > hexLines 判据会把这类混合文件误判为纯文本而放弃转换，
    // 导致解析器拿到原始文本、找不到 AA 55 帧头。
    if (hexLines < 2)
        return raw;
    return bin;
}

// ════════════════════════════════════════════════════════════════
//  兼容「文本方式保存」的 AA55 二进制日志
//  现象：录制工具把串口字节按 Windows-1252 解码后再以 UTF-8 写文件，
//        并做了换行转换，导致：
//          · 所有 ≥0x80 的字节变成 2 字节（AA → C2 AA）
//          · 二进制里的 0x0A/0x0D 被改写（0A→0D 或 0D→0A），CRC 失配
//  处理：先做 UTF-8→Windows-1252 反变换，再以 CRC32 为判据逐帧把
//        0x0A/0x0D 翻回正确值。仅处理 AA55 帧。
// ════════════════════════════════════════════════════════════════

// Windows-1252 中 0x80~0x9F 的非恒等映射（0x81/8D/8F/90/9D 无定义，按原码处理）
static int cp1252CharToByte(uint ch)
{
    switch (ch) {
    case 0x20AC: return 0x80;  case 0x201A: return 0x82;
    case 0x0192: return 0x83;  case 0x201E: return 0x84;
    case 0x2026: return 0x85;  case 0x2020: return 0x86;
    case 0x2021: return 0x87;  case 0x02C6: return 0x88;
    case 0x2030: return 0x89;  case 0x0160: return 0x8A;
    case 0x2039: return 0x8B;  case 0x0152: return 0x8C;
    case 0x017D: return 0x8E;  case 0x2018: return 0x91;
    case 0x2019: return 0x92;  case 0x201C: return 0x93;
    case 0x201D: return 0x94;  case 0x2022: return 0x95;
    case 0x2013: return 0x96;  case 0x2014: return 0x97;
    case 0x02DC: return 0x98;  case 0x2122: return 0x99;
    case 0x0161: return 0x9A;  case 0x203A: return 0x9B;
    case 0x0153: return 0x9C;  case 0x017E: return 0x9E;
    case 0x0178: return 0x9F;
    default: break;
    }
    if (ch <= 0xFF) return int(ch);
    return -1;
}

static uint32_t readU32LEAt(const char *p)
{
    return byteorder::u32le(reinterpret_cast<const uint8_t *>(p));
}

// 当前帧（AA55 | ID | Len | payload）的 CRC32 是否与帧尾 4 字节一致
static bool aa55CrcMatches(const QByteArray &data, int start, int bodyLen)
{
    const uint8_t *p = reinterpret_cast<const uint8_t *>(data.constData()) + start;
    return FrameParser::computeCrc32(p, bodyLen)
            == readU32LEAt(data.constData() + start + bodyLen);
}

// 在候选位置上枚举 k 个 0x0A<->0x0D 翻转；命中则保留修改
static bool flipNewlineCombos(QByteArray &data, int start, int bodyLen,
                              const QVector<int> &cand, int k, int from,
                              QVector<int> &cur)
{
    if (cur.size() == k) {
        for (int idx : cur) {
            char &c = data[start + idx];
            c = (c == '\x0A') ? '\x0D' : '\x0A';
        }
        if (aa55CrcMatches(data, start, bodyLen))
            return true;
        for (int idx : cur) {
            char &c = data[start + idx];
            c = (c == '\x0A') ? '\x0D' : '\x0A';
        }
        return false;
    }
    for (int i = from; i < cand.size(); ++i) {
        cur.append(cand.at(i));
        if (flipNewlineCombos(data, start, bodyLen, cand, k, i + 1, cur))
            return true;
        cur.removeLast();
    }
    return false;
}

// 逐帧用 CRC 反推被换行转换改写的 0x0A/0x0D（只修 AA55 帧）
static void repairAa55NewlineBytes(QByteArray &data)
{
    const int n = data.size();
    int pos = 0;
    while (pos < n - 1) {
        const int start = FrameParser::findNextFrame(data, pos);
        if (start < 0 || n - start < 6)
            break;
        const uint8_t *p = reinterpret_cast<const uint8_t *>(data.constData()) + start;
        if (!FrameParser::isFrameComplete(p, n - start)) {
            pos = start + 1;
            continue;
        }
        const int len = int(p[4]) | (int(p[5]) << 8);
        const int bodyLen = 6 + len;
        const int total = bodyLen + 4;
        if (n - start < total) {
            pos = start + 1;
            continue;
        }
        pos = start + total;

        if (aa55CrcMatches(data, start, bodyLen))
            continue;                       // 已通过，无需修复

        QVector<int> cand;
        for (int i = 0; i < total; ++i) {
            const uint8_t c = uint8_t(data.at(start + i));
            if (c == 0x0A || c == 0x0D)
                cand.append(i);
        }
        if (cand.isEmpty())
            continue;
        const int maxK = (cand.size() <= 24) ? 4 : 2;
        for (int k = 1; k <= maxK && k <= cand.size(); ++k) {
            QVector<int> cur;
            if (flipNewlineCombos(data, start, bodyLen, cand, k, 0, cur))
                break;
        }
    }
}

// 是否为「文本化保存」的 AA55 二进制日志：是则返回还原后的字节，否则返回空
static QByteArray tryRecoverTextMangledAa55(const QByteArray &raw)
{
    // 直接特征：帧头 0xAA 被 UTF-8 编码为 C2 AA，故必有 "C2 AA 55"
    if (!raw.contains(QByteArray("\xC2\xAA\x55", 3)))
        return {};

    const QString text = QString::fromUtf8(raw);
    if (text.contains(QChar(0xFFFD)))       // 非法 UTF-8，无法可靠还原
        return {};

    QByteArray out;
    out.reserve(text.size());
    for (QChar c : text) {
        const int b = cp1252CharToByte(c.unicode());
        out.append(char(b >= 0 ? b : (c.unicode() & 0xFF)));
    }
    if (out == raw)
        return {};

    // 轻量校验：还原后至少要能找到一帧 CRC 正确的 AA55 帧，避免误判
    int pos = 0, checked = 0;
    bool anyOk = false;
    while (pos < out.size() - 1 && checked < 64) {
        const int start = FrameParser::findNextFrame(out, pos);
        if (start < 0)
            break;
        const uint8_t *p = reinterpret_cast<const uint8_t *>(out.constData()) + start;
        if (!FrameParser::isFrameComplete(p, out.size() - start)) {
            pos = start + 1;
            continue;
        }
        const int len = int(p[4]) | (int(p[5]) << 8);
        if (aa55CrcMatches(out, start, 6 + len)) {
            anyOk = true;
            break;
        }
        pos = start + 6 + len + 4;
        ++checked;
    }
    if (!anyOk)
        return {};

    repairAa55NewlineBytes(out);
    return out;
}

// ── 通用：按帧 ID 列表拆分导出多个 CSV（AG调试流 / 614E-B 共用） ──
static int exportFrameCsvs(const QList<ParsedFrame> &frames, const QString &dir,
                           const QList<ProtocolID> &pids, const QList<QString> &names,
                           QString (*headerFn)(ProtocolID),
                           QString (*formatFn)(ProtocolID, const ParsedFrame &))
{
    int written = 0;
    for (int i = 0; i < pids.size(); ++i) {
        QString text = headerFn(pids[i]);
        for (const auto &f : frames) {
            if (f.protocol == pids[i])
                text += formatFn(pids[i], f);
        }
        QFile file(dir + QLatin1Char('/') + names[i]);
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            file.write(text.toUtf8());
            file.close();
            ++written;
        }
    }
    return written;
}

// ═══════════════════════════════════════════════════════════════
ParsePanel::ParsePanel(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::ParsePanel)
{
    ui->setupUi(this);

    connect(ui->loadFileButton, &QPushButton::clicked, this, &ParsePanel::onLoadFileClicked);
    connect(ui->exportButton,   &QPushButton::clicked, this, &ParsePanel::onExportClicked);
    connect(ui->clearButton,    &QPushButton::clicked, this, &ParsePanel::onClearClicked);
    connect(ui->newCodeButton,  &QPushButton::clicked, this, &ParsePanel::onNewCodeClicked);
    connect(ui->downsampleButton, &QPushButton::clicked, this, &ParsePanel::onDownsampleClicked);
    connect(ui->protocolCombo, QOverload<int>::of(&QComboBox::activated),
            this, &ParsePanel::onProtocolComboActivated);
    setupProtocolCombo();
}

ParsePanel::~ParsePanel()
{
    delete ui;
}

// ═══════════════════════════════════════════════════
//  动态生成协议下拉框（按类分组）
// ═══════════════════════════════════════════════════

void ParsePanel::setupProtocolCombo()
{
    ui->protocolCombo->clear();
    m_comboToParser.clear();

    // 占位项（不可选）
    ui->protocolCombo->addItem(QStringLiteral("请选择协议..."));
    m_comboToParser.append(-1);

    QList<ParserBase*> parsers = ParserFactory::createAll();
    QString lastCategory;
    int parserIndex = 0;
    for (auto *parser : parsers) {
        const QString cat = parser->category();
        if (cat != lastCategory) {
            ui->protocolCombo->addItem(QStringLiteral("── %1 ──").arg(cat));
            m_comboToParser.append(-1);
            lastCategory = cat;
        }
        ui->protocolCombo->addItem(parser->buttonLabel());
        m_comboToParser.append(parserIndex);
        ++parserIndex;
        delete parser;
    }

    // 分类头 / 占位项设为不可选
    if (auto *model = qobject_cast<QStandardItemModel*>(ui->protocolCombo->model())) {
        for (int i = 0; i < m_comboToParser.size(); ++i) {
            if (m_comboToParser.at(i) < 0 && model->item(i))
                model->item(i)->setEnabled(false);
        }
    }

    ui->protocolCombo->setCurrentIndex(0);
}

// ═══════════════════════════════════════════════════
//  加载文件
// ═══════════════════════════════════════════════════

void ParsePanel::onLoadFileClicked()
{
    QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("选择二进制数据文件"),
        QString(), QStringLiteral("数据文件 (*.bin *.dat *.log *.raw *.blf *.txt *.trc *.asc);;"
                                  "AimRT 录包 (*.mcap);;BLF文件 (*.blf);;所有文件 (*)"));
    if (path.isEmpty()) return;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, QStringLiteral("加载失败"), QStringLiteral("无法打开文件。"));
        return;
    }

    // 先彻底释放上一次的解析结果与原始数据，再读入新文件，
    // 避免新旧数据同时驻留导致内存峰值翻倍
    releaseParsedData();
    QByteArray().swap(m_rawData);

    // AimRT 录包（MCAP）动辄上百兆，其解析只用文件路径（数据由脚本直接读取），
    // 因此只取头部少量字节作为"已加载"标记，避免整包读进内存
    if (path.endsWith(QStringLiteral(".mcap"), Qt::CaseInsensitive)) {
        m_rawData = file.read(1024);
        m_recoveredFromText = false;
    } else {
        const QByteArray raw = file.readAll();
        QByteArray converted = tryDecodeHexText(raw);
        m_recoveredFromText = false;
        // 不是 hex 文本时，再尝试「文本方式保存」的 AA55 二进制日志还原
        if (converted == raw) {
            const QByteArray recovered = tryRecoverTextMangledAa55(raw);
            if (!recovered.isEmpty()) {
                converted = recovered;
                m_recoveredFromText = true;
            }
        }
        m_rawData = converted;
    }
    file.close();

    ui->protocolCombo->setCurrentIndex(0);

    m_filePath = path;
    updateFileInfo();
}

// 释放上一次解析占用的内存。
// 注意：clear() 只析构元素、不释放已分配的 capacity，
// 大文件（几十万帧）下残留会很明显，因此用 swap 与临时空对象交换强制归还。
void ParsePanel::releaseParsedData()
{
    ui->outputTextEdit->clear();
    QString().swap(m_cachedFullText);
    QString().swap(m_cachedCsvPath);
    QList<ParsedFrame>().swap(m_cachedFrames);
    m_activeProtocolId = ProtocolID::Unknown;
}

void ParsePanel::updateFileInfo()
{
    QFileInfo fi(m_filePath);
    ui->filePathLabel->setText(fi.fileName());
    ui->fileInfoLabel->setText(
        QStringLiteral("大小:%1KB").arg(fi.size() / 1024.0, 0, 'f', 1));
}

void ParsePanel::setComboEnabled(bool enabled)
{
    ui->protocolCombo->setEnabled(enabled);
}

// ═══════════════════════════════════════════════════
//  协议下拉选择 → 后台线程解析
// ═══════════════════════════════════════════════════

void ParsePanel::onProtocolComboActivated(int index)
{
    const int parserIdx = (index >= 0 && index < m_comboToParser.size())
                              ? m_comboToParser.at(index) : -1;
    if (parserIdx < 0)
        return;  // 分类头 / 占位项不可选

    if (m_rawData.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先加载文件。"));
        ui->protocolCombo->setCurrentIndex(0);
        return;
    }

    bool skipCrc = !ui->crcCheckBox->isChecked();
    bool isBlf = m_filePath.endsWith(".blf", Qt::CaseInsensitive);
    // CAN 日志：BLF 二进制 或 文本 .log/.txt
    bool isCanLog = isBlf
                    || m_filePath.endsWith(".log", Qt::CaseInsensitive)
                    || m_filePath.endsWith(".txt", Qt::CaseInsensitive)
                    || m_filePath.endsWith(".trc", Qt::CaseInsensitive)
                    || m_filePath.endsWith(".asc", Qt::CaseInsensitive);

    // 快速校验：检查协议/文件类型匹配
    {
        QList<ParserBase*> tmp = ParserFactory::createAll();
        if (parserIdx < tmp.size()) {
            ParserBase *p = tmp[parserIdx];
            const ProtocolID pid = p->protocolId();
            // 仅支持 CAN 日志(BLF / .log / .txt)的协议：
            //   联试_CAN981 / 原极CAN调试协议 / A3协议解析
            const bool canProtocol = (pid == ProtocolID::Can_RTK
                                      || pid == ProtocolID::LsNav_Gps
                                      || pid == ProtocolID::LsImuLog
                                      || pid == ProtocolID::A3_Imu);
            if (isBlf && !canProtocol) {
                QMessageBox::information(this, QStringLiteral("提示"),
                    QStringLiteral("BLF 文件请使用 联试_CAN981 / 原极CAN调试协议 / A3协议解析 协议解析。"));
                ui->protocolCombo->setCurrentIndex(0);
                qDeleteAll(tmp);
                return;
            }
            if (!isCanLog && canProtocol) {
                QMessageBox::information(this, QStringLiteral("提示"),
                    QStringLiteral("联试_CAN981 / 原极CAN调试协议 / A3协议解析 仅支持 BLF 或 CAN 文本日志(.log/.txt)。"));
                ui->protocolCombo->setCurrentIndex(0);
                qDeleteAll(tmp);
                return;
            }

            // AimRT 录包（MCAP）与普通数据文件互不通用
            const bool isMcap = m_filePath.endsWith(QStringLiteral(".mcap"), Qt::CaseInsensitive);
            const bool bagProtocol = isAimrtBagProtocol(pid);
            if (isMcap && !bagProtocol) {
                QMessageBox::information(this, QStringLiteral("提示"),
                    QStringLiteral("MCAP 录包请使用「AimRT IMU 录包(MCAP)」协议解析。"));
                ui->protocolCombo->setCurrentIndex(0);
                qDeleteAll(tmp);
                return;
            }
            if (!isMcap && bagProtocol) {
                QMessageBox::information(this, QStringLiteral("提示"),
                    QStringLiteral("「AimRT IMU 录包(MCAP)」仅支持 .mcap 文件。"));
                ui->protocolCombo->setCurrentIndex(0);
                qDeleteAll(tmp);
                return;
            }
        }
        qDeleteAll(tmp);
    }

    // 禁用下拉框，显示「解析中...」
    m_parsing = true;
    setComboEnabled(false);
    ui->outputTextEdit->setPlainText(QStringLiteral("解析中..."));
    ui->fileInfoLabel->setText(QStringLiteral("解析中..."));

    // 后台线程解析
    auto *watcher = new QFutureWatcher<ParseResult>(this);
    connect(watcher, &QFutureWatcher<ParseResult>::finished, this,
            [this, watcher]() {
        ParseResult result = watcher->result();
        ui->outputTextEdit->setPlainText(result.displayText);
        ui->fileInfoLabel->setText(m_recoveredFromText
                                   ? result.infoText + QStringLiteral(" | 已还原文本化日志")
                                   : result.infoText);
        m_cachedFullText = result.fullText;
        m_cachedCsvPath  = result.externalCsvPath;
        m_cachedFrames   = result.frames;
        m_cachedHasCsv   = result.hasCsvHeader;
        m_activeProtocolId = result.protocolId;
        watcher->deleteLater();
        m_parsing = false;
        setComboEnabled(true);
    });

    QByteArray data = m_rawData;
    QString fpath = m_filePath;
    watcher->setFuture(QtConcurrent::run([=]() {
        return doParse(parserIdx, skipCrc, data, fpath);
    }));
}

// ═══════════════════════════════════════════════════
//  后台线程执行的解析逻辑
// ═══════════════════════════════════════════════════

ParseResult ParsePanel::doParse(int protocolIndex, bool skipCrc,
                                const QByteArray &rawData,
                                const QString &filePath)
{
    QList<ParserBase*> parsers = ParserFactory::createAll();
    if (protocolIndex < 0 || protocolIndex >= parsers.size()) {
        qDeleteAll(parsers);
        ParseResult result;
        result.displayText = QStringLiteral("（解析器索引无效）\n");
        result.infoText = QStringLiteral("错误");
        return result;
    }

    ParserBase *parser = parsers[protocolIndex];
    parser->setSkipCrc(skipCrc);

    // 统一入口：多态分发，doParse 不识别具体协议类型
    ParseResult result = parser->parseToResult(rawData, filePath);

    qDeleteAll(parsers);
    return result;
}

// ═══════════════════════════════════════════════════
//  New Code — 字段选择 + 重新编码导出
// ═══════════════════════════════════════════════════

void ParsePanel::onNewCodeClicked()
{
    ColumnExtractDialog dlg(this);
    dlg.exec();
}

void ParsePanel::onDownsampleClicked()
{
    DownsampleDialog dlg(this);
    dlg.exec();
}

// ═══════════════════════════════════════════════════
//  导出
// ═══════════════════════════════════════════════════

void ParsePanel::exportAimrtBags()
{
    const QString dir = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择 AimRT IMU CSV 导出目录"));
    if (dir.isEmpty()) return;

    const QStringList files =
        QDir(m_cachedCsvPath).entryList({QStringLiteral("*.csv")}, QDir::Files);
    if (files.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导出失败"),
                             QStringLiteral("输出目录里没有找到 CSV：\n%1").arg(m_cachedCsvPath));
        return;
    }

    int copied = 0;
    qint64 total = 0;
    for (const QString &name : files) {
        const QString src = QDir(m_cachedCsvPath).filePath(name);
        const QString dst = QDir(dir).filePath(name);
        QFile::remove(dst);   // 目标已存在时 QFile::copy 会失败
        if (QFile::copy(src, dst)) {
            ++copied;
            total += QFileInfo(dst).size();
        }
    }
    if (copied == files.size()) {
        QMessageBox::information(this, QStringLiteral("导出成功"),
            QStringLiteral("已导出 %1 个 CSV，共 %2 MB\n%3")
                .arg(copied).arg(total / 1024.0 / 1024.0, 0, 'f', 1).arg(dir));
    } else {
        QMessageBox::warning(this, QStringLiteral("导出部分失败"),
            QStringLiteral("成功 %1 / %2 个 CSV").arg(copied).arg(files.size()));
    }
}

void ParsePanel::exportKaixinCsv()
{
    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出凯芯 CSV"),
        QStringLiteral("kaixin_data.csv"),
        QStringLiteral("CSV文件 (*.csv);;所有文件 (*)"));
    if (path.isEmpty()) return;
    if (QFile::copy(m_cachedCsvPath, path)) {
        QFile src(m_cachedCsvPath);
        qint64 size = src.size();
        QMessageBox::information(this, QStringLiteral("导出成功"),
            QStringLiteral("已保存 %1 KB").arg(size / 1024.0, 0, 'f', 1));
    } else {
        // 可能目标已存在，先删再试
        QFile::remove(path);
        if (QFile::copy(m_cachedCsvPath, path)) {
            QFile src(m_cachedCsvPath);
            QMessageBox::information(this, QStringLiteral("导出成功"),
                QStringLiteral("已保存 %1 KB").arg(src.size() / 1024.0, 0, 'f', 1));
        } else {
            QMessageBox::warning(this, QStringLiteral("导出失败"),
                QStringLiteral("无法写入: %1").arg(path));
        }
    }
}

void ParsePanel::exportGroupedFrames(const QString &dialogTitle,
                                     const QString &emptyHint,
                                     const QList<ProtocolID> &pids,
                                     const QList<QString> &names,
                                     QString (*headerFn)(ProtocolID),
                                     QString (*formatFn)(ProtocolID, const ParsedFrame &))
{
    if (m_cachedFrames.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), emptyHint);
        return;
    }
    const QString dir = QFileDialog::getExistingDirectory(this, dialogTitle);
    if (dir.isEmpty()) return;
    const int written = exportFrameCsvs(m_cachedFrames, dir, pids, names, headerFn, formatFn);
    QMessageBox::information(this, QStringLiteral("导出成功"),
                             QStringLiteral("已导出 %1 个 CSV 到 %2")
                                 .arg(written).arg(dir));
}

void ParsePanel::exportDefaultText()
{
    QString text = m_cachedFullText;
    if (text.isEmpty()) {
        text = ui->outputTextEdit->toPlainText();
        if (text.isEmpty()) return;
    }

    // 是否为 CSV：优先用解析器自身的 csvHeader 判定（覆盖未注册描述符的协议）
    const ProtocolDescriptor *desc = findProtocol(m_activeProtocolId);
    bool isCsv = m_cachedHasCsv || (desc && !desc->csvHeader.isEmpty());
    if (!isCsv) {
        isCsv = text.startsWith("UTC天数") ||
                text.startsWith("Timer(us)") ||
                text.startsWith("GPS(ms)") ||
                text.startsWith("GPS周秒") ||
                text.startsWith("计数器");
    }
    QString defaultExt = isCsv ? QStringLiteral(".csv") : QStringLiteral(".txt");
    QString defaultPath = QStringLiteral("parse_result") + defaultExt;

    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出解析结果"), defaultPath,
        isCsv ? QStringLiteral("CSV文件 (*.csv);;所有文件 (*)")
              : QStringLiteral("文本文件 (*.txt);;所有文件 (*)"));
    if (path.isEmpty()) return;

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, QStringLiteral("导出失败"),
                             QStringLiteral("无法写入: %1").arg(f.errorString()));
        return;
    }
    f.write(text.toUtf8());
    f.close();

    QMessageBox::information(this, QStringLiteral("导出成功"),
                             QStringLiteral("已保存 %1 KB").arg(f.size() / 1024.0, 0, 'f', 1));
}

void ParsePanel::onExportClicked()
{
    // AimRT 录包：每个话题一个 CSV（共 2 个），导出到用户选择的目录
    if (isAimrtBagProtocol(m_activeProtocolId) && !m_cachedCsvPath.isEmpty()
        && QFileInfo(m_cachedCsvPath).isDir()) {
        exportAimrtBags();
        return;
    }

    // 凯芯数据：直接复制临时 CSV 到用户选择的位置
    if (isKaixinProtocol(m_activeProtocolId) && !m_cachedCsvPath.isEmpty()) {
        exportKaixinCsv();
        return;
    }

    // DEBUG 调试数据：按帧 ID 导出 6 个 CSV
    if (isDebugProtocol(m_activeProtocolId)) {
        exportGroupedFrames(
            QStringLiteral("选择 DEBUG 数据导出目录"),
            QStringLiteral("请先解析调试数据后再导出。"),
            {ProtocolID::Debug_IMU, ProtocolID::Debug_GPS, ProtocolID::Debug_DRTK,
             ProtocolID::Debug_OD, ProtocolID::Debug_KF, ProtocolID::Debug_Param},
            {QStringLiteral("debug_0x51_组合导航IMU.csv"),
             QStringLiteral("debug_0x52_GNSS定位.csv"),
             QStringLiteral("debug_0x53_双天线RTK.csv"),
             QStringLiteral("debug_0x54_轮速.csv"),
             QStringLiteral("debug_0x55_卡尔曼滤波.csv"),
             QStringLiteral("debug_0x56_参数.csv")},
            &DebugFrameParser::csvHeaderFor,
            &DebugFrameParser::formatFrameFor);
        return;
    }

    // 614E-B / FS982U 调试数据：按帧 ID 导出
    if (isEb614Protocol(m_activeProtocolId)) {
        exportGroupedFrames(
            QStringLiteral("选择 614E-B/982U 数据导出目录"),
            QStringLiteral("请先解析 614E-B/982U 调试数据后再导出。"),
            {ProtocolID::Eb614_IMU, ProtocolID::Eb614_GPS, ProtocolID::Eb614_KF,
             ProtocolID::Fs982u_DRTK, ProtocolID::Fs982u_KF,
             ProtocolID::Fs982u_Param, ProtocolID::Fs982u_Increment},
            {QStringLiteral("614EB_0x0101_IMU.csv"),
             QStringLiteral("614EB_0x0111_GNSS.csv"),
             QStringLiteral("614EB_0x0131_KF.csv"),
             QStringLiteral("982U_0x0112_双天线航向.csv"),
             QStringLiteral("982U_0x0151_KF在线量.csv"),
             QStringLiteral("982U_0x0160_在线参数.csv"),
             QStringLiteral("982U_0x0106_增量数据.csv")},
            &Eb614DebugParser::csvHeaderFor,
            &Eb614DebugParser::formatFrameFor);
        return;
    }

    // 原极CAN调试协议：按包组分导出 3 个 CSV（IMU 100Hz / GNSS 20Hz / 参数）
    if (isLsNavProtocol(m_activeProtocolId)) {
        exportGroupedFrames(
            QStringLiteral("选择 原极CAN调试协议 数据导出目录"),
            QStringLiteral("请先解析 原极CAN调试协议 数据后再导出。"),
            {ProtocolID::LsNav_Imu, ProtocolID::LsNav_Gps, ProtocolID::LsNav_Param},
            {QStringLiteral("原极CAN调试_IMU_100Hz.csv"),
             QStringLiteral("原极CAN调试_GNSS_20Hz.csv"),
             QStringLiteral("原极CAN调试_参数.csv")},
            &LsNavParser::csvHeaderFor,
            &LsNavParser::formatFrameFor);
        return;
    }

    // 原极CAN协议：七组(姿态/陀螺/加表/周内秒/经纬度/高程/速度)分导出 7 个 CSV
    if (isTxProtocol(m_activeProtocolId)) {
        exportGroupedFrames(
            QStringLiteral("选择 原极CAN协议 数据导出目录"),
            QStringLiteral("请先解析 原极CAN协议 数据后再导出。"),
            {ProtocolID::Tx_Att, ProtocolID::Tx_Gyro, ProtocolID::Tx_Accel,
             ProtocolID::Tx_Sec, ProtocolID::Tx_Pos, ProtocolID::Tx_Height, ProtocolID::Tx_Vel},
            {QStringLiteral("原极CAN_表9_0x19FFCC_姿态.csv"),
             QStringLiteral("原极CAN_表10_0x19FFCD_陀螺.csv"),
             QStringLiteral("原极CAN_表11_0x19FFCE_加表.csv"),
             QStringLiteral("原极CAN_表12_0x19FFCE9B_周内秒.csv"),
             QStringLiteral("原极CAN_表13_0x19CCFF_经纬度.csv"),
             QStringLiteral("原极CAN_表14_0x19CCFF9B_高程.csv"),
             QStringLiteral("原极CAN_表15_0x19FFD2_速度.csv")},
            &TxCanParser::csvHeaderFor,
            &TxCanParser::formatFrameFor);
        return;
    }

    exportDefaultText();
}

void ParsePanel::onClearClicked()
{
    releaseParsedData();
    ui->protocolCombo->setCurrentIndex(0);
}
