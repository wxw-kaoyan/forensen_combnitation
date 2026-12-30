#include "modules/parse/parser/aa55/debugparser.h"
#include "modules/parse/parser/core/frameparser.h"

#include <QTextStream>
#include <QStringList>

// ════════════════════════════════════════════════════════════════
//  DebugParser — AA55 调试数据流（单一 DEBUG 入口）
// ════════════════════════════════════════════════════════════════

const QList<ProtocolID> &DebugParser::pidOrder()
{
    static const QList<ProtocolID> order = {
        ProtocolID::Debug_IMU, ProtocolID::Debug_GPS, ProtocolID::Debug_DRTK,
        ProtocolID::Debug_OD, ProtocolID::Debug_KF, ProtocolID::Debug_Param,
        ProtocolID::Eb614_IMU, ProtocolID::Eb614_GPS, ProtocolID::Eb614_KF,
        ProtocolID::Fs982u_DRTK, ProtocolID::Fs982u_KF,
        ProtocolID::Fs982u_Param, ProtocolID::Fs982u_Increment
    };
    return order;
}

QList<ParsedFrame> DebugParser::parse(const QByteArray &rawData)
{
    FrameParser fp;
    const QList<ParsedFrame> all = fp.parseAll(rawData, m_skipCrc);
    QList<ParsedFrame> filtered;
    for (const auto &f : all) {
        if (isDebugStreamProtocol(f.protocol))
            filtered.append(f);
    }
    return filtered;
}

ParseResult DebugParser::parseToResult(const QByteArray &rawData,
                                       const QString &filePath)
{
    Q_UNUSED(filePath);
    const QList<ParsedFrame> frames = parse(rawData);
    return groupedParseResult(frames, protocolId(), pidOrder(),
                              &DebugParser::csvHeaderFor,
                              &DebugParser::formatFrameFor);
}

QString DebugParser::csvHeaderFor(ProtocolID pid)
{
    switch (pid) {
    // ── AG 调试流 0x51~0x56 ──
    case ProtocolID::Debug_IMU:
        return QStringLiteral(
            "周内毫秒,GPS周,陀螺X(deg/s),陀螺Y(deg/s),陀螺Z(deg/s),"
            "加表X(g),加表Y(g),加表Z(g),温度(C),状态,"
            "AHRS横滚(deg),AHRS俯仰(deg),AHRS航向(deg),"
            "组合导航横滚(deg),组合导航俯仰(deg),组合导航航向(deg),"
            "北向速度(m/s),东向速度(m/s),地向速度(m/s),纬度(deg),经度(deg),高度(m)\n");
    case ProtocolID::Debug_GPS:
        return QStringLiteral(
            "周内毫秒,GPS周,PPS触发时刻(us),接收时刻(ms),定位类型,解算星数,多系统星数,"
            "纬度(deg),经度(deg),高度(m),北向速度(m/s),东向速度(m/s),地向速度(m/s),"
            "地速(m/s),运动航向(deg),水平位置精度(cm),垂直位置精度(cm),水平速度精度(cm/s),垂直速度精度(cm/s),差分龄期\n");
    case ProtocolID::Debug_DRTK:
        return QStringLiteral(
            "周内毫秒,定位类型,航向(deg),航向标准差(deg),俯仰(deg),俯仰标准差(deg),基线长度,星数\n");
    case ProtocolID::Debug_OD:
        return QStringLiteral(
            "周内毫秒,前左轮速(cm/s),前右轮速(cm/s),后左轮速(cm/s),后右轮速(cm/s),挡位,方向盘转角\n");
    case ProtocolID::Debug_KF: {
        QString h;
        QTextStream s(&h);
        for (int i = 0; i < 3;  ++i) s << "失准角协方差" << i << "(deg),";
        for (int i = 0; i < 3;  ++i) s << "速度协方差" << i << "(m/s),";
        for (int i = 0; i < 3;  ++i) s << "位置协方差" << i << "(m),";
        for (int i = 0; i < 3;  ++i) s << "陀螺零偏协方差" << i << "(deg/s),";
        for (int i = 0; i < 3;  ++i) s << "加表零偏协方差" << i << "(mg),";
        for (int i = 0; i < 3;  ++i) s << "安装刻度协方差" << i << ',';
        for (int i = 0; i < 3;  ++i) s << "陀螺零偏" << i << "(deg/s),";
        for (int i = 0; i < 3;  ++i) s << "加表零偏" << i << "(mg),";
        for (int i = 0; i < 3;  ++i) s << "速度新息" << i << ',';   // NED 北东地 (m/s)，0x52 GNSS 速度新息
        for (int i = 0; i < 3;  ++i) s << "位置新息" << i << ',';   // NED 北东地 (m)，0x52 GNSS 位置新息
        s << "里程计刻度系数,安装俯仰角(deg),安装航向角(deg),算法耗时,任务周期,CPU占用率,";
        for (int i = 0; i < 3;  ++i) s << "位置量测噪声" << i << ',';
        for (int i = 0; i < 3;  ++i) s << "速度量测噪声" << i << ',';
        for (int i = 0; i < 3;  ++i) s << "零偏量测噪声" << i << ',';
        s << "陀螺Z标度因数,杆臂估计X(mm),杆臂估计Y(mm),杆臂估计Z(mm),杆臂精度(mm),"
             "导航状态,rtk_status,vel_status,预留\n";
        return h;
    }
    case ProtocolID::Debug_Param:
        return QStringLiteral(
            "SETTING,GPS_HACC_FIX,GPS_HACC_SINGLE,GPS_SACC,GPS_HEADING_ACC,"
            "GYRO_STD,ACCEL_STD,GYRO_ZUPT_VALUE,MEAS_CONSTRAIN_AHRS,ALIGN_VEL,"
            "PARAM_ANTENNA_INST_ANGLE,PARAM_ANTENNA_MODIFY_ANGLE,ANTENNA_LENGTH,PARAM_OD_K,"
            "PARAM_INST_ROLL,PARAM_INST_PITCH,PARAM_INST_YAW,"
            "PARAM_GPS_POS_X,PARAM_GPS_POS_Y,PARAM_GPS_POS_Z,"
            "PARAM_OD_POS_X,PARAM_OD_POS_Y,PARAM_OD_POS_Z,ODR,"
            "rev0,rev1,rev2,rev3,rev4,rev5,rev6,rev7,rev8,rev9,VERSION\n");
    // ── 614E-B / 982U 调试流 ──
    case ProtocolID::Eb614_IMU:
        return QStringLiteral(
            "周内毫秒,GPS周,陀螺X(deg/s),陀螺Y(deg/s),陀螺Z(deg/s),"
            "加表X(g),加表Y(g),加表Z(g),温度(C),温度变化率,"
            "IMU类型,RTK类型,零速标志,"
            "QEKF横滚(deg),QEKF俯仰(deg),QEKF航向(deg),"
            "KF横滚(deg),KF俯仰(deg),KF航向(deg)\n");
    case ProtocolID::Eb614_GPS:
        return QStringLiteral(
            "位置ITOW(ms),GPS周,PPS触发时刻(us),接收时刻(ms),定位类型,解算星数,多频星数,"
            "纬度(deg),经度(deg),海拔(m),水平位置精度(mm),垂直位置精度(mm),差分龄期,"
            "速度ITOW(ms),北向速度(m/s),东向速度(m/s),地向速度(m/s),"
            "地速(m/s),运动航向(deg),水平速度精度(mm/s),垂直速度精度(mm/s)\n");
    case ProtocolID::Eb614_KF: {
        QString h;
        QTextStream s(&h);
        for (int i = 0; i < 21; ++i) s << "协方差" << i << ',';
        for (int i = 0; i < 6;  ++i) s << "新息" << i << ',';   // 新息0..2=速度新息(北,东,地 m/s)，3..5=位置新息(北,东,地 m)
        s << "横滚(deg),俯仰(deg),航向(deg),";
        s << "北向速度(m/s),东向速度(m/s),地向速度(m/s),";
        s << "纬度(deg),经度(deg),高程(m),";
        s << "陀螺零偏X(deg/s),陀螺零偏Y(deg/s),陀螺零偏Z(deg/s),";
        s << "加表零偏X(g),加表零偏Y(g),加表零偏Z(g),";
        s << "陀螺标度X(ppm),陀螺标度Y(ppm),陀螺标度Z(ppm),";
        s << "杆臂X(mm),杆臂Y(mm),杆臂Z(mm),ITOW(ms)\n";
        return h;
    }
    case ProtocolID::Fs982u_DRTK:
        return QStringLiteral(
            "ITOW(ms),定位类型,航向(deg),航向标准差(deg),俯仰(deg),俯仰标准差(deg),"
            "基线长度(mm),星数\n");
    case ProtocolID::Fs982u_KF: {
        QString h;
        QTextStream s(&h);
        s << "在线零偏X,在线零偏Y,在线零偏Z,";
        for (int i = 0; i < 21; ++i) s << "协方差" << i << ',';
        for (int i = 0; i < 6;  ++i) s << "新息" << i << ',';   // 新息0..2=速度新息(北,东,地 m/s)，3..5=位置新息(北,东,地 m)
        s << "横滚(deg),俯仰(deg),航向(deg),";
        s << "北向速度(m/s),东向速度(m/s),地向速度(m/s),";
        s << "纬度(deg),经度(deg),高程(m),";
        s << "陀螺零偏X(deg/s),陀螺零偏Y(deg/s),陀螺零偏Z(deg/s),";
        s << "加表零偏X(g),加表零偏Y(g),加表零偏Z(g),";
        s << "陀螺标度X(ppm),陀螺标度Y(ppm),陀螺标度Z(ppm),";
        s << "杆臂X(mm),杆臂Y(mm),杆臂Z(mm),ITOW(ms)\n";
        return h;
    }
    case ProtocolID::Fs982u_Param: {
        static const char *names[] = {
            "GHC_Rmin","GHC_Rmax","GPOS_Rmin0","GPOS_Rmin1","GPOS_Rmin2",
            "GPOS_Rmax0","GPOS_Rmax1","GPOS_Rmax2","GVEL_Rmin","GVEL_Rmax",
            "ZUPT_Rmin","ZUPT_Rmax","NHC_Rmin0","NHC_Rmin1","NHC_Rmax0","NHC_Rmax1",
            "ODO_Rmin","ODO_Rmax","ZARU_R_xy","ZARU_R_z","SETTING","CARRIER_TYPE",
            "GPS_HACC_SINGLE","GPS_SACC","GPS_HEADING_ACC","ALIGN_VEL",
            "天线安装角","天线修正角","天线长度","里程计系数K",
            "安装横滚","安装俯仰","安装航向",
            "GPS杆臂X","GPS杆臂Y","GPS杆臂Z","里程计杆臂X","里程计杆臂Y","里程计杆臂Z",
            "ODR","转换位置X","转换位置Y","转换位置Z","结果位置","杆臂使能",
            "加表零偏X","加表零偏Y","加表零偏Z","增量标志","KF版本","版本",
            "ZUPT加表差阈值","陀螺标准差","加表标准差","陀螺阈值",
            "AHRS量测约束","AHRS零速约束","Rk_min","Rk_max",
            "低动态标志","自适应使能","平滑比例","陀螺量测阈值","运动加速度检查"
        };
        QString h;
        QTextStream s(&h);
        for (int i = 0; i < 64; ++i) s << QString::fromUtf8(names[i]) << ',';
        h.chop(1);
        h += '\n';
        return h;
    }
    case ProtocolID::Fs982u_Increment:
        return QStringLiteral("周内毫秒,增量角X,增量角Y,增量角Z,增量速度X,增量速度Y,增量速度Z\n");
    default:
        return QString();
    }
}

QString DebugParser::formatFrameFor(ProtocolID pid, const ParsedFrame &f)
{
    QStringList c;
    switch (pid) {
    case ProtocolID::Debug_IMU: {
        const auto &d = f.debugImu;
        c << QString::number(d.time_gps_ms)
          << QString::number(d.week_num)
          << QString::number(d.gyro[0], 'f', 6) << QString::number(d.gyro[1], 'f', 6) << QString::number(d.gyro[2], 'f', 6)
          << QString::number(d.accel[0], 'f', 6) << QString::number(d.accel[1], 'f', 6) << QString::number(d.accel[2], 'f', 6)
          << QString::number(d.temperature, 'f', 2)
          << QString::number(d.status)
          << QString::number(d.att_ahrs[0], 'f', 6) << QString::number(d.att_ahrs[1], 'f', 6) << QString::number(d.att_ahrs[2], 'f', 6)
          << QString::number(d.att[0], 'f', 6) << QString::number(d.att[1], 'f', 6) << QString::number(d.att[2], 'f', 6)
          << QString::number(d.vel[0], 'f', 6) << QString::number(d.vel[1], 'f', 6) << QString::number(d.vel[2], 'f', 6)
          << QString::number(d.pos[0] / 1e7, 'f', 7)
          << QString::number(d.pos[1] / 1e7, 'f', 7)
          << QString::number(d.pos[2] / 1000.0, 'f', 3);
        break;
    }
    case ProtocolID::Debug_GPS: {
        const auto &d = f.debugGps;
        c << QString::number(d.itow)
          << QString::number(d.week_num)
          << QString::number(d.pps_time_us)
          << QString::number(d.revc_time_ms)
          << QString::number(d.fixtype)
          << QString::number(d.numSV)
          << QString::number(d.multiSVs)
          << QString::number(d.lat / 1e7, 'f', 7)
          << QString::number(d.lon / 1e7, 'f', 7)
          << QString::number(d.alt / 1000.0, 'f', 3)
          << QString::number(d.vn, 'f', 6) << QString::number(d.ve, 'f', 6) << QString::number(d.vd, 'f', 6)
          << QString::number(d.gspeed, 'f', 6)
          << QString::number(d.headMot, 'f', 3)
          << QString::number(d.p_hacc) << QString::number(d.p_vacc)
          << QString::number(d.v_hacc) << QString::number(d.v_vacc)
          << QString::number(d.diff_age);
        break;
    }
    case ProtocolID::Debug_DRTK: {
        const auto &d = f.debugDrtk;
        c << QString::number(d.itow)
          << QString::number(d.fixtype)
          << QString::number(d.heading, 'f', 6) << QString::number(d.heading_std, 'f', 6)
          << QString::number(d.pitch, 'f', 6) << QString::number(d.pitch_std, 'f', 6)
          << QString::number(d.length) << QString::number(d.svnum);
        break;
    }
    case ProtocolID::Debug_OD: {
        const auto &d = f.debugOd;
        c << QString::number(d.time_gps_ms)
          << QString::number(d.vel_fl_cm_s) << QString::number(d.vel_fr_cm_s)
          << QString::number(d.vel_bl_cm_s) << QString::number(d.vel_br_cm_s)
          << QString::number(d.gear) << QString::number(d.steer_angle);
        break;
    }
    case ProtocolID::Debug_KF: {
        const auto &d = f.debugKf;
        for (int i = 0; i < 18; ++i) c << QString::number(d.pk[i], 'f', 6);
        for (int i = 0; i < 6;  ++i) c << QString::number(d.imu_bias[i], 'f', 6);
        for (int i = 0; i < 6;  ++i) c << QString::number(d.innov[i], 'f', 6);
        c << QString::number(d.od_k)
          << QString::number(d.inst_pitch / 1000.0, 'f', 3)
          << QString::number(d.inst_yaw   / 1000.0, 'f', 3)
          << QString::number(d.time_consume, 'f', 6) << QString::number(d.task_period) << QString::number(d.cpu_usage);
        for (int i = 0; i < 3; ++i) c << QString::number(d.RK_p[i]);
        for (int i = 0; i < 3; ++i) c << QString::number(d.Rk_v[i]);
        for (int i = 0; i < 3; ++i) c << QString::number(d.Rk_b[i]);
        c << QString::number(d.gzscale, 'f', 6);
        for (int i = 0; i < 3; ++i) c << QString::number(d.lever_arm_est[i]);
        c << QString::number(d.lever_armaccuracy)
          << QString::number(d.nav_status)
          << QString::number(d.rev[0]) << QString::number(d.rev[1]) << QString::number(d.rev[2]);
        break;
    }
    case ProtocolID::Debug_Param: {
        const auto &d = f.debugParam;
        c << QString::number(d.SETTING, 'f', 6)
          << QString::number(d.GPS_HACC_FIX, 'f', 6) << QString::number(d.GPS_HACC_SINGLE, 'f', 6)
          << QString::number(d.GPS_SACC, 'f', 6) << QString::number(d.GPS_HEADING_ACC, 'f', 6)
          << QString::number(d.GYRO_STD, 'f', 6) << QString::number(d.ACCEL_STD, 'f', 6)
          << QString::number(d.GYRO_ZUPT_VALUE, 'f', 6) << QString::number(d.MEAS_CONSTRAIN_AHRS, 'f', 6)
          << QString::number(d.ALIGN_VEL, 'f', 6)
          << QString::number(d.PARAM_ANTENNA_INST_ANGLE, 'f', 6) << QString::number(d.PARAM_ANTENNA_MODIFY_ANGLE, 'f', 6)
          << QString::number(d.ANTENNA_LENGTH, 'f', 6) << QString::number(d.PARAM_OD_K, 'f', 6)
          << QString::number(d.PARAM_INST_ROLL, 'f', 6) << QString::number(d.PARAM_INST_PITCH, 'f', 6) << QString::number(d.PARAM_INST_YAW, 'f', 6)
          << QString::number(d.PARAM_GPS_POS_X, 'f', 6) << QString::number(d.PARAM_GPS_POS_Y, 'f', 6) << QString::number(d.PARAM_GPS_POS_Z, 'f', 6)
          << QString::number(d.PARAM_OD_POS_X, 'f', 6) << QString::number(d.PARAM_OD_POS_Y, 'f', 6) << QString::number(d.PARAM_OD_POS_Z, 'f', 6)
          << QString::number(d.ODR, 'f', 6);
        for (int i = 0; i < 10; ++i) c << QString::number(d.rev[i], 'f', 6);
        c << QString::number(d.VERSION, 'f', 6);
        break;
    }
    case ProtocolID::Eb614_IMU: {
        const auto &d = f.eb614Imu;
        c << QString::number(d.time_gps_ms)
          << QString::number(d.week_num)
          << QString::number(d.gyro[0], 'f', 6) << QString::number(d.gyro[1], 'f', 6) << QString::number(d.gyro[2], 'f', 6)
          << QString::number(d.accel[0], 'f', 6) << QString::number(d.accel[1], 'f', 6) << QString::number(d.accel[2], 'f', 6)
          << QString::number(d.temperature, 'f', 2)
          << QString::number(d.temp_vel)
          << QString::number(d.imu_type)
          << QString::number(d.rtk_type)
          << QString::number(d.zupt)
          << QString::number(d.qekf_att[0] / 100.0, 'f', 2)
          << QString::number(d.qekf_att[1] / 100.0, 'f', 2)
          << QString::number(d.qekf_att[2] / 100.0, 'f', 2)
          << QString::number(d.kf_att[0] / 100.0, 'f', 2)
          << QString::number(d.kf_att[1] / 100.0, 'f', 2)
          << QString::number(d.kf_att[2] / 100.0, 'f', 2);
        break;
    }
    case ProtocolID::Eb614_GPS: {
        const auto &d = f.eb614Gps;
        c << QString::number(d.itow_pos)
          << QString::number(d.week_num)
          << QString::number(d.pps_time_us)
          << QString::number(d.revc_time_ms)
          << QString::number(d.fixtype)
          << QString::number(d.numSV)
          << QString::number(d.multiSVs)
          << QString::number(d.lat, 'f', 8)
          << QString::number(d.lon, 'f', 8)
          << QString::number(d.alt / 1e5, 'f', 3)
          << QString::number(d.p_hacc)
          << QString::number(d.p_vacc)
          << QString::number(d.diff_age)
          << QString::number(d.itow_vel)
          << QString::number(d.vn, 'f', 6)
          << QString::number(d.ve, 'f', 6)
          << QString::number(d.vd, 'f', 6)
          << QString::number(d.gspeed, 'f', 6)
          << QString::number(d.headMot, 'f', 3)
          << QString::number(d.v_hacc)
          << QString::number(d.v_vacc);
        break;
    }
    case ProtocolID::Eb614_KF: {
        const auto &d = f.eb614Kf;
        const double R2D = 180.0 / 3.14159265358979323846;   // pos 原始存储为弧度，导出转角度
        for (int i = 0; i < 21; ++i) c << QString::number(d.pk[i], 'f', 6);
        for (int i = 0; i < 6;  ++i) c << QString::number(d.innov[i], 'f', 6);
        c << QString::number(d.att[0], 'f', 6) << QString::number(d.att[1], 'f', 6) << QString::number(d.att[2], 'f', 6);
        c << QString::number(d.vel[0], 'f', 6) << QString::number(d.vel[1], 'f', 6) << QString::number(d.vel[2], 'f', 6);
        c << QString::number(d.pos[0] * R2D, 'f', 8) << QString::number(d.pos[1] * R2D, 'f', 8) << QString::number(d.pos[2], 'f', 3);
        c << QString::number(d.gyro_bias[0], 'f', 6) << QString::number(d.gyro_bias[1], 'f', 6) << QString::number(d.gyro_bias[2], 'f', 6);
        c << QString::number(d.acceel_bias[0], 'f', 6) << QString::number(d.acceel_bias[1], 'f', 6) << QString::number(d.acceel_bias[2], 'f', 6);
        c << QString::number(d.gyro_scale[0], 'f', 6) << QString::number(d.gyro_scale[1], 'f', 6) << QString::number(d.gyro_scale[2], 'f', 6);
        c << QString::number(d.est_lever_arm[0], 'f', 6) << QString::number(d.est_lever_arm[1], 'f', 6) << QString::number(d.est_lever_arm[2], 'f', 6);
        c << QString::number(d.itow);
        break;
    }
    case ProtocolID::Fs982u_DRTK: {
        const auto &d = f.fs982uDrtk;
        c << QString::number(d.itow)
          << QString::number(d.fixtype)
          << QString::number(d.heading, 'f', 6)
          << QString::number(d.heading_std, 'f', 6)
          << QString::number(d.pitch, 'f', 6)
          << QString::number(d.pitch_std, 'f', 6)
          << QString::number(d.length)
          << QString::number(d.svnum);
        break;
    }
    case ProtocolID::Fs982u_KF: {
        const auto &d = f.fs982uKf;
        const double R2D = 180.0 / 3.14159265358979323846;
        for (int i = 0; i < 3;  ++i) c << QString::number(d.online_bias[i], 'f', 6);
        for (int i = 0; i < 21; ++i) c << QString::number(d.pk[i], 'f', 6);
        for (int i = 0; i < 6;  ++i) c << QString::number(d.innov[i], 'f', 6);
        c << QString::number(d.att[0], 'f', 6) << QString::number(d.att[1], 'f', 6) << QString::number(d.att[2], 'f', 6);
        c << QString::number(d.vel[0] * 0.01, 'f', 6) << QString::number(d.vel[1] * 0.01, 'f', 6) << QString::number(d.vel[2] * 0.01, 'f', 6);
        c << QString::number(d.pos[0] * R2D, 'f', 8) << QString::number(d.pos[1] * R2D, 'f', 8) << QString::number(d.pos[2], 'f', 3);
        c << QString::number(d.gyro_bias[0], 'f', 6) << QString::number(d.gyro_bias[1], 'f', 6) << QString::number(d.gyro_bias[2], 'f', 6);
        c << QString::number(d.acceel_bias[0] * 0.001, 'f', 6) << QString::number(d.acceel_bias[1] * 0.001, 'f', 6) << QString::number(d.acceel_bias[2] * 0.001, 'f', 6);
        c << QString::number(d.gyro_scale[0], 'f', 6) << QString::number(d.gyro_scale[1], 'f', 6) << QString::number(d.gyro_scale[2], 'f', 6);
        c << QString::number(d.est_lever_arm[0], 'f', 6) << QString::number(d.est_lever_arm[1], 'f', 6) << QString::number(d.est_lever_arm[2], 'f', 6);
        c << QString::number(d.itow);
        break;
    }
    case ProtocolID::Fs982u_Param: {
        const auto &d = f.fs982uParam;
        const float *v = reinterpret_cast<const float *>(&d);
        for (int i = 0; i < 64; ++i) {
            if (i == 21)
                c << QString::number(d.CARRIER_TYPE);
            else
                c << QString::number(v[i], 'f', 6);
        }
        break;
    }
    case ProtocolID::Fs982u_Increment: {
        const auto &d = f.fs982uIncrement;
        c << QString::number(d.time_gps_ms);
        for (int i = 0; i < 3; ++i) c << QString::number(d.angle[i], 'f', 6);
        for (int i = 0; i < 3; ++i) c << QString::number(d.speed[i], 'f', 6);
        break;
    }
    default:
        return QString();
    }
    return c.join(',') + QStringLiteral("\n");
}
