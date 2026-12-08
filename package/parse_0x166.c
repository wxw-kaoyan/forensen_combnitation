/*
 * parse166 — 0x0166 组合导航数据流实时解析（x86_64 Linux）
 *
 * 帧格式：AA 55 66 01 5E 00 + payload(94B) + CRC32(4B, 小端)
 * CRC32：多项式 0xEDB88320（反射），初值 1，覆盖帧头+payload，无终值异或
 *
 * 用法：
 *   ./parse166 -d /dev/ttyUSB0 -b 460800     串口实时解析
 *   ./parse166 < log.bin                      从标准输入解析（离线日志）
 *   ./parse166 -t ...                         人读格式，默认 CSV
 *
 * 编码损坏/丢字节时按字节重同步，CRC 错的帧直接丢弃。
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <asm/termbits.h>
#include <asm/ioctls.h>

#define FRAME_ID      0x0166
#define PAYLOAD_LEN   94
#define FRAME_TOTAL   (6 + PAYLOAD_LEN + 4)

static volatile sig_atomic_t g_stop = 0;
static void on_sigint(int sig) { (void)sig; g_stop = 1; }

/* ---------------- CRC32 ---------------- */
static uint32_t crc_table[256];
static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crc_table[i] = c;
    }
}
static uint32_t crc32_1(const uint8_t *p, int len)
{
    uint32_t crc = 1;
    for (int i = 0; i < len; ++i)
        crc = crc_table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc;
}

/* ---------------- 小端读取 ---------------- */
static uint16_t u16le(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static int32_t i32le(const uint8_t *p) { return (int32_t)u32le(p); }
static float f32le(const uint8_t *p)
{
    uint32_t v = u32le(p);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

/* ---------------- 串口 ---------------- */
static int open_serial(const char *dev, int baud)
{
    int fd = open(dev, O_RDONLY | O_NOCTTY);
    if (fd < 0) {
        fprintf(stderr, "打开 %s 失败: %s\n", dev, strerror(errno));
        return -1;
    }
    struct termios2 tio;
    if (ioctl(fd, TCGETS2, &tio) < 0) {
        fprintf(stderr, "读取串口参数失败: %s\n", strerror(errno));
        close(fd);
        return -1;
    }
    tio.c_cflag &= ~(CBAUD | CSIZE | PARENB | CSTOPB | CRTSCTS);
    tio.c_cflag |= BOTHER | CS8 | CLOCAL | CREAD;
    tio.c_iflag = 0;
    tio.c_oflag = 0;
    tio.c_lflag = 0;
    tio.c_ispeed = (speed_t)baud;
    tio.c_ospeed = (speed_t)baud;
    tio.c_cc[VMIN]  = 1;
    tio.c_cc[VTIME] = 0;
    if (ioctl(fd, TCSETS2, &tio) < 0) {
        fprintf(stderr, "设置串口参数失败: %s\n", strerror(errno));
        close(fd);
        return -1;
    }
    ioctl(fd, TCFLSH, TCIFLUSH);
    return fd;
}

/* ---------------- 输出 ---------------- */
static const char *rtk_name(uint8_t s)
{
    switch (s) {
    case 0: return "未定位";
    case 1: return "单点";
    case 2: return "伪距差分";
    case 4: return "固定解";
    case 5: return "浮点解";
    default: return "未知";
    }
}

static void print_csv_header(void)
{
    printf("周内秒(s),GPS周,纬度(deg),经度(deg),高程(m),"
           "北向速度(m/s),东向速度(m/s),地向速度(m/s),"
           "横滚(deg),俯仰(deg),航向(deg),航向角(deg),前轮转角(deg),"
           "加表X(g),加表Y(g),加表Z(g),陀螺X(deg/s),陀螺Y(deg/s),陀螺Z(deg/s),"
           "温度(C),定位状态,星数,差分龄期(s),双天线状态,位置标准差(cm),状态位,保留1,保留2\n");
}

static void print_frame(const uint8_t *p, int human)
{
    uint32_t t_ms = u32le(p);
    uint16_t week = u16le(p + 4);
    double lat = i32le(p + 6)  / 1e7;
    double lon = i32le(p + 10) / 1e7;
    double alt = i32le(p + 14) / 1000.0;
    float vn = f32le(p + 18), ve = f32le(p + 22), vd = f32le(p + 26);
    float roll = f32le(p + 30), pitch = f32le(p + 34), yaw = f32le(p + 38);
    float head = f32le(p + 42), wheel = f32le(p + 46);
    float ax = f32le(p + 50), ay = f32le(p + 54), az = f32le(p + 58);
    float gx = f32le(p + 62), gy = f32le(p + 66), gz = f32le(p + 70);
    float temp = f32le(p + 74);
    uint8_t rtk = p[78], sat = p[79], age = p[80], dual = p[81];
    uint16_t pos_std = u16le(p + 82), flag = u16le(p + 84);
    uint32_t r1 = u32le(p + 86), r2 = u32le(p + 90);

    if (human) {
        printf("%u.%03u  %02d:%02d:%06.3f  W%u  %.7f, %.7f, %.3f m  "
               "V %.3f/%.3f/%.3f  RPY %.3f/%.3f/%.3f  %s(%u) 卫星%u\n",
               t_ms / 1000, t_ms % 1000,
               (int)((t_ms / 1000) / 3600 % 24), (int)((t_ms / 1000) / 60 % 60),
               (double)(t_ms % 60000) / 1000.0,
               week, lat, lon, alt, vn, ve, vd, roll, pitch, yaw,
               rtk_name(rtk), rtk, sat);
        fflush(stdout);
        return;
    }

    printf("%.3f,%u,%.7f,%.7f,%.3f,%.4f,%.4f,%.4f,"
           "%.4f,%.4f,%.4f,%.4f,%.4f,"
           "%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,"
           "%.2f,%s,%u,%u,%u,%u,0x%04X,%u,%u\n",
           t_ms / 1000.0, week, lat, lon, alt,
           vn, ve, vd, roll, pitch, yaw, head, wheel,
           ax, ay, az, gx, gy, gz, temp,
           rtk_name(rtk), sat, age, dual, pos_std, flag, r1, r2);
    fflush(stdout);
}

/* ---------------- 主循环 ---------------- */
static uint8_t buf[65536];
static size_t  buf_len = 0;

static void process(int human)
{
    size_t pos = 0;
    while (pos + 2 <= buf_len) {
        /* 找帧头 AA 55 */
        if (!(buf[pos] == 0xAA && buf[pos + 1] == 0x55)) {
            ++pos;
            continue;
        }
        if (pos + 6 > buf_len)
            break;                         /* 头不完整，等后续数据 */
        uint16_t id  = u16le(buf + pos + 2);
        uint16_t len = u16le(buf + pos + 4);
        if (id != FRAME_ID || len != PAYLOAD_LEN) {
            ++pos;                         /* 假帧头，逐字节重同步 */
            continue;
        }
        if (pos + FRAME_TOTAL > buf_len)
            break;                         /* 整帧未到齐 */
        const uint8_t *f = buf + pos;
        uint32_t crc_rx = u32le(f + 6 + PAYLOAD_LEN);
        uint32_t crc_calc = crc32_1(f, 6 + PAYLOAD_LEN);
        if (crc_rx != crc_calc) {
            ++pos;                         /* 坏帧，丢掉并重同步 */
            continue;
        }
        print_frame(f + 6, human);
        pos += FRAME_TOTAL;
    }
    if (pos > 0) {
        memmove(buf, buf + pos, buf_len - pos);
        buf_len -= pos;
    }
    if (buf_len == sizeof(buf)) {          /* 异常：缓冲区满且无帧，清空 */
        buf_len = 0;
    }
}

static void usage(const char *argv0)
{
    printf(
        "用法: %s [-d 串口设备] [-b 波特率] [-t]\n"
        "  -d <dev>   串口设备，如 /dev/ttyUSB0；不填则从标准输入读取\n"
        "  -b <baud>  波特率，默认 460800\n"
        "  -t         人读格式输出，默认 CSV\n"
        "  -h         显示帮助\n"
        "示例: %s -d /dev/ttyUSB0 -b 460800\n"
        "      %s < log.bin\n",
        argv0, argv0, argv0);
}

int main(int argc, char **argv)
{
    const char *dev = NULL;
    int baud = 460800;
    int human = 0;

    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "-d") && i + 1 < argc) {
            dev = argv[++i];
        } else if (!strcmp(argv[i], "-b") && i + 1 < argc) {
            baud = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-t")) {
            human = 1;
        } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "未知参数: %s\n", argv[i]);
            usage(argv[0]);
            return 1;
        }
    }
    if (baud <= 0) {
        fprintf(stderr, "波特率无效\n");
        return 1;
    }

    crc_init();
    signal(SIGINT, on_sigint);
    signal(SIGTERM, on_sigint);

    int fd = 0;
    if (dev) {
        fd = open_serial(dev, baud);
        if (fd < 0)
            return 1;
        printf("# 已打开 %s @ %d bps\n", dev, baud);
    }

    if (!human) {
        if (dev) printf("# ");
        print_csv_header();
    }

    uint8_t chunk[8192];
    while (!g_stop) {
        ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            fprintf(stderr, "读取失败: %s\n", strerror(errno));
            break;
        }
        if (n == 0)
            break;                          /* stdin EOF */
        if (buf_len + (size_t)n > sizeof(buf))
            buf_len = 0;                    /* 兜底：异常数据清空 */
        memcpy(buf + buf_len, chunk, (size_t)n);
        buf_len += (size_t)n;
        process(human);
    }

    if (fd > 0)
        close(fd);
    return 0;
}
