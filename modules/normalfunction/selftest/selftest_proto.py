# -*- coding: utf-8 -*-
"""
680D Pro 指令自检 —— Python 原型（AT 应答 + 数据流验证 + 复位循环）

用法：
    python selftest_proto.py                    # 模拟设备，跑 1 轮
    python selftest_proto.py --rounds 3         # 跑 3 轮（轮间复位）
    python selftest_proto.py --port COM3        # 真机（115200）
    python selftest_proto.py --list             # 只打印用例表

每轮流程：
    1. 逐条 AT 指令 → 判定应答
    2. 逐项数据流：发设置指令 → 采集 N 秒 → 解析帧头/长度/CRC/速率 → 判定
    3. 写 Markdown 报告
    4. 发二进制复位 0x0009 → 等 "STM32MCU_UPLOAD" → 等重连 → 下一轮
"""
import argparse
import datetime
import os
import struct
import sys
import time

# ══════════════════════════════════════════════════════════════
#  CRC32（与设备一致：poly 0xEDB88320，初值 1，无最终异或）
# ══════════════════════════════════════════════════════════════
_CRC_TAB = []
for _i in range(256):
    _c = _i
    for _ in range(8):
        _c = (_c >> 1) ^ (0xEDB88320 if (_c & 1) else 0)
    _CRC_TAB.append(_c)


def crc32_ota(data, init=1):
    c = init
    for x in data:
        c = _CRC_TAB[(c ^ x) & 0xFF] ^ (c >> 8)
    return c


def build_frame(fid, payload):
    body = bytearray([0xAA, 0x55]) + struct.pack("<H", fid) + struct.pack("<H", len(payload)) + payload
    return bytes(body) + struct.pack("<I", crc32_ota(bytes(body)))


# ══════════════════════════════════════════════════════════════
#  AT 用例（来源：680D Pro 指令文档 表1~表8；数据流设置类见 STREAM_CASES）
# ══════════════════════════════════════════════════════════════
CASES = [
    dict(id="CONFIG", cmd="AT+CONFIG", danger="reader", timeout=3,
         expect=dict(end=None, contains=["VERSION=", "OUT_RATE=", "IMU_AXIS_CONFIG="])),
    dict(id="VERSION", cmd="AT+VERSION", danger="reader", timeout=3,
         expect=dict(end="OK", contains=["+VERSION", "VERSION=", "IMU_VERSION=", "982_VERSION="])),
    dict(id="LWIPNET_IP", cmd="AT+LWIPNET_IP", danger="reader", timeout=2,
         expect=dict(end=None, contains=["IP=", "MASK=", "GW=", "LINK="])),
    dict(id="GET_NET", cmd="AT+GET_NET", danger="reader", timeout=3,
         expect=dict(end=None, contains=["IP=", "MASK=", "GW=", "DNS=", "NTP_EN="])),
    dict(id="GET_STREAM_OUT", cmd="AT+GET_STREAM_OUT", danger="reader", timeout=3,
         expect=dict(end="OK", contains=["+GET_STREAM_OUT", "232:", "NAV "])),
    dict(id="GET_PARAM", cmd="AT+GET_PARAM={}", args=["34"], danger="reader", timeout=2,
         expect=dict(end="OK", contains=["p[34]="])),
    dict(id="GET_OBD_TYPE", cmd="AT+GET_OBD_TYPE", danger="reader", timeout=2,
         expect=dict(end=None, contains=["CAN_OBD_TYPE="])),
    # 网口 / NTRIP
    dict(id="IP_SET", cmd="AT+IP={}", args=["192.168.1.123"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=["IP=192.168.1.123"])),
    dict(id="MASK_SET", cmd="AT+MASK={}", args=["255.255.255.0"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=["MASK=255.255.255.0"])),
    dict(id="GW_SET", cmd="AT+GW={}", args=["192.168.1.1"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=["GW=192.168.1.1"])),
    dict(id="DNS_SET", cmd="AT+DNS={}", args=["192.168.1.1"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=["DNS=192.168.1.1"])),
    dict(id="NTP_EN", cmd="AT+NTP_EN={}", args=["0"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=["NTP_EN=0"])),
    dict(id="NTP_HOST", cmd="AT+NTP_HOST={}", args=["caster.example.com"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=["NTP_HOST=caster.example.com"])),
    dict(id="NTP_PORT", cmd="AT+NTP_PORT={}", args=["2101"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=["NTP_PORT=2101"])),
    dict(id="NTP_MNT", cmd="AT+NTP_MNT={}", args=["MOUNT"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=["NTP_MNT=MOUNT"])),
    dict(id="NTP_USER", cmd="AT+NTP_USER={}", args=["user"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=["NTP_USER=user"])),
    dict(id="NTP_PASS", cmd="AT+NTP_PASS={}", args=["pass"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=["NTP_PASS=pass"])),
    # 输出频率
    dict(id="OUTRATE", cmd="AT+OUTRATE={}", args=["100"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="SETNO", cmd="AT+SETNO", danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    # CAN
    dict(id="CAN_BAUD", cmd="AT+CAN_BAUD={}", args=["500"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["CAN_BAUD=500"])),
    dict(id="CANFD_BAUD", cmd="AT+CANFD_BAUD={}", args=["2000"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["CANFD_BAUD=2000"])),
    dict(id="CAN_MODE", cmd="AT+CAN_MODE={}", args=["0"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="CAN_TERM", cmd="AT+CAN_TERM={}", args=["0"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["CAN_TERM=0"])),
    dict(id="CAN_GGA", cmd="AT+CAN_GGA={}", args=["0"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["CAN_GGA=0"])),
    dict(id="CAN_TX_DIS", cmd="AT+CAN_TX_DIS={}", args=["0"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["CAN_TX_DIS=0"])),
    dict(id="SET_OBD_TYPE", cmd="AT+SET_OBD_TYPE={}", args=["50"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=["CAN_OBD_TYPE="])),
    # 通用
    dict(id="PARAM", cmd="AT+PARAM={}", args=["34,33"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["p[34]="])),
    dict(id="IMU_AXIS_CONFIG", cmd="AT+IMU_AXIS_CONFIG={}", args=["1"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="BAUD", cmd="AT+BAUD={}", args=["115200"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["BAUD="])),
    dict(id="BAUD_485", cmd="AT+BAUD_485={}", args=["115200"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["BAUD_485="])),
    dict(id="SAVE", cmd="AT+SAVE", danger="writer", timeout=3,
         expect=dict(end="OK", contains=[])),
    # 算法
    dict(id="RESET", cmd="AT+RESET", danger="action", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="START_INIT", cmd="AT+START_INIT", danger="action", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="CLUB_VECTOR", cmd="AT+CLUB_VECTOR={}", args=["1.4,-0.42,-1.82"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["GPS_POS_X=", "GPS_POS_Y=", "GPS_POS_Z="])),
    dict(id="OD_VECTOR", cmd="AT+OD_VECTOR={}", args=["-0.4,-0.2,0.28"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["ODO_POS_X=", "ODO_POS_Y=", "ODO_POS_Z="])),
    dict(id="PROJ_VECTOR", cmd="AT+PROJ_VECTOR={}", args=["1.4,-0.42,-1.82"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["PROJ_POS_X=", "PROJ_POS_Y=", "PROJ_POS_Z="])),
    dict(id="RTK_ANGLE", cmd="AT+RTK_ANGLE={}", args=["0"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["ANGLE="])),
    dict(id="ALIGN_VEL", cmd="AT+ALIGN_VEL={}", args=["1.0"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="WHEEL_BASE", cmd="AT+WHEEL_BASE={}", args=["2.5"], danger="writer", timeout=2,
         expect=dict(end=None, contains=["WHEEL_BASE="])),
    dict(id="LEVER_ARM_ENABLE", cmd="AT+LEVER_ARM_ENABLE", danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="LPCF", cmd="AT+LPCF={}", args=["0"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="EST_GNSS_ANGLE", cmd="AT+EST_GNSS_ANGLE", danger="action", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="USE_GNSS_HEADING", cmd="AT+USE_GNSS_HEADING={}", args=["1"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="POS_SMOOTH", cmd="AT+POS_SMOOTH={}", args=["1"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="LOW_SPEED_MODE", cmd="AT+LOW_SPEED_MODE={}", args=["1"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="GNSS_ROBUST", cmd="AT+GNSS_ROBUST={}", args=["1,0.5"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="USE_NHC", cmd="AT+USE_NHC={}", args=["1"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="GHC_R", cmd="AT+GHC_R={}", args=["0.1,1.0"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="GPOS_R", cmd="AT+GPOS_R={}", args=["0.1,0.2,2.0,4.0"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="GVEL_R", cmd="AT+GVEL_R={}", args=["0.05,1.0"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="ZUPT_R", cmd="AT+ZUPT_R={}", args=["0.01,0.1"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="NHC_R", cmd="AT+NHC_R={}", args=["0.1,0.05,1.0,0.5"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="ODO_R", cmd="AT+ODO_R={}", args=["0.05,0.5"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="ZARU_R", cmd="AT+ZARU_R={}", args=["0.01,0.02"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    dict(id="POSTPRO_MODE", cmd="AT+POSTPRO_MODE={}", args=["0"], danger="writer", timeout=2,
         expect=dict(end="OK", contains=[])),
    # 危险（最后）
    dict(id="PARAM_RESET", cmd="AT+PARAM_RESET", danger="destructive", timeout=5,
         expect=dict(end="OK", contains=[])),
    dict(id="SD_FORMAT", cmd="AT+SD_FORMAT", danger="destructive", timeout=60,
         expect=dict(end="OK", contains=["SD format start"])),
    dict(id="BUS_MODE", cmd="AT+BUS_MODE={}", args=["0"], danger="destructive", timeout=2,
         expect=dict(end=None, contains=["BUS_MODE="])),
]

# ══════════════════════════════════════════════════════════════
#  数据流用例：发设置指令 → 采 N 秒 → 解析帧
#  proto: NAV / APPEND / DEBUG / NMEA
# ══════════════════════════════════════════════════════════════
STREAM_CASES = [
    dict(id="STREAM_NAV", set_cmd="AT+SETNAV", proto="NAV",
         fid=0x0166, length=0x005E, hz=100),
    dict(id="STREAM_NAV_APPEND", set_cmd="AT+SETNAV_APPEND", proto="APPEND",
         fid=0x0167, length=0x008D, hz=100),
    dict(id="STREAM_DEBUG", set_cmd="AT+SETDEBUG", proto="DEBUG",
         fid=None, length=None, hz=None),
    dict(id="STREAM_GGA", set_cmd="AT+GPGGA={}", args=["1"], proto="NMEA", talker="GGA", hz=1),
    dict(id="STREAM_RMC", set_cmd="AT+GPRMC={}", args=["1"], proto="NMEA", talker="RMC", hz=1),
    dict(id="STREAM_VTG", set_cmd="AT+GPVTG={}", args=["1"], proto="NMEA", talker="VTG", hz=1),
    dict(id="STREAM_HDT", set_cmd="AT+GPHDT={}", args=["1"], proto="NMEA", talker="HDT", hz=1),
]

RESET_FRAME = bytes.fromhex("55AA09001800" + "00" * 24 + "55339E39")
RESET_BANNER = "STM32MCU_UPLOAD"

# ══════════════════════════════════════════════════════════════
#  P 参数 34：数据流输出位表
#  232 bit0~3 / 485 bit4~7 / TCP6000 bit8~11 / TCP6100 bit12~15
#  每个端口 4 位：1=NMEA 2=调试 4=NAV 8=NAV_APPEND
# ══════════════════════════════════════════════════════════════
P34_PORTS = [("232", 0, True), ("485", 4, False),
             ("NET6000", 8, False), ("NET6100", 12, False)]
P34_KINDS = ["NMEA", "HEX", "NAV", "NAV_APPEND"]
P34_BITS = []
for _port, _shift, _observable in P34_PORTS:
    for _k in range(4):
        P34_BITS.append(dict(
            value=1 << (_shift + _k),
            port=_port, kind=P34_KINDS[_k],
            observable=_observable,
            id="P34_%d" % (1 << (_shift + _k))))



# ══════════════════════════════════════════════════════════════
#  设备
# ══════════════════════════════════════════════════════════════
class MockDevice:
    def __init__(self):
        self.port = "MOCK"
        self.connected = False
        self._lines = []
        self._mode = "OFF"
        self._p34 = 0

    def open(self):
        self.connected = True
        self._lines = []
        self._mode = "OFF"
        return True

    def close(self):
        self.connected = False

    def write(self, data):
        if data == RESET_FRAME:
            self._lines = [RESET_BANNER + " 800013U"]
            self._mode = "OFF"
            return
        cmd = data.decode(errors="ignore").strip()
        if cmd.startswith("AT+PARAM=34,"):
            self._p34 = int(cmd.split(",", 1)[1])
            nib = self._p34 & 0xF          # 232 口低 4 位
            self._mode = {1: "GGA", 2: "DEBUG", 4: "NAV", 8: "APPEND"}.get(nib, "OFF")
        if cmd == "AT+SETNAV":
            self._mode = "NAV"
        elif cmd == "AT+SETNAV_APPEND":
            self._mode = "APPEND"
        elif cmd == "AT+SETDEBUG":
            self._mode = "DEBUG"
        elif cmd.startswith("AT+GPGGA"):
            self._mode = "GGA"
        elif cmd.startswith("AT+GPRMC"):
            self._mode = "RMC"
        elif cmd.startswith("AT+GPVTG"):
            self._mode = "VTG"
        elif cmd.startswith("AT+GPHDT"):
            self._mode = "HDT"
        elif cmd == "AT+SETNO":
            self._mode = "OFF"
        self._lines = self._make(cmd)

    def _make(self, cmd):
        if cmd == "AT+CONFIG":
            self._resp = "\r\n".join([
                "VERSION=680D Pro V1.0.0", "OUT_RATE=100", "IMU_AXIS_CONFIG=1",
                "RTK_ANGLE=0.000", "GNSS_LEVER_ARM=1.40,-0.42,-1.82",
                "PROJ_LEVER_ARM=0.00,0.00,0.00", "ODO_LEVER_ARM=-0.40,-0.20,0.28",
                "ALIGN_VEL=1.000", "WHEEL_BASE=2.500", "LP_FILTER=0x0",
                "IMU_INST_ANGLE=0,0,0", "LEVER_ARM_ENABLE=0", "EST_GNSS_ANGLE=0",
                "USE_GNSS_HEADING=1", "POS_SMOOTH=1", "LOW_SPEED_MODE=0",
                "GNSS_ROBUST=0", "USE_NHC=1", "PARAM_ANTENNA_INST_ANGLE=0.000",
                "PARAM_ANTENNA_MODIFY_ANGLE=0.000", "BUS_MODE=CAN", "CAN_BAUD=500",
                "CAN_TERM=0", "CAN_MODE=0", "CAN_GGA=0", "CAN_TX_DIS=0",
                "POSTPRO_MODE=0", "GHC_R=0.1,1.0", "GPOS_R=0.1,0.2,2.0,4.0",
                "GVEL_R=0.05,1.0", "NHC_R=0.1,0.05,1.0,0.5", "ODO_R=0.05,0.5",
                "ZUPT_R=0.01,0.1", "ZARU_R=0.01,0.02", "param_crc_calid=1", "OK"])
        elif cmd == "AT+VERSION":
            self._resp = "\r\n".join(["+VERSION", "VERSION=1.0.0", "IMU_VERSION=2.3.1",
                                      "982_VERSION=UM982_R4.10", "OK"])
        elif cmd == "AT+LWIPNET_IP":
            self._resp = "\r\n".join(["IP=192.168.1.123,", "MASK=255.255.255.0,",
                                      "GW=192.168.1.1,", "LINK=1"])
        elif cmd == "AT+GET_NET":
            self._resp = "\r\n".join(["IP=192.168.1.123", "MASK=255.255.255.0",
                                      "GW=192.168.1.1", "DNS=192.168.1.1", "NTP_EN=0",
                                      "NTP_HOST=NONE", "NTP_PORT=NONE", "NTP_MNT=NONE",
                                      "NTP_USER=NONE", "NTP_PASS=NONE", "OK"])
        elif cmd == "AT+GET_STREAM_OUT":
            names = ["NMEA", "HEX", "NAV", "NAV_APPEND"]
            plines = []
            for i, port in enumerate(("232", "485", "NET6000", "NET6100")):
                nib = (self._p34 >> (4 * i)) & 0xF
                val = "NONE"
                for b in range(4):
                    if nib & (1 << b):
                        val = names[b]
                        break
                plines.append("%s:%s" % (port, val))
            self._resp = "\r\n".join(["+GET_STREAM_OUT", "p[34]=%d" % self._p34] + plines +
                                     ["NAV 100Hz", "NAV_APPEND 100Hz", "DEBUG 100Hz",
                                      "NMEA:GGA 1Hz,RMC 1Hz,VTG 1Hz,HDT 1Hz,ZDA 1Hz,ATT 1Hz,CHC 1Hz",
                                      "CAN:CANFD OUT ON 100Hz,GGA OFF 1Hz", "OK"])
        elif cmd.startswith("AT+GET_PARAM="):
            self._resp = "p[%s]=33\r\nOK" % cmd.split("=", 1)[1]
        elif cmd.startswith("AT+PARAM="):
            self._resp = "p[%s]=%s" % tuple(cmd.split("=", 1)[1].split(","))
        elif cmd == "AT+GET_OBD_TYPE":
            self._resp = "CAN_OBD_TYPE=50.000"
        elif cmd.startswith("AT+IP="):
            self._resp = "OK\r\nIP=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+MASK="):
            self._resp = "OK\r\nMASK=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+GW="):
            self._resp = "OK\r\nGW=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+DNS="):
            self._resp = "OK\r\nDNS=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+NTP_"):
            k, v = cmd[3:].split("=", 1)
            self._resp = "OK\r\n%s=%s" % (k, v)
        elif cmd.startswith("AT+CAN_BAUD="):
            self._resp = "CAN_BAUD=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+CANFD_BAUD="):
            self._resp = "CANFD_BAUD=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+CAN_TERM="):
            self._resp = "CAN_TERM=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+CAN_GGA="):
            self._resp = "CAN_GGA=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+CAN_TX_DIS="):
            self._resp = "CAN_TX_DIS=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+SET_OBD_TYPE="):
            self._resp = "OK\r\nCAN_OBD_TYPE=%s.000" % cmd.split("=", 1)[1]
        elif cmd.startswith("AT+BAUD="):
            self._resp = "BAUD=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+BAUD_485="):
            self._resp = "BAUD=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+CLUB_VECTOR="):
            x, y, z = cmd.split("=", 1)[1].split(",")
            self._resp = "GPS_POS_X=%s\r\nGPS_POS_Y=%s\r\nGPS_POS_Z=%s" % (x, y, z)
        elif cmd.startswith("AT+OD_VECTOR="):
            x, y, z = cmd.split("=", 1)[1].split(",")
            self._resp = "ODO_POS_X=%s\r\nODO_POS_Y=%s\r\nODO_POS_Z=%s" % (x, y, z)
        elif cmd.startswith("AT+PROJ_VECTOR="):
            x, y, z = cmd.split("=", 1)[1].split(",")
            self._resp = "PROJ_POS_X=%s\r\nPROJ_POS_Y=%s\r\nPROJ_POS_Z=%s" % (x, y, z)
        elif cmd.startswith("AT+RTK_ANGLE="):
            self._resp = "ANGLE=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+WHEEL_BASE="):
            self._resp = "WHEEL_BASE=" + cmd.split("=", 1)[1]
        elif cmd.startswith("AT+BUS_MODE="):
            self._resp = "BUS_MODE=CAN" if cmd.split("=", 1)[1] == "0" else "BUS_MODE=485"
        elif cmd == "AT+SD_FORMAT":
            self._resp = "SD format start\r\nOK"
        else:
            self._resp = "OK"
        return [x for x in self._resp.split("\r\n") if x]

    def readline(self, timeout):
        if not self._lines:
            time.sleep(min(timeout, 0.005))
            return None
        line = self._lines.pop(0)
        time.sleep(0.002)
        return line

    def read_bytes(self, duration):
        """模拟：按当前模式合成数据流"""
        if self._mode == "NAV":
            return b"".join(build_frame(0x0166, bytes(94)) for _ in range(int(100 * duration)))
        if self._mode == "APPEND":
            return b"".join(build_frame(0x0167, bytes(138)) for _ in range(int(100 * duration)))
        if self._mode == "DEBUG":
            return b"".join(build_frame(0x0168, bytes(64)) for _ in range(int(100 * duration)))
        if self._mode in ("GGA", "RMC", "VTG", "HDT"):
            body = "$GP%s,DEMO,1,2,3*00\r\n" % self._mode
            return (body * max(1, int(1 * duration))).encode()
        time.sleep(min(duration, 0.05))
        return b""


class SerialDevice:
    def __init__(self, port, baud=115200):
        import serial
        self._serial_mod = serial
        self.port = port
        self.baud = baud
        self.ser = None

    def open(self):
        try:
            self.ser = self._serial_mod.Serial(self.port, self.baud, timeout=0.05)
            time.sleep(0.2)
            self.ser.reset_input_buffer()
            return True
        except Exception as e:
            print("  打开串口失败:", e)
            return False

    def close(self):
        if self.ser:
            self.ser.close()
            self.ser = None

    def write(self, data):
        if self.ser:
            self.ser.write(data)
            self.ser.flush()

    def readline(self, timeout):
        if not self.ser:
            return None
        end = time.time() + timeout
        buf = b""
        while time.time() < end:
            ch = self.ser.read(1)
            if not ch:
                continue
            if ch == b"\n":
                return buf.decode(errors="ignore").strip("\r")
            buf += ch
        return buf.decode(errors="ignore").strip("\r") or None

    def read_bytes(self, duration):
        if not self.ser:
            return b""
        end = time.time() + duration
        buf = bytearray()
        while time.time() < end:
            chunk = self.ser.read(4096)
            if chunk:
                buf += chunk
        return bytes(buf)

    def reopen(self, baud):
        self.close()
        self.baud = baud
        return self.open()

    def detect_baud(self, candidates=(115200, 230400, 460800, 921600)):
        """复位后波特率可能变（AT+BAUD 重启生效），逐个试到有 +VERSION 应答"""
        for b in candidates:
            if not self.reopen(b):
                continue
            time.sleep(0.15)
            self.write(b"AT+VERSION\r\n")
            if b"+VERSION" in self.read_bytes(0.6):
                return b
        return 0


# ══════════════════════════════════════════════════════════════
#  执行：AT 用例
# ══════════════════════════════════════════════════════════════
ORDER = {"reader": 0, "writer": 1, "action": 2, "destructive": 3}


def run_case(dev, case, attempts=3, interval=0.2):
    """任何失败（超时/空应答/Failed!!!/BUSY）都最多重试 3 次，仍失败则记 ❌ 继续下一条"""
    res = None
    for i in range(attempts):
        res = _run_case_once(dev, case)
        res["attempts"] = i + 1
        if res["ok"]:
            return res
        if i + 1 < attempts:
            time.sleep(interval)
    return res


def _run_case_once(dev, case):
    text = case["cmd"]
    if "{}" in text:
        text = text.replace("{}", case["args"][0] if case["args"] else "")
    exp = case["expect"]
    term = exp.get("end")
    must = exp.get("contains") or []
    timeout = case.get("timeout", 2)

    t0 = time.time()
    dev.write((text + "\r\n").encode())
    lines = []
    end = t0 + timeout
    finished = False
    empty = 0
    while time.time() < end:
        line = dev.readline(max(0.02, min(0.2, end - time.time())))
        if line is None:
            empty += 1
            if term is None and lines and empty >= 3:
                finished = True
                break
            continue
        empty = 0
        lines.append(line)
        if term and line.strip() == term:
            if must:      # OK 之后可能还有回显行（如 AT+IP= 的 IP=...）
                quiet = 0
                extra_end = time.time() + 0.3
                while time.time() < extra_end:
                    more = dev.readline(0.02)
                    if more is None:
                        quiet += 1
                        if quiet >= 3:
                            break
                        continue
                    quiet = 0
                    lines.append(more)
            finished = True
            break
    if term is None and lines:
        finished = True
    cost = (time.time() - t0) * 1000

    joined = "\n".join(lines)
    ok = finished and all(m in joined for m in must)
    return dict(id=case["id"], sent=text, danger=case["danger"],
                resp=" / ".join(lines[:6]) + (" …" if len(lines) > 6 else ""),
                cost=cost, ok=ok)


# ══════════════════════════════════════════════════════════════
#  执行：数据流用例
# ══════════════════════════════════════════════════════════════
def parse_aa55_frames(data):
    """扫 AA55 帧：返回 [(fid, len, crc_ok)]"""
    out = []
    i = 0
    n = len(data)
    while i + 6 <= n:
        if data[i] == 0xAA and data[i + 1] == 0x55:
            fid = data[i + 2] | (data[i + 3] << 8)
            ln = data[i + 4] | (data[i + 5] << 8)
            total = 6 + ln + 4
            if i + total <= n:
                got = int.from_bytes(data[i + 6 + ln:i + total], "little")
                calc = crc32_ota(data[i:i + 6 + ln])
                out.append((fid, ln, got == calc))
                i += total
                continue
        i += 1
    return out


def run_stream_case(dev, case, duration):
    cmd = case["set_cmd"]
    if "{}" in cmd:
        cmd = cmd.replace("{}", case.get("args", [""])[0])
    dev.write((cmd + "\r\n").encode())
    time.sleep(0.05)
    dev.read_bytes(0.1)            # 丢弃设置回显

    t0 = time.time()
    data = dev.read_bytes(duration)
    cost = (time.time() - t0) * 1000

    if case["proto"] in ("NAV", "APPEND", "DEBUG"):
        frames = parse_aa55_frames(data)
        ids = [f for f in frames if case["fid"] is None or f[0] == case["fid"]]
        crc_bad = sum(1 for f in ids if not f[2])
        hz = len(ids) / duration if duration > 0 else 0
        ok = len(ids) > 0 and crc_bad == 0
        if case["length"] is not None:
            ok = ok and all(f[1] == case["length"] for f in ids)
        detail = "帧 %d，CRC 错 %d，实测 %.0f Hz" % (len(ids), crc_bad, hz)
        if case["length"] is not None:
            detail += "，帧长 0x%04X" % case["length"]
    else:
        talker = case["talker"].encode()
        cnt = 0
        for pre in (b"$GP", b"$GN", b"$GB", b"$BD", b"$GL", b"$GA"):
            cnt += data.count(pre + talker)
        hz = cnt / duration if duration > 0 else 0
        ok = cnt > 0
        detail = "%s 语句 %d 条，实测 %.1f Hz" % (case["talker"], cnt, hz)

    # 收尾：静默，避免污染后续 AT 应答
    dev.write(b"AT+SETNO\r\n")
    time.sleep(0.1)
    dev.read_bytes(0.2)
    return dict(id=case["id"], sent=cmd, detail=detail, cost=cost, ok=ok)


# ══════════════════════════════════════════════════════════════
#  执行：P 参数 34 位表
# ══════════════════════════════════════════════════════════════
def p34_ports(resp):
    out = {}
    for line in resp.decode(errors="ignore").splitlines():
        line = line.strip()
        for k, _, _ in P34_PORTS:
            if line.startswith(k + ":"):
                out[k] = line.split(":", 1)[1].strip()
    return out


def classify_stream(data):
    nmea = 0
    for pre in (b"$GP", b"$GN", b"$GB", b"$BD", b"$GL", b"$GA"):
        nmea += data.count(pre)
    f166 = f167 = other = 0
    i = 0
    while i + 6 <= len(data):
        if data[i] == 0xAA and data[i + 1] == 0x55:
            fid = data[i + 2] | (data[i + 3] << 8)
            ln = data[i + 4] | (data[i + 5] << 8)
            if i + 6 + ln + 4 <= len(data):
                if fid == 0x0166:
                    f166 += 1
                elif fid == 0x0167:
                    f167 += 1
                else:
                    other += 1
                i += 6 + ln + 4
                continue
        i += 1
    return nmea, f166, f167, other


def run_p34_cases(dev, duration):
    results = []
    dev.write(b"AT+SETNO\r\n"); time.sleep(0.1); dev.read_bytes(0.1)

    for c in P34_BITS:
        dev.write(("AT+PARAM=34,%d\r\n" % c["value"]).encode())
        time.sleep(0.12)
        echo = dev.read_bytes(0.25).decode(errors="ignore")
        echo_ok = ("p[34]=%d" % c["value"]) in echo

        dev.write(b"AT+GET_STREAM_OUT\r\n"); time.sleep(0.12)
        ports = p34_ports(dev.read_bytes(0.5))
        got = ports.get(c["port"], "?")
        cfg_ok = (got == c["kind"])

        observed = ""
        obs_ok = True
        if c["observable"]:
            if c["kind"] == "NMEA":
                # 组合验证：位表 + 语句频率，缺一不出数
                for sc in ("AT+GPGGA=1", "AT+GPRMC=1", "AT+GPATT=1"):
                    dev.write((sc + "\r\n").encode()); time.sleep(0.08)
                    dev.read_bytes(0.1)
            dev.read_bytes(0.15)
            data = dev.read_bytes(duration)
            nmea, f166, f167, other = classify_stream(data)
            if c["kind"] == "NMEA":
                observed = "NMEA %d 条" % nmea
                obs_ok = nmea > 0
            elif c["kind"] == "HEX":
                observed = "AA55 帧 %d" % other
                obs_ok = other > 0
            elif c["kind"] == "NAV":
                observed = "0x0166 %d 帧" % f166
                obs_ok = f166 > 0
            else:
                observed = "0x0167 %d 帧" % f167
                obs_ok = f167 > 0
        else:
            observed = "（该端口未接，仅校验配置）"

        results.append(dict(id=c["id"], desc="%s %s" % (c["port"], c["kind"]),
                            cfg=got, observed=observed,
                            ok=echo_ok and cfg_ok and obs_ok))

    for sc in ("AT+GPGGA=0", "AT+GPRMC=0", "AT+GPATT=0"):
        dev.write((sc + "\r\n").encode()); time.sleep(0.06)
        dev.read_bytes(0.08)
    dev.write(b"AT+PARAM=34,0\r\n"); time.sleep(0.1); dev.read_bytes(0.2)
    dev.write(b"AT+SETNO\r\n"); time.sleep(0.1); dev.read_bytes(0.2)
    return results


# ══════════════════════════════════════════════════════════════
#  复位
# ══════════════════════════════════════════════════════════════
def do_reset(dev, wait_s):
    print("  [复位] 发送 0x0009 二进制帧 …")
    dev.write(RESET_FRAME)
    ok_banner = False
    end = time.time() + 3
    got = []
    while time.time() < end:
        line = dev.readline(0.2)
        if line is None:
            continue
        got.append(line)
        if RESET_BANNER in line:
            ok_banner = True
            break
    print("  应答:", " / ".join(got) if got else "(无)")
    if not ok_banner:
        print("  [警告] 未收到", RESET_BANNER)

    dev.close()
    print("  等待设备重启并重连（%d s）…" % wait_s)
    time.sleep(wait_s)
    if hasattr(dev, "detect_baud"):
        b = dev.detect_baud()
        ok = b > 0
        print("  重连:", ("%d 波特率" % b) if ok else "失败")
    else:
        ok = dev.open()
        print("  重连:", "成功" if ok else "失败")
    return ok_banner and ok


# ══════════════════════════════════════════════════════════════
#  报告
# ══════════════════════════════════════════════════════════════
def write_report(path, rounds, started):
    lines = ["# 680D Pro 指令自检报告", "",
             "- 开始时间：%s" % started.strftime("%Y-%m-%d %H:%M:%S"),
             "- 生成时间：%s" % datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
             "- 轮次数：%d" % len(rounds), ""]

    if len(rounds) > 1:
        lines += ["## 总览", "",
                  "| 轮次 | AT | 数据流 | P34 | 复位 |", "|---|---|---|---|---|"]
        for idx, r in enumerate(rounds, 1):
            at, streams, p34 = r["at"], r["stream"], (r.get("p34") or [])
            lines.append("| %d | %d/%d | %d/%d | %d/%d | %s |"
                         % (idx,
                            sum(1 for x in at if x["ok"]), len(at),
                            sum(1 for x in streams if x["ok"]), len(streams),
                            sum(1 for x in p34 if x["ok"]), len(p34),
                            "成功" if r["reset"] else ("未执行" if idx == len(rounds) else "失败")))
        lines.append("")
    for idx, r in enumerate(rounds, 1):
        at, streams = r["at"], r["stream"]
        p34 = r.get("p34") or []
        # 长跑（多轮）时只展开有失败的轮次，避免报告膨胀到几十万行
        has_fail = (any(not x["ok"] for x in at)
                    or any(not x["ok"] for x in streams)
                    or any(not x["ok"] for x in p34))
        if len(rounds) > 1 and not has_fail:
            continue
        p_at = sum(1 for x in at if x["ok"])
        p_st = sum(1 for x in streams if x["ok"])
        p_p34 = sum(1 for x in p34 if x["ok"])
        lines += ["## 第 %d 轮" % idx, "",
                  "- AT 指令：**%d/%d 通过**" % (p_at, len(at)),
                  "- 数据流：**%d/%d 通过**" % (p_st, len(streams)),
                  "- P34 位表：**%d/%d 通过**" % (p_p34, len(p34)),
                  "- 复位：%s" % ("成功" if r["reset"] else ("未执行" if idx == len(rounds) else "失败")),
                  "", "### AT 指令", "",
                  "| # | 用例 | 发送 | 应答（截断） | 耗时(ms) | 结果 |",
                  "|---|---|---|---|---|---|"]
        for i, x in enumerate(at, 1):
            mark = "✅" if x["ok"] else "❌"
            if x.get("attempts", 1) > 1:
                mark += "（%d 次）" % x["attempts"]
            lines.append("| %d | %s | `%s` | %s | %.0f | %s |"
                         % (i, x["id"], x["sent"], x["resp"].replace("|", "\\|"),
                            x["cost"], mark))
        lines += ["", "### 数据流", "",
                  "| # | 用例 | 设置指令 | 实测 | 耗时(ms) | 结果 |",
                  "|---|---|---|---|---|---|"]
        for i, x in enumerate(streams, 1):
            lines.append("| %d | %s | `%s` | %s | %.0f | %s |"
                         % (i, x["id"], x["sent"], x["detail"].replace("|", "\\|"),
                            x["cost"], "✅" if x["ok"] else "❌"))
        if p34:
            lines += ["", "### P34 数据流位表", "",
                      "| # | p[34] | 端口/类型 | GET_STREAM_OUT 回读 | 232 实测 | 结果 |",
                      "|---|---|---|---|---|---|"]
            for i, x in enumerate(p34, 1):
                val = x["id"].split("_")[-1]
                lines.append("| %d | %s | %s | %s | %s | %s |"
                             % (i, val, x["desc"], x["cfg"], x["observed"],
                                "✅" if x["ok"] else "❌"))
        lines.append("")
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    return path


# ══════════════════════════════════════════════════════════════
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default=None, help="串口，如 COM3；不填则模拟")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--rounds", type=int, default=1)
    ap.add_argument("--reset-wait", type=int, default=10)
    ap.add_argument("--stream-sec", type=float, default=1.0, help="每项数据流采集时长")
    ap.add_argument("--skip-destructive", action="store_true",
                    help="跳过 PARAM_RESET / SD_FORMAT / BUS_MODE")
    ap.add_argument("--max-fail-rounds", type=int, default=3,
                    help="连续多少轮通过率低于 50%% 就停止（长跑保护）")
    ap.add_argument("--out", default=None)
    ap.add_argument("--list", action="store_true")
    args = ap.parse_args()

    if args.list:
        for c in sorted(CASES, key=lambda x: ORDER[x["danger"]]):
            print("AT   %-18s %-11s %s" % (c["id"], c["danger"],
                                           c["cmd"].format(*c.get("args", []))))
        for c in STREAM_CASES:
            print("流   %-18s %-11s %s" % (c["id"], c["proto"],
                                           c["set_cmd"].format(*c.get("args", []))))
        return 0

    out = args.out or os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                   "selftest_report.md")
    dev = MockDevice() if not args.port else SerialDevice(args.port, args.baud)
    if not dev.open():
        return 1

    if isinstance(dev, SerialDevice):
        # AT+BAUD 重启后生效：测试值必须写当前波特率，否则复位后就断联
        cur = str(dev.baud)
        for c in CASES:
            if c["id"] in ("BAUD", "BAUD_485"):
                c["args"] = [cur]
        print("当前波特率 %s（AT+BAUD/BAUD_485 用例写入同值）" % cur)

    cases = sorted(CASES, key=lambda x: ORDER[x["danger"]])
    if args.skip_destructive:
        cases = [c for c in cases if c["danger"] != "destructive"]
    print("AT 用例 %d 条，数据流用例 %d 条，%d 轮，设备=%s"
          % (len(cases), len(STREAM_CASES), args.rounds, dev.port))

    rounds = []
    bad_rounds = 0
    started = datetime.datetime.now()
    for r in range(args.rounds):
        print("\n===== 第 %d 轮 =====" % (r + 1))

        print("-- AT 指令 --")
        at_results = []
        for c in cases:
            res = run_case(dev, c)
            at_results.append(res)
            print("  %-18s %s  %4.0fms  %s%s" % (res["id"], "OK " if res["ok"] else "FAIL",
                                                 res["cost"], res["resp"][:60],
                                                 "" if res.get("attempts", 1) == 1
                                                 else "  [%d 次]" % res["attempts"]))

        print("-- 数据流 --")
        st_results = []
        for c in STREAM_CASES:
            res = run_stream_case(dev, c, args.stream_sec)
            st_results.append(res)
            print("  %-18s %s  %s" % (res["id"], "OK " if res["ok"] else "FAIL", res["detail"]))

        print("-- P34 位表 --")
        p34_results = run_p34_cases(dev, args.stream_sec)
        for pr in p34_results:
            print("  %-12s %-14s 回读=%-10s 实测=%-18s %s"
                  % (pr["id"], pr["desc"], pr["cfg"], pr["observed"], "OK" if pr["ok"] else "FAIL"))

        reset_ok = do_reset(dev, args.reset_wait) if r + 1 < args.rounds else False
        rounds.append(dict(at=at_results, stream=st_results, p34=p34_results, reset=reset_ok))
        # 每轮落盘：100 轮长跑中途崩溃也不会丢已完成的记录
        write_report(out, rounds, started)

        ok_cnt = sum(1 for x in at_results if x["ok"]) \
            + sum(1 for x in st_results if x["ok"]) \
            + sum(1 for x in p34_results if x["ok"])
        all_cnt = len(at_results) + len(st_results) + len(p34_results)
        if ok_cnt * 2 < all_cnt:
            bad_rounds += 1
            if bad_rounds >= args.max_fail_rounds:
                print("\n连续 %d 轮通过率 < 50%%，停止" % bad_rounds)
                break
        else:
            bad_rounds = 0

    path = write_report(out, rounds, started)
    print("\n报告已生成:", path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
