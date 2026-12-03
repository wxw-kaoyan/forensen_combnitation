# 680D Pro 指令自检报告

- 开始时间：2026-11-30 21:03:54
- 生成时间：2026-11-30 21:04:43
- 轮次数：1

## 第 1 轮

- AT 指令：**55/55 通过**
- 数据流：**7/7 通过**
- P34 位表：**16/16 通过**
- 复位：未执行

### AT 指令

| # | 用例 | 发送 | 应答（截断） | 耗时(ms) | 结果 |
|---|---|---|---|---|---|
| 1 | CONFIG | `AT+CONFIG` | VERSION=300071 / OUT_RATE=100.00 / BAUD=460800 / BAUD_485=460800 / IMU_AXIS_CONFIG=1.00 / RTK_ANGLE=0.000 … | 636 | ✅ |
| 2 | VERSION | `AT+VERSION` | +VERSION / VERSION=300071 / IMU_VERSION=64260001 / 982_VERSION=R4.10Build25164 / OK | 165 | ✅ |
| 3 | LWIPNET_IP | `AT+LWIPNET_IP` | IP=192.168.1.123,MASK=255.255.255.0,GW=192.168.1.1,LINK=0 | 613 | ✅ |
| 4 | GET_NET | `AT+GET_NET` | IP=192.168.1.123 / MASK=255.255.255.0 / GW=192.168.1.1 / DNS=192.168.1.1 / NTP_EN=0 / NTP_HOST=caster.example.com … | 621 | ✅ |
| 5 | GET_STREAM_OUT | `AT+GET_STREAM_OUT` | +GET_STREAM_OUT / p[34]=1 / 232:NMEA / 485:NONE / NET6000:NONE / NET6100:NONE … | 171 | ✅ |
| 6 | GET_PARAM | `AT+GET_PARAM=34` | p[34]=1.000000 /  / OK | 162 | ✅ |
| 7 | GET_OBD_TYPE | `AT+GET_OBD_TYPE` | CAN_OBD_TYPE=50.000 | 616 | ✅ |
| 8 | IP_SET | `AT+IP=192.168.1.123` |  / OK / IP=192.168.1.123 | 154 | ✅ |
| 9 | MASK_SET | `AT+MASK=255.255.255.0` |  / OK / MASK=255.255.255.0 | 161 | ✅ |
| 10 | GW_SET | `AT+GW=192.168.1.1` |  / OK / GW=192.168.1.1 | 159 | ✅ |
| 11 | DNS_SET | `AT+DNS=192.168.1.1` |  / OK / DNS=192.168.1.1 | 161 | ✅ |
| 12 | NTP_EN | `AT+NTP_EN=0` |  / OK / NTP_EN=0 | 161 | ✅ |
| 13 | NTP_HOST | `AT+NTP_HOST=caster.example.com` |  / OK / NTP_HOST=caster.example.com | 159 | ✅ |
| 14 | NTP_PORT | `AT+NTP_PORT=2101` |  / OK / NTP_PORT=2101 | 157 | ✅ |
| 15 | NTP_MNT | `AT+NTP_MNT=MOUNT` |  / OK / NTP_MNT=MOUNT | 162 | ✅ |
| 16 | NTP_USER | `AT+NTP_USER=user` |  / OK / NTP_USER=user | 160 | ✅ |
| 17 | NTP_PASS | `AT+NTP_PASS=pass` |  / OK / NTP_PASS=pass | 160 | ✅ |
| 18 | OUTRATE | `AT+OUTRATE=100` |  / OK | 7 | ✅ |
| 19 | SETNO | `AT+SETNO` |  / OK | 10 | ✅ |
| 20 | CAN_BAUD | `AT+CAN_BAUD=500` | CAN_BAUD=500 | 618 | ✅ |
| 21 | CANFD_BAUD | `AT+CANFD_BAUD=2000` | CANFD_BAUD=2000 | 609 | ✅ |
| 22 | CAN_MODE | `AT+CAN_MODE=0` |  / OK | 4 | ✅ |
| 23 | CAN_TERM | `AT+CAN_TERM=0` | CAN_TERM=0 | 616 | ✅ |
| 24 | CAN_GGA | `AT+CAN_GGA=0` | CAN_GGA=0 | 609 | ✅ |
| 25 | CAN_TX_DIS | `AT+CAN_TX_DIS=0` | CAN_TX_DIS=0 | 611 | ✅ |
| 26 | SET_OBD_TYPE | `AT+SET_OBD_TYPE=50` |  / OK / CAN_OBD_TYPE=50.000 | 156 | ✅ |
| 27 | PARAM | `AT+PARAM=34,33` | p[34]=33.000000 | 615 | ✅ |
| 28 | IMU_AXIS_CONFIG | `AT+IMU_AXIS_CONFIG=1` |  / OK | 3 | ✅ |
| 29 | BAUD | `AT+BAUD=460800` | BAUD=460800.000 | 617 | ✅ |
| 30 | BAUD_485 | `AT+BAUD_485=460800` | BAUD_485=460800.000 | 609 | ✅ |
| 31 | SAVE | `AT+SAVE` |  / OK | 10 | ✅（2 次） |
| 32 | CLUB_VECTOR | `AT+CLUB_VECTOR=1.4,-0.42,-1.82` | GPS_POS_X=1.400,GPS_POS_Y=-0.420,GPS_POS_Z=-1.820 | 620 | ✅ |
| 33 | OD_VECTOR | `AT+OD_VECTOR=-0.4,-0.2,0.28` | ODO_POS_X=-0.400,ODO_POS_Y=-0.200,ODO_POS_Z=0.280 | 623 | ✅ |
| 34 | PROJ_VECTOR | `AT+PROJ_VECTOR=1.4,-0.42,-1.82` | PROJ_POS_X=1.400,PROJ_POS_Y=-0.420,PROJ_POS_Z=-1.820 | 615 | ✅ |
| 35 | RTK_ANGLE | `AT+RTK_ANGLE=0` | ANGLE=0.000 | 609 | ✅ |
| 36 | ALIGN_VEL | `AT+ALIGN_VEL=1.0` |  / OK | 6 | ✅ |
| 37 | WHEEL_BASE | `AT+WHEEL_BASE=2.5` | WHEEL_BASE=2.500 | 616 | ✅ |
| 38 | LEVER_ARM_ENABLE | `AT+LEVER_ARM_ENABLE` |  / OK | 3 | ✅ |
| 39 | LPCF | `AT+LPCF=0` |  / OK | 10 | ✅ |
| 40 | USE_GNSS_HEADING | `AT+USE_GNSS_HEADING=1` |  / OK | 10 | ✅ |
| 41 | POS_SMOOTH | `AT+POS_SMOOTH=1` |  / OK | 11 | ✅ |
| 42 | LOW_SPEED_MODE | `AT+LOW_SPEED_MODE=1` |  / OK | 11 | ✅ |
| 43 | GNSS_ROBUST | `AT+GNSS_ROBUST=1,0.5` |  / OK | 10 | ✅ |
| 44 | USE_NHC | `AT+USE_NHC=1` |  / OK | 10 | ✅ |
| 45 | GHC_R | `AT+GHC_R=0.1,1.0` |  / OK | 10 | ✅ |
| 46 | GPOS_R | `AT+GPOS_R=0.1,0.2,2.0,4.0` |  / OK | 10 | ✅ |
| 47 | GVEL_R | `AT+GVEL_R=0.05,1.0` |  / OK | 10 | ✅ |
| 48 | ZUPT_R | `AT+ZUPT_R=0.01,0.1` |  / OK | 11 | ✅ |
| 49 | NHC_R | `AT+NHC_R=0.1,0.05,1.0,0.5` |  / OK | 10 | ✅ |
| 50 | ODO_R | `AT+ODO_R=0.05,0.5` |  / OK | 10 | ✅ |
| 51 | ZARU_R | `AT+ZARU_R=0.01,0.02` |  / OK | 11 | ✅ |
| 52 | POSTPRO_MODE | `AT+POSTPRO_MODE=0` |  / OK | 10 | ✅ |
| 53 | RESET | `AT+RESET` |  / OK | 11 | ✅ |
| 54 | START_INIT | `AT+START_INIT` |  / OK | 10 | ✅ |
| 55 | EST_GNSS_ANGLE | `AT+EST_GNSS_ANGLE` |  / OK | 10 | ✅ |

### 数据流

| # | 用例 | 设置指令 | 实测 | 耗时(ms) | 结果 |
|---|---|---|---|---|---|
| 1 | STREAM_NAV | `AT+SETNAV` | 帧 101，CRC 错 0，实测 101 Hz，帧长 0x005E | 1010 | ✅ |
| 2 | STREAM_NAV_APPEND | `AT+SETNAV_APPEND` | 帧 101，CRC 错 0，实测 101 Hz，帧长 0x008D | 1009 | ✅ |
| 3 | STREAM_DEBUG | `AT+SETDEBUG` | 帧 245，CRC 错 0，实测 245 Hz | 1009 | ✅ |
| 4 | STREAM_GGA | `AT+GPGGA=1` | GGA 语句 1 条，实测 1.0 Hz | 1011 | ✅ |
| 5 | STREAM_RMC | `AT+GPRMC=1` | RMC 语句 1 条，实测 1.0 Hz | 1011 | ✅ |
| 6 | STREAM_VTG | `AT+GPVTG=1` | VTG 语句 1 条，实测 1.0 Hz | 1014 | ✅ |
| 7 | STREAM_HDT | `AT+GPHDT=1` | HDT 语句 1 条，实测 1.0 Hz | 1012 | ✅ |

### P34 数据流位表

| # | p[34] | 端口/类型 | GET_STREAM_OUT 回读 | 232 实测 | 结果 |
|---|---|---|---|---|---|
| 1 | 1 | 232 NMEA | NMEA | NMEA 3 条 | ✅ |
| 2 | 2 | 232 HEX | HEX | AA55 帧 244 | ✅ |
| 3 | 4 | 232 NAV | NAV | 0x0166 102 帧 | ✅ |
| 4 | 8 | 232 NAV_APPEND | NAV_APPEND | 0x0167 101 帧 | ✅ |
| 5 | 16 | 485 NMEA | NMEA | （该端口未接，仅校验配置） | ✅ |
| 6 | 32 | 485 HEX | HEX | （该端口未接，仅校验配置） | ✅ |
| 7 | 64 | 485 NAV | NAV | （该端口未接，仅校验配置） | ✅ |
| 8 | 128 | 485 NAV_APPEND | NAV_APPEND | （该端口未接，仅校验配置） | ✅ |
| 9 | 256 | NET6000 NMEA | NMEA | （该端口未接，仅校验配置） | ✅ |
| 10 | 512 | NET6000 HEX | HEX | （该端口未接，仅校验配置） | ✅ |
| 11 | 1024 | NET6000 NAV | NAV | （该端口未接，仅校验配置） | ✅ |
| 12 | 2048 | NET6000 NAV_APPEND | NAV_APPEND | （该端口未接，仅校验配置） | ✅ |
| 13 | 4096 | NET6100 NMEA | NMEA | （该端口未接，仅校验配置） | ✅ |
| 14 | 8192 | NET6100 HEX | HEX | （该端口未接，仅校验配置） | ✅ |
| 15 | 16384 | NET6100 NAV | NAV | （该端口未接，仅校验配置） | ✅ |
| 16 | 32768 | NET6100 NAV_APPEND | NAV_APPEND | （该端口未接，仅校验配置） | ✅ |
