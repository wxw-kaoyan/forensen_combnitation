#ifndef TEXTFILETABLE_H
#define TEXTFILETABLE_H

#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>

// ════════════════════════════════════════════════════════════════
//  文本数据表加载：从空格/逗号/Tab 分隔的文本或 Excel 文件中读取为表格
//  （原 modules/parse/columnextract.h 的数据加载部分，供对比分析作图使用）
// ════════════════════════════════════════════════════════════════

struct TextFileTable
{
    QString            path;
    QStringList        header;      // 表头列名
    QList<QStringList> rows;        // 数据行（字符串，与 header 对齐）
    QVector<double>    times;       // 时间列数值（与 rows 一一对应）
    int                timeColumn = 0;
    QChar              delimiter = ',';
    int                decimateStep = 1;   // 加载时实际使用的抽稀步长（1=未抽稀）
    QString            error;       // 非空表示加载失败
};

// 加载文本文件；timeColumn < 0 时自动识别时间列
// maxRows > 0 时按整数步长抽稀，使载入行数不超过 maxRows（用于百万行 CSV 的快速绘图）
TextFileTable loadTextFileTable(const QString &path, int timeColumn = -1,
                                int maxRows = 0);

// 时间序列单调展开（uint16/uint32 计数器回绕）
void unwrapTimeColumn(QVector<double> &times);

#endif // TEXTFILETABLE_H
