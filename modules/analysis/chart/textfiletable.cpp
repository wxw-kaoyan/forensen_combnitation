#include "textfiletable.h"

#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStringConverter>
#include <QTemporaryDir>

// ════════════════════════════════════════════════════════════════
//  文本/Excel 表格加载（自原 modules/parse/columnextract.cpp 迁入）
// ════════════════════════════════════════════════════════════════

// ── 识别分隔符 ──
static QChar detectDelimiter(const QString &line)
{
    int comma = line.count(',');
    int tab   = line.count('\t');
    int semi  = line.count(';');
    if (tab > 0 && tab >= comma && tab >= semi) return '\t';
    if (comma > 0 && comma >= semi) return ',';
    if (semi > 0) return ';';
    return ' ';  // 默认按空白分割
}

// ── 按分隔符切分；空白分隔时合并连续空白并去首尾 ──
static QStringList splitFields(const QString &line, QChar delim)
{
    if (delim == ' ' || delim == '\t') {
        static const QRegularExpression ws(QStringLiteral("\\s+"));
        return line.trimmed().split(ws, Qt::SkipEmptyParts);
    }
    return line.split(delim);
}

// 手动校验字节序列是否为合法 UTF-8（GBK 等本地编码的高位字节会命中非法序列，从而正确判定为非 UTF-8）
static bool isUtf8Bytes(const QByteArray &b)
{
    int i = 0;
    const int n = b.size();
    while (i < n) {
        const uchar c = static_cast<uchar>(b[i]);
        int len;
        if (c < 0x80) { ++i; continue; }
        else if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        else return false;                        // 非法 UTF-8 起始字节
        if (i + len > n) return true;             // 末尾截断，视作合法（可能切在多字节字符中间）
        for (int k = 1; k < len; ++k)
            if ((static_cast<uchar>(b[i + k]) & 0xC0) != 0x80)
                return false;                     // 非法继续字节
        i += len;
    }
    return true;
}

// ── 解码文本字节：BOM 优先；无 BOM 时合法 UTF-8 用 UTF-8，否则回退系统本地编码 ──
static QString decodeTextBytes(const QByteArray &raw)
{
    QStringDecoder::Encoding enc = QStringDecoder::Utf8;
    int skip = 0;

    if (raw.startsWith("\xEF\xBB\xBF")) {
        enc = QStringDecoder::Utf8;
        skip = 3;
    } else if (raw.startsWith("\xFF\xFE")) {
        enc = QStringDecoder::Utf16LE;
        skip = 2;
    } else if (raw.startsWith("\xFE\xFF")) {
        enc = QStringDecoder::Utf16BE;
        skip = 2;
    } else {
        enc = isUtf8Bytes(raw.left(8192)) ? QStringDecoder::Utf8 : QStringDecoder::System;
    }

    QStringDecoder dec(enc);
    QString text = dec(QByteArrayView(raw).sliced(skip));

    // 统一换行：后续按 '\n' 切行且表头行不做 trim，必须清掉残留的 '\r'
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return text;
}

// ── 自动识别时间列（默认第 0 列） ──
static int autoDetectTimeColumn(const QStringList &header)
{
    static const QString keys[] = {
        QStringLiteral("时间"), QStringLiteral("周内秒"), QStringLiteral("秒"),
        QStringLiteral("itow"), QStringLiteral("time"), QStringLiteral("gps"),
        QStringLiteral("ms")
    };
    for (int i = 0; i < header.size(); ++i) {
        const QString h = header[i].toLower();
        for (const QString &k : keys) {
            if (h.contains(k.toLower()))
                return i;
        }
    }
    return 0;
}

// ── 时间序列单调展开（uint16/uint32 计数器回绕） ──
void unwrapTimeColumn(QVector<double> &times)
{
    if (times.size() < 2)
        return;

    double mx = 0.0;
    for (double v : times)
        mx = qMax(mx, v);
    if (mx <= 0.0)
        return;

    // 回绕周期取不小于最大值的 2 的幂：uint32 微秒计数 = 2^32 us ≈ 4295 s
    double period = 1.0;
    while (period <= mx)
        period *= 2.0;

    double offset = 0.0;
    for (int i = 1; i < times.size(); ++i) {
        double v = times[i] + offset;
        // 只有"跳回量接近一个周期"才算回绕，避免把真实的小幅时间倒退也展开
        if (v < times[i - 1] && (times[i - 1] - v) > period * 0.5)
            offset += period;
        times[i] = times[i] + offset;
    }
}

// ── Excel 文件扩展名（.xlsx/.xls/.xlsm/.xlsb 都算） ──
static bool isExcelExtension(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == "xlsx" || ext == "xls" || ext == "xlsm" || ext == "xlsb";
}

// ── 用 PowerShell + Excel COM 把 Excel 文件读成 tab 分隔文本 ──
static QByteArray readExcelAsTabText(const QString &path, QString *errorOut)
{
    QTemporaryDir tmpDir;
    if (!tmpDir.isValid()) {
        if (errorOut) *errorOut = QStringLiteral("无法创建临时目录");
        return {};
    }
    const QString outPath = tmpDir.filePath(QStringLiteral("excel_dump.txt"));

    QString inPs  = QFileInfo(path).absoluteFilePath();
    QString outPs = outPath;
    inPs.replace('\'', "''");
    outPs.replace('\'', "''");

    QString psScript = QStringLiteral(
        "$ErrorActionPreference='Stop'; "
        "$e=New-Object -ComObject Excel.Application; "
        "$e.Visible=$false; $e.DisplayAlerts=$false; $e.AskToUpdateLinks=$false; "
        "$sw=$null; "
        "try{"
        "$wb=$e.Workbooks.Open('__IN__',0,$true); "
        "$ws=$wb.Worksheets.Item(1); "
        "$r=$ws.UsedRange; "
        "$rows=[int]$r.Rows.Count; $cols=[int]$r.Columns.Count; "
        "$data=$r.Value2; "
        "$sw=New-Object System.IO.StreamWriter('__OUT__',$false,(New-Object System.Text.UTF8Encoding($false))); "
        "if($data -isnot [System.Array]){ "
        "if($null -ne $data){$sw.WriteLine([string]$data)} "
        "} else { "
        "for($i=1;$i -le $rows;$i++){ "
        "$line=New-Object System.Text.StringBuilder; "
        "for($j=1;$j -le $cols;$j++){ "
        "if($j -gt 1){[void]$line.Append([char]9)}; "
        "$v=$data[$i,$j]; if($null -ne $v){[void]$line.Append([string]$v)} "
        "}; "
        "$sw.WriteLine($line.ToString()) "
        "} }; "
        "$sw.Close(); $sw=$null; "
        "$wb.Close($false) "
        "} finally { "
        "if($sw){$sw.Close()}; "
        "if($e){$e.Quit(); [System.Runtime.Interopservices.Marshal]::ReleaseComObject($e)|Out-Null} "
        "}"
    );
    psScript.replace(QStringLiteral("__IN__"),  inPs);
    psScript.replace(QStringLiteral("__OUT__"), outPs);

    const QByteArray pureUtf16 = QByteArray::fromRawData(
        reinterpret_cast<const char *>(psScript.constData()),
        psScript.size() * sizeof(QChar));
    const QString encodedCmd = QString::fromLatin1(pureUtf16.toBase64());

    QProcess proc;
    proc.setProgram(QStringLiteral("powershell"));
    proc.setArguments({
        QStringLiteral("-NoProfile"),
        QStringLiteral("-NonInteractive"),
        QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
        QStringLiteral("-EncodedCommand"), encodedCmd,
    });
#ifdef Q_OS_WIN
    proc.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= 0x08000000;   // CREATE_NO_WINDOW
    });
#endif

    proc.start();
    if (!proc.waitForFinished(120000)) {
        proc.kill();
        if (errorOut) *errorOut = QStringLiteral("Excel 读取超时（文件过大或 Excel 正在弹窗）");
        return {};
    }

    if (proc.exitCode() != 0) {
        if (errorOut) {
            const QByteArray err = proc.readAllStandardError();
            QString msg = QString::fromLocal8Bit(err).trimmed();
            if (msg.isEmpty())
                msg = QStringLiteral("请确认已安装 Microsoft Excel");
            *errorOut = QStringLiteral("Excel 读取失败：%1").arg(msg.left(200));
        }
        return {};
    }

    QFile outFile(outPath);
    if (!outFile.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = QStringLiteral("Excel 读取失败：未生成转换结果");
        return {};
    }
    const QByteArray data = outFile.readAll();
    outFile.close();
    return data;
}

TextFileTable loadTextFileTable(const QString &path, int timeColumn, int maxRows)
{
    TextFileTable t;
    t.path = path;

    QByteArray raw;
    QString excelErr;

    if (isExcelExtension(path)) {
        raw = readExcelAsTabText(path, &excelErr);
        if (raw.isEmpty() && !excelErr.isEmpty()) {
            t.error = excelErr;
            return t;
        }
    } else {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            t.error = QStringLiteral("无法打开文件");
            return t;
        }
        raw = f.readAll();
        f.close();
    }

    const QString text = decodeTextBytes(raw);
    const QStringList lines = text.split('\n');

    // 定位表头行：若存在 "END OF HEADER" 标记，则从其后的第一个非空行取表头
    int headerIdx = -1;
    for (int i = 0; i < lines.size(); ++i) {
        if (lines[i].contains(QStringLiteral("END OF HEADER"), Qt::CaseInsensitive)) {
            for (int j = i + 1; j < lines.size(); ++j) {
                if (!lines[j].trimmed().isEmpty()) { headerIdx = j; break; }
            }
            break;
        }
    }
    if (headerIdx < 0) {
        for (int i = 0; i < lines.size(); ++i) {
            if (!lines[i].trimmed().isEmpty()) { headerIdx = i; break; }
        }
    }
    if (headerIdx < 0) { t.error = QStringLiteral("空文件"); return t; }

    t.delimiter = detectDelimiter(lines[headerIdx]);
    t.header    = splitFields(lines[headerIdx], t.delimiter);
    if (t.header.isEmpty()) { t.error = QStringLiteral("无法识别表头"); return t; }

    int dataStart = headerIdx + 1;
    if (dataStart < lines.size()) {
        const QStringList unitFields = splitFields(lines[dataStart], t.delimiter);
        if (!unitFields.isEmpty() && unitFields.first().startsWith('('))
            ++dataStart;
    }

    int dataCount = 0;
    for (int i = dataStart; i < lines.size(); ++i)
        if (!lines[i].trimmed().isEmpty()) ++dataCount;

    int step = 1;
    if (maxRows > 0 && dataCount > maxRows)
        step = (dataCount + maxRows - 1) / maxRows;
    t.decimateStep = step;

    int idx = 0;
    for (int i = dataStart; i < lines.size(); ++i) {
        const QString line = lines[i].trimmed();
        if (line.isEmpty()) continue;
        if ((idx++ % step) != 0) continue;
        QStringList cols = splitFields(line, t.delimiter);
        if (cols.isEmpty()) continue;
        while (cols.size() < t.header.size()) cols.append(QString());
        if (cols.size() > t.header.size()) cols = cols.mid(0, t.header.size());
        t.rows.append(cols);
    }

    if (timeColumn >= 0 && timeColumn < t.header.size())
        t.timeColumn = timeColumn;
    else
        t.timeColumn = autoDetectTimeColumn(t.header);

    t.times.resize(t.rows.size());
    for (int i = 0; i < t.rows.size(); ++i) {
        bool ok = false;
        const double v = t.rows[i].value(t.timeColumn).trimmed().toDouble(&ok);
        t.times[i] = ok ? v : 0.0;
    }
    unwrapTimeColumn(t.times);

    return t;
}
