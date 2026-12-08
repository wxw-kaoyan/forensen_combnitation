#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""同星/原极 CAN 实时解析（姿态 / 陀螺 / 加表）

用法:
    python can_live_parse.py                 # 500k, 监听 0x19FFCC15/CD15/CE15, 无限
    python can_live_parse.py -d 20           # 只跑 20 秒
    python can_live_parse.py -c 0x51 -b 250k # 指定通道 / 波特率
    python can_live_parse.py -o out.csv      # 同时落 CSV

协议（扩展帧，ID 尾字节按实测为 0x15）:
    0x19FFCC15  姿态  roll/pitch/yaw = int16LE / 100 (deg), 字节6-7 = track u16/100
    0x19FFCD15  陀螺  gx/gy/gz = int16LE / 52.0127 (deg/s)
    0x19FFCE15  加表  ax/ay/az = int16LE / 3276.8 (g), 字节6-7 = 状态位
"""
import argparse, csv, ctypes as C, os, struct, sys, time
from ctypes import wintypes as W
from datetime import datetime

BAUDS = {
    '1M': 0x0014, '800k': 0x0016, '500k': 0x001C,
    '250k': 0x011C, '125k': 0x031C, '100k': 0x432F,
}
ID_ATT, ID_GYRO, ID_ACC = 0x19FFCC15, 0x19FFCD15, 0x19FFCE15
ERR_OK, ERR_EMPTY, ERR_INIT = 0x00000, 0x00020, 0x00001


class TPCANMsg(C.Structure):
    _fields_ = [('ID', W.DWORD), ('MSGTYPE', C.c_uint8),
                ('LEN', C.c_uint8), ('DATA', C.c_uint8 * 8)]


def load_api(path):
    p = C.WinDLL(path)
    p.CAN_Initialize.argtypes = [W.WORD, W.WORD, C.c_uint8, W.DWORD, W.WORD]
    p.CAN_Initialize.restype = W.DWORD
    p.CAN_Uninitialize.argtypes = [W.WORD]
    p.CAN_Uninitialize.restype = W.DWORD
    p.CAN_Read.argtypes = [W.WORD, C.POINTER(TPCANMsg), C.POINTER(C.c_uint64)]
    p.CAN_Read.restype = W.DWORD
    p.CAN_GetErrorText.argtypes = [W.DWORD, W.WORD, C.c_char_p]
    p.CAN_GetErrorText.restype = W.DWORD
    return p


def err_text(p, code):
    buf = C.create_string_buffer(256)
    p.CAN_GetErrorText(code, 0, buf)
    return buf.value.decode('gbk', 'replace')


def i16(d, o):
    return struct.unpack_from('<h', d, o)[0]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-c', '--channel', default='0x51')
    ap.add_argument('-b', '--baud', default='500k', choices=list(BAUDS))
    ap.add_argument('-d', '--duration', type=float, default=0.0, help='秒，0=无限')
    ap.add_argument('-o', '--out', default=None, help='同时写 CSV')
    ap.add_argument('--dll', default=None)
    a = ap.parse_args()

    dll = a.dll or os.path.join(os.environ['WINDIR'], 'System32', 'PCANBasic.dll')
    if not os.path.exists(dll):
        print(f'找不到 {dll}', file=sys.stderr)
        return 1
    p = load_api(dll)
    ch = int(a.channel, 16) if a.channel.lower().startswith('0x') else int(a.channel)
    baud = BAUDS[a.baud]

    st = p.CAN_Initialize(ch, baud, 0, 0, 0)
    if st != ERR_OK:
        print(f'CAN_Initialize(0x{ch:02X}, {a.baud}) 失败: 0x{st:05X} {err_text(p, st)}')
        if st == ERR_INIT:
            print('通道已被其他程序占用（如 PCAN-View），请先断开。')
        return 1

    print(f'已连接 通道 0x{ch:02X} @ {a.baud}    监听 0x{ID_ATT:08X} / '
          f'0x{ID_GYRO:08X} / 0x{ID_ACC:08X}')
    print(f'{"时间":>8} | {"加表 X/Y/Z (g)":^30} | {"陀螺 X/Y/Z (°/s)":^30} | '
          f'{"姿态 roll/pitch/yaw (°)":^34} | Hz')
    print('-' * 130)

    fh = None
    wr = None
    if a.out:
        fh = open(a.out, 'w', newline='', encoding='utf-8-sig')
        wr = csv.writer(fh)
        wr.writerow(['本地时间', 'acc_x(g)', 'acc_y(g)', 'acc_z(g)', 'status',
                     'gyro_x(dps)', 'gyro_y(dps)', 'gyro_z(dps)',
                     'roll(deg)', 'pitch(deg)', 'yaw(deg)'])
        fh.flush()

    latest = {ID_ACC: None, ID_GYRO: None, ID_ATT: None}
    counts = {ID_ACC: 0, ID_GYRO: 0, ID_ATT: 0}
    t0 = time.time()
    t_stat = t0
    prev_total = 0
    st_read = ERR_OK
    overrun = 0

    try:
        while True:
            now = time.time()
            if a.duration > 0 and now - t0 >= a.duration:
                break
            m = TPCANMsg()
            ts = C.c_uint64()
            st = p.CAN_Read(ch, C.byref(m), C.byref(ts))
            if st == ERR_EMPTY:
                time.sleep(0.0002)
                continue
            if st != ERR_OK:
                st_read = st
                if st & 0x08:          # PCAN_ERROR_QOVERRUN：接收队列溢出（丢帧）
                    overrun += 1
                    st_read = ERR_OK
                time.sleep(0.001)
                continue

            d = bytes(m.DATA[:m.LEN])
            if m.ID == ID_ACC and m.LEN >= 8:
                latest[ID_ACC] = (i16(d, 0) / 3276.8, i16(d, 2) / 3276.8,
                                  i16(d, 4) / 3276.8, struct.unpack_from('<H', d, 6)[0])
            elif m.ID == ID_GYRO and m.LEN >= 6:
                latest[ID_GYRO] = (i16(d, 0) / 52.0127, i16(d, 2) / 52.0127,
                                   i16(d, 4) / 52.0127)
            elif m.ID == ID_ATT and m.LEN >= 6:
                latest[ID_ATT] = (i16(d, 0) / 100.0, i16(d, 2) / 100.0, i16(d, 4) / 100.0)
            else:
                continue
            counts[m.ID] += 1

            if now - t_stat >= 1.0:
                t_stat = now
                el = now - t0
                acc = latest[ID_ACC]
                gyr = latest[ID_GYRO]
                att = latest[ID_ATT]
                acc_s = (f'{acc[0]:+9.5f} {acc[1]:+9.5f} {acc[2]:+9.5f}' if acc else
                         '        —         —         —')
                gyr_s = (f'{gyr[0]:+9.4f} {gyr[1]:+9.4f} {gyr[2]:+9.4f}' if gyr else
                         '        —         —         —')
                att_s = (f'{att[0]:+9.2f} {att[1]:+9.2f} {att[2]:+9.2f}' if att else
                         '        —         —         —')
                instant = sum(counts.values()) - prev_total   # 本秒实际帧数
                prev_total = sum(counts.values())
                print(f'{el:7.1f}s | {acc_s} | {gyr_s} | {att_s} | {instant:5d} 帧/s')
                sys.stdout.flush()
                if wr:
                    wr.writerow([f'{datetime.now():%Y-%m-%d %H:%M:%S}.{int(now % 1 * 1000):03d}',
                                 *(f'{v:.6f}' for v in (acc[:3] if acc else ('', '', ''))),
                                 acc[3] if acc else '',
                                 *(f'{v:.4f}' for v in (gyr if gyr else ('', '', ''))),
                                 *(f'{v:.2f}' for v in (att if att else ('', '', '')))])
                    fh.flush()
    except KeyboardInterrupt:
        print('\n已中断')
    finally:
        p.CAN_Uninitialize(ch)
        if fh:
            fh.close()

    el = time.time() - t0
    print('-' * 130)
    print(f'共 {el:.1f}s   ' + '  '.join(
        f'0x{k:08X}: {v} 帧 ({v / max(el, 1e-9):.0f} Hz)' for k, v in counts.items()))
    if overrun:
        print(f'接收队列溢出 {overrun} 次（已丢帧，可降低采样或提高优先级）')
    if st_read != ERR_OK:
        print(f'总线/读取错误: 0x{st_read:05X} {err_text(p, st_read)}')
    if a.out:
        print(f'CSV: {a.out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
