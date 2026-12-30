cmake_minimum_required(VERSION 3.19)
project(TASoftware LANGUAGES C CXX)

# ── 全局加速配置 ──────────────────────────────────────────────
# 并行度：cmake --build 默认吃 CMAKE_BUILD_PARALLEL_LEVEL，
# Qt Creator 直接构建（点锤子）也会读到
include(ProcessorCount)
ProcessorCount(NCPU)
if(NCPU GREATER 2)
    math(EXPR _parallel_jobs "${NCPU} - 1")
    set(CMAKE_BUILD_PARALLEL_LEVEL ${_parallel_jobs})
endif()
message(STATUS "Build parallel jobs: ${CMAKE_BUILD_PARALLEL_LEVEL}")

# Release 下 O3（不开 LTO：MinGW 的 lto-wrapper 是串行链接，反而拖慢构建）
if(CMAKE_BUILD_TYPE STREQUAL "Release" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-O3>)
    add_compile_options($<$<COMPILE_LANGUAGE:C>:-O3>)
endif()

# Windows 下 Qt 装在自定义路径；Linux/ARM 下由系统包提供，交给 find_package 自行定位
if (WIN32)
    set(Qt6_DIR "B:/qt/6.8.3/mingw_64/lib/cmake/Qt6")
    set(Qt6Charts_DIR "B:/qt/6.8.3/mingw_64/lib/cmake/Qt6Charts")
endif()
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Widgets Network SerialPort Concurrent Charts)

qt_standard_project_setup()
set(CMAKE_AUTORCC ON)

set(CMAKE_AUTOUIC_SEARCH_PATHS ${CMAKE_CURRENT_SOURCE_DIR})

# Windows 专属资源（.rc 图标）；Linux/ARM 下不参与编译
set(APP_RES_SOURCES "")
if (WIN32)
    list(APPEND APP_RES_SOURCES res/app_icon.rc)
endif()

qt_add_executable(TASoftware
    WIN32 MACOSX_BUNDLE
    main.cpp
    mainwindow.cpp
    mainwindow.h
    mainwindow.ui
    ${APP_RES_SOURCES}
    res/icons.qrc
    common/toolprocess.cpp
    common/toolprocess.h
    common/toolprocessmanager.cpp
    common/toolprocessmanager.h
    common/uiinitializer.cpp
    common/uiinitializer.h
    common/tcpconnection.cpp
    common/tcpconnection.h
    common/serialconnection.cpp
    common/serialconnection.h
    common/pcanconnection.cpp
    common/pcanconnection.h
    modules/ntrip/ntripdialog.cpp
    modules/ntrip/ntripdialog.h
    modules/ntrip/NTRIP.ui
    modules/ntrip/ntripworker.cpp
    modules/ntrip/ntripworker.h
    modules/ntrip/forwardtarget.cpp
    modules/ntrip/forwardtarget.h
    modules/ntrip/forwardertablemanager.cpp
    modules/ntrip/forwardertablemanager.h
    modules/ntrip/ntrippagemanager.cpp
    modules/ntrip/ntrippagemanager.h
    modules/ntrip/datapool/datapool.cpp
    modules/ntrip/datapool/datapool.h
    modules/ntrip/datapool/dataviewerdialog.cpp
    modules/ntrip/datapool/dataviewerdialog.h
    modules/commtool/commtool.cpp
    modules/commtool/commtool.h
    modules/commtool/realtimeparsepanel.cpp
    modules/commtool/realtimeparsepanel.h
    modules/commtool/streamframer.cpp
    modules/commtool/streamframer.h
    modules/normalfunction/navcalib/leverarmestimator.cpp
    modules/normalfunction/navcalib/leverarmestimator.h
    modules/normalfunction/navcalib/navcalibpanel.cpp
    modules/normalfunction/navcalib/navcalibpanel.h
    modules/normalfunction/navcalib/navcalibplotwindow.cpp
    modules/normalfunction/navcalib/navcalibplotwindow.h
    modules/normalfunction/allan/allananalysis.cpp
    modules/normalfunction/allan/allananalysis.h
    modules/normalfunction/allan/allanworker.cpp
    modules/normalfunction/allan/allanworker.h
    modules/normalfunction/allan/allanpanel.cpp
    modules/normalfunction/allan/allanpanel.h
    modules/normalfunction/calib612/calib612analysis.cpp
    modules/normalfunction/calib612/calib612analysis.h
    modules/normalfunction/calib612/calib612worker.cpp
    modules/normalfunction/calib612/calib612worker.h
    modules/normalfunction/calib612/calib612panel.cpp
    modules/normalfunction/calib612/calib612panel.h
    modules/normalfunction/tempdrift/tempdriftanalysis.cpp
    modules/normalfunction/tempdrift/tempdriftanalysis.h
    modules/normalfunction/tempdrift/tempdriftworker.cpp
    modules/normalfunction/tempdrift/tempdriftworker.h
    modules/normalfunction/tempdrift/tempdriftpanel.cpp
    modules/normalfunction/tempdrift/tempdriftpanel.h
    modules/normalfunction/normalfunctionmodule.cpp
    modules/normalfunction/normalfunctionmodule.h
    modules/commtool/atcmd/atcmdpanel.cpp
    modules/commtool/atcmd/atcmdpanel.h
    modules/commtool/atcmd/atcmdpanel.ui
    modules/commtool/atcmd/atcmdstore.cpp
    modules/commtool/atcmd/atcmdstore.h
    modules/commtool/atcmd/atparamdialog.cpp
    modules/commtool/atcmd/atparamdialog.h
    modules/normalfunction/simulator/simulatorpanel.cpp
    modules/normalfunction/simulator/simulatorpanel.h
    modules/normalfunction/simulator/datasimulator.cpp
    modules/normalfunction/simulator/datasimulator.h
    modules/normalfunction/simulator/ppsgenerator.cpp
    modules/normalfunction/simulator/ppsgenerator.h
    modules/normalfunction/simulator/simprotocolregistry.cpp
    modules/normalfunction/simulator/simprotocolregistry.h
    modules/normalfunction/simulator/simclock.h
    modules/normalfunction/simulator/simprotocol.h
    modules/normalfunction/simulator/encoders/aa55encoder.cpp
    modules/normalfunction/simulator/encoders/aa55encoder.h
    modules/normalfunction/simulator/encoders/nmeaencoder.cpp
    modules/normalfunction/simulator/encoders/nmeaencoder.h
    modules/normalfunction/simulator/encoders/novatelencoder.cpp
    modules/normalfunction/simulator/encoders/novatelencoder.h
    modules/normalfunction/simulator/encoders/bytewriter.h
    modules/normalfunction/simulator/protocols/bestposb.h
    modules/normalfunction/simulator/protocols/gpgga.h
    modules/normalfunction/simulator/protocols/gprmc.h
    modules/normalfunction/simulator/protocols/psrvelb.h
    modules/parse/parser/parserbase.cpp
    modules/parse/parser/parserbase.h
    modules/parse/parser/parserfactory.h
    modules/parse/parser/aa55/frameprotocolparser.h
    modules/parse/parser/aa55/protocolregistry.cpp
    modules/parse/parser/aa55/protocolregistry.h
    modules/parse/parser/aa55/debugparser.cpp
    modules/parse/parser/aa55/debugparser.h
    modules/parse/parser/external/kaixinframeparser.cpp
    modules/parse/parser/external/kaixinframeparser.h
    modules/parse/parser/external/aimrtbagparser.cpp
    modules/parse/parser/external/aimrtbagparser.h
    modules/parse/parser/can/canparser.cpp
    modules/parse/parser/can/canparser.h
    modules/parse/parser/can/canblfparser.cpp
    modules/parse/parser/can/canblfparser.h
    modules/parse/parser/can/canrtkparser.h
    modules/parse/parser/can/lsnavparser.h
    modules/parse/parser/can/lsimulogparser.h
    modules/parse/parser/can/a3parser.h
    modules/parse/parser/can/txcanparser.h
    modules/parse/parser/rtcm/rtcmframeparser.cpp
    modules/parse/parser/rtcm/rtcmframeparser.h
    modules/parse/parser/serial/novatelparser.h
    modules/parse/parser/serial/epsonparser.h
    modules/parse/parser/serial/ahrsaa5parser.h
    modules/parse/parser/serial/im19parser.h
    modules/parse/parser/core/frameparser.cpp
    modules/parse/parser/core/frameparser.h
    modules/parse/parser/core/byteorder.h
    modules/parse/parser/core/protocoldefs.h
    modules/parse/parser/rtcm/rtcmparser.cpp
    modules/parse/parser/rtcm/rtcmparser.h
    modules/parse/parser/rtcm/rtcmmessagedecoder.cpp
    modules/parse/parser/rtcm/rtcmmessagedecoder.h
    common/rtklib/rtkcmn.c
    common/rtklib/rtcm.c
    common/rtklib/rtcm3.c
    common/rtklib/rtcm_stubs.c
    common/rtklib/rinex.c
    common/rtklib/rtklib.h
    modules/parse/parsepanel.cpp
    modules/parse/parsepanel.h
    modules/parse/parsepanel.ui
    modules/analysis/compare/analysispanel.cpp
    modules/analysis/compare/analysispanel.h
    modules/analysis/compare/comparechartwindow.cpp
    modules/analysis/compare/comparechartwindow.h
    modules/analysis/raw/rawanalysispanel.cpp
    modules/analysis/raw/rawanalysispanel.h
    modules/analysis/raw/rinexreader.cpp
    modules/analysis/raw/rinexreader.h
    modules/analysis/raw/imureader.cpp
    modules/analysis/raw/imureader.h
    modules/analysis/raw/truthreader.cpp
    modules/analysis/raw/truthreader.h
    modules/analysis/chart/chartwindow.cpp
    modules/analysis/chart/chartwindow.h
    modules/analysis/chart/chartworkbench.cpp
    modules/analysis/chart/chartworkbench.h
    modules/analysis/chart/textfiletable.cpp
    modules/analysis/chart/textfiletable.h
    modules/ota/core/otaprotocol.cpp
    modules/ota/core/otaprotocol.h
    modules/ota/core/otaworker.cpp
    modules/ota/core/otaworker.h
    modules/ota/ui/otapanel.cpp
    modules/ota/ui/otapanel.h
    modules/can/core/canworker.cpp
    modules/can/core/canworker.h
    modules/can/ui/canpanel.cpp
    modules/can/ui/canpanel.h
)

# 对外可执行文件名：Witt.exe（内部 target 名仍为 TASoftware，减少工程/构建配置改动）
set_target_properties(TASoftware PROPERTIES OUTPUT_NAME "Witt")

# RTKLIB .c 走 gcc（LANGUAGES C 已全局开启，CMake 自动按扩展名分派）；
# 旧代码曾在 Windows 下强制 LANGUAGE CXX + -Wno-write-strings，g++ 编译更慢且无必要，已移除。

# 仅 Release 开 Unity Build：合并翻译单元减少模板实例化重复编译；
# Debug 模式关闭，避免单文件修改导致整个 batch 重编、拖慢增量开发
set_target_properties(TASoftware PROPERTIES
    UNITY_BUILD "$<$<CONFIG:Release>:ON>"
    UNITY_BUILD_BATCH_SIZE 16
)

target_include_directories(TASoftware
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/common/rtklib
)

# RTKLIB expects WIN32 to be defined on Windows
if (WIN32)
    add_compile_definitions(WIN32)
endif()

target_link_libraries(TASoftware
    PRIVATE
        Qt::Core
        Qt::Widgets
        Qt::Network
        Qt::SerialPort
        Qt::Concurrent
        Qt::Charts
)

# winmm 仅 Windows 需要（PPS 高精度定时器 timeBeginPeriod）
if (WIN32)
    target_link_libraries(TASoftware PRIVATE winmm)
endif()

install(TARGETS TASoftware
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

# 构建后将 scripts 目录拷贝到可执行文件目录（Python 解析脚本）
add_custom_command(TARGET TASoftware POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/scripts
        $<TARGET_FILE_DIR:TASoftware>/scripts
    COMMENT "Copying scripts/ to output directory"
)

# 构建后将 at_commands.json 拷贝到可执行文件目录（AT 指令库）
add_custom_command(TARGET TASoftware POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_CURRENT_SOURCE_DIR}/at_commands.json
        $<TARGET_FILE_DIR:TASoftware>/at_commands.json
    COMMENT "Copying at_commands.json to output directory"
)

# 构建后将 sim_protocols.json 拷贝到可执行文件目录（模拟协议库）
add_custom_command(TARGET TASoftware POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_CURRENT_SOURCE_DIR}/sim_protocols.json
        $<TARGET_FILE_DIR:TASoftware>/sim_protocols.json
    COMMENT "Copying sim_protocols.json to output directory"
)

qt_generate_deploy_app_script(
    TARGET TASoftware
    OUTPUT_SCRIPT deploy_script
    NO_UNSUPPORTED_PLATFORM_ERROR
)
install(SCRIPT ${deploy_script})
