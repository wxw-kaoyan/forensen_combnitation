#ifndef COMMTOOL_H
#define COMMTOOL_H

#include <QObject>
#include <QFile>
#include <QEvent>

#include "modules/commtool/streamframer.h"

class QThread;
class QTimer;
class TcpConnection;
class SerialConnection;
class AtCmdPanel;
class NormalFunctionModule;
class QCompleter;

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

// ---- 串口 / TCP 调试工具（UI 控制器） ----
// 使用 TcpConnection / SerialConnection 基础设施层，零耦合。
// 工作线程在构造时启动，连接对象按需创建/销毁。
class CommTool : public QObject
{
    Q_OBJECT

public:
    explicit CommTool(Ui::MainWindow *ui, QObject *parent = nullptr);
    ~CommTool() override;

    // ---- OTA 附加功能复用主串口连接（模块间最小接口）----
    bool isSerialConnected() const;
    bool isTcpConnected() const;
    QString mainSerialPortName() const;
    int mainSerialBaud() const;
    void otaSendSerial(const QByteArray &data);
    void otaSetSerialBaud(int baud);
    void setOtaBusy(bool busy);   // OTA 期间锁定主连接与手动发送

signals:
    void mainConnectionChanged();            // 主连接建立/断开/状态变化
    void mainSerialData(const QByteArray &data); // 主串口收到的原始数据（供 OTA 转发）

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

private slots:
    void onConnectClicked();
    void onSendClicked();
    void onClearRecvClicked();
    void onSaveFileClicked();
    void sendRawData(const QByteArray &data);
    void onAddFavoriteClicked();
    void onFavoriteSelected(int index);
    void onParseToggled(bool enabled);

private:
    void applyMode(int idx);
    void appendRecvText(const QString &text);
    void appendRecvData(const QByteArray &data);
    void flushRecvPending();
    void resetRecvPending();
    void setConnected(bool connected);
    void destroyConnection();
    void refreshSerialPorts();
    void refreshFavoriteCommands();

    // 发送框指令补全（匹配 AT 指令库）
    void setupCommandCompleter();
    void refreshCommandCompleter();
    void acceptCurrentCompletion();
    void applyCompletion(const QString &text);
    QString currentLineText() const;

    Ui::MainWindow *m_ui;

    // AT 指令面板
    AtCmdPanel *m_atPanel = nullptr;

    // 常用工具模块门面（NavCalib + Allan 等）
    NormalFunctionModule *m_normal = nullptr;

    // 工作线程
    QThread *m_connThread = nullptr;

    // 当前活跃的连接（二选一）
    TcpConnection    *m_tcpConn    = nullptr;
    SerialConnection *m_serialConn = nullptr;

    // 流式实时解析
    StreamFramer m_framer;
    bool m_parsing = false;

    bool m_connected = false;
    bool m_hexDisplay = false;
    bool m_saving = false;

    // 当前主串口连接参数（供 OTA 面板读取）
    QString m_serialPortName;
    int     m_serialBaud = 115200;
    bool    m_otaBusy = false;

    // 发送框指令补全
    QCompleter *m_cmdCompleter  = nullptr;
    int         m_cmdNameWidth  = 0;    // 候选串里指令名占的宽度，用于还原指令名
    bool        m_completing    = false;// 正在程序化填入，避免递归触发补全
    QString     m_lastCompleted;        // 上次补全结果，避免同一前缀反复弹窗

    // 接收区
    QFile  m_recvFile;
    QString m_savePath;
    qint64 m_recvBytes = 0;   // 累计接收字节数（只累加，不随接收区裁剪回退）
    static constexpr int kMaxRecvLines = 200;
    static constexpr int kHexBytesPerLine = 100;   // HEX 显示每行字节数（超过即折行）

    // 文本显示的行缓冲：串口/TCP 按任意字节边界分批上报，一行可能被拆到两批里。
    // 未见到换行符的尾段先留在这里，等下一批拼上再显示，避免一行被强行切成两行。
    QString m_recvPending;
    QTimer *m_recvFlushTimer = nullptr;   // 长流无换行（二进制）时的兜底刷出
    static constexpr int kRecvFlushMs = 200;
    static constexpr int kRecvPendingMax = 8192;
};

#endif // COMMTOOL_H
