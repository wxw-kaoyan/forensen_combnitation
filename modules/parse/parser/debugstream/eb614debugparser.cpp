#include "modules/parse/parser/debugstream/eb614debugparser.h"

#include <QTextStream>
#include <QStringList>

// ════════════════════════════════════════════════════════════════
//  Eb614DebugParser — 614E-B 调试数据流 (0x0101/0x0111/0x0131)
//  parse / formatFrame / csvHeader 的公共逻辑由 MultiIdFrameParser 提供
// ════════════════════════════════════════════════════════════════

QString Eb614DebugParser::csvHeaderFor(ProtocolID pid)
{
    switch (pid) {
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
        for (int i = 0; i < 6;  ++i) s << "新息" << i << ',';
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
        for (int i = 0; i < 6;  ++i) s << "新息" << i << ',';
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

QString Eb614DebugParser::formatFrameFor(ProtocolID pid, const ParsedFrame &f)
{
    QStringList c;
    switch (pid) {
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
        for (int i = 0; i < 21; ++i) c << QString::number(d.pk[i], 'f', 6);
        for (int i = 0; i < 6;  ++i) c << QString::number(d.innov[i], 'f', 6);
        c << QString::number(d.att[0], 'f', 6) << QString::number(d.att[1], 'f', 6) << QString::number(d.att[2], 'f', 6);
        c << QString::number(d.vel[0], 'f', 6) << QString::number(d.vel[1], 'f', 6) << QString::number(d.vel[2], 'f', 6);
        c << QString::number(d.pos[0], 'f', 8) << QString::number(d.pos[1], 'f', 8) << QString::number(d.pos[2], 'f', 3);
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
        // 速度原始单位为 cm/s
        c << QString::number(d.vel[0] * 0.01, 'f', 6) << QString::number(d.vel[1] * 0.01, 'f', 6) << QString::number(d.vel[2] * 0.01, 'f', 6);
        // 位置经纬度为弧度，高程为米
        c << QString::number(d.pos[0] * R2D, 'f', 8) << QString::number(d.pos[1] * R2D, 'f', 8) << QString::number(d.pos[2], 'f', 3);
        c << QString::number(d.gyro_bias[0], 'f', 6) << QString::number(d.gyro_bias[1], 'f', 6) << QString::number(d.gyro_bias[2], 'f', 6);
        // 加表零偏原始单位为 mg
        c << QString::number(d.acceel_bias[0] * 0.001, 'f', 6) << QString::number(d.acceel_bias[1] * 0.001, 'f', 6) << QString::number(d.acceel_bias[2] * 0.001, 'f', 6);
        c << QString::number(d.gyro_scale[0], 'f', 6) << QString::number(d.gyro_scale[1], 'f', 6) << QString::number(d.gyro_scale[2], 'f', 6);
        c << QString::number(d.est_lever_arm[0], 'f', 6) << QString::number(d.est_lever_arm[1], 'f', 6) << QString::number(d.est_lever_arm[2], 'f', 6);
        c << QString::number(d.itow);
        break;
    }
    case ProtocolID::Fs982u_Param: {
        const auto &d = f.fs982uParam;
        // 结构体全部是 4 字节字段且无填充，按 64 个槽位顺序取；第 22 个是 uint32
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
