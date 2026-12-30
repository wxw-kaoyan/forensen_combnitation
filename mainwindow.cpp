#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "modules/ntrip/ntrippagemanager.h"
#include "modules/ntrip/forwardertablemanager.h"
#include "modules/commtool/commtool.h"
#include "modules/analysis/compare/analysispanel.h"
#include "modules/analysis/raw/rawanalysispanel.h"
#include "modules/parse/parsepanel.h"
#include "modules/ota/ui/otapanel.h"
#include "modules/can/ui/canpanel.h"
#include "common/toolprocess.h"
#include "common/toolprocessmanager.h"
#include "common/uiinitializer.h"

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);

    UiInitializer::apply(this);  //初始化窗口尺寸+样式

    // ---- NTRIP 页面（独立模块：配置 / FixGGA / 转发表 / 保存数据） ----
    auto *ftm = new ForwarderTableManager(
        ui->ntripForwardTableWidget,
        ui->addTcpTargetButton,
        ui->addSerialTargetButton,
        this);

    m_ntripPage = new NtripPageManager(
        {ui->ntripConfigButton, ui->ntripLogEdit,
         ui->ntripConnectStatusLabel, ui->ntripRateLabel,
         ui->fixGgaCheckBox, ui->fixGgaFrame,
         ui->fixLonEdit, ui->fixLatEdit, ui->fixHeightEdit,
         ui->horizontalLayout_7},
        ftm, this);

    // ---- Comm Tool ----
    {
        ui->commMainHLayout->setStretch(0, 0);
        ui->commMainHLayout->setStretch(1, 1);
        ui->connectionModeComboBox->setCurrentIndex(0);
        m_commTool = new CommTool(ui, this);
    }

    // ---- 数据解析面板 ----
    m_parsePanel = new ParsePanel(ui->parseTab);
    ui->verticalLayout_5->addWidget(m_parsePanel);

    // ---- 数据分析：原始数据分析 + 对比分析（两个顶层页面） ----
    {
        // 原始数据分析（RINEX 观测文件质量检核）
        auto *rawPanel = new Analysis::RawAnalysisPanel(ui->rawAnalysisTab);
        ui->verticalLayout_rawAnalysis->addWidget(rawPanel);

        // 对比分析（AnalysisPanel）
        m_analysisPanel = new Analysis::AnalysisPanel(ui->compareAnalysisTab);
        ui->verticalLayout_compareAnalysis->addWidget(m_analysisPanel);
    }

    // ---- OTA 升级面板（位于串口助手「附加功能」页签，串口链路复用主界面连接） ----
    {
        auto *otaPanel = new OtaPanel(m_commTool, ui->otaTab);
        ui->verticalLayout_ota->addWidget(otaPanel);
    }

    // ---- CAN 通讯面板（PCAN 收发） ----
    {
        auto *canPanel = new CanPanel(ui->canTab);
        ui->verticalLayout_can->addWidget(canPanel);
    }

    // ---- 常用工具 ----
    m_toolManager = new ToolProcessManager(this);
}

MainWindow::~MainWindow()
{
    delete ui;
}
