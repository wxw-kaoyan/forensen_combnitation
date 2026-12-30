# AHRS 流协议解析说明（AA55 帧）

本文说明 **AA55 二进制帧** 中的 AHRS 数据流：`0x0002`（AHRS 基本模式）、`0x0022`（AHRS 扩展模式）、`0x0023`（四元数模式）的帧结构、CRC 校验、字段解码与时间戳/丢帧处理。

- 字节序：**全部小端（Little-Endian）**
- 物理量：payload 中均为 IEEE-754 `float32` 直接输出，无需再乘缩放系数
- 典型频率：100 Hz（帧间隔约 10 ms）

---

## 1. 外层 AA55 帧格式

| 字节偏移 | 长度 | 字段 | 类型 | 说明 |
|---|---|---|---|---|
| 0 | 1 | 同步头 1 | u8 | 固定 `0xAA` |
| 1 | 1 | 同步头 2 | u8 | 固定 `0x55` |
| 2 | 2 | 帧 ID | u16 LE | `0x0002` / `0x0022` / `0x0023` |
| 4 | 2 | payload 长度 | u16 LE | 44 / 49 / 53 |
| 6 | N | payload | — | 见第 2 节 |
| 6+N | 4 | CRC32 | u32 LE | 覆盖 `[0 .. 6+N-1]`（含 AA55 头） |

三种 AHRS 帧的整帧长度：

| 帧 ID | 名称 | payload 长度 | 整帧长度 |
|---|---|---|---|
| `0x0002` | AHRS 基本模式 | 44 B | 54 B（6+44+4） |
| `0x0022` | AHRS 扩展模式 | 49 B | 59 B（6+49+4） |
| `0x0023` | 四元数模式 | 53 B | 63 B（6+53+4） |

### 1.1 CRC32 算法

- 多项式：`0xEDB88320`（反射形式，IEEE 802.3）
- 初值：`1`（**不是** `0xFFFFFFFF`）
- 最终异或：无（**不做** `^ 0xFFFFFFFF`）
- 计算范围：从 `AA 55` 开始到 payload 最后一字节，共 `6 + payloadLen` 字节
- 结果以 u32 LE 写入帧尾 4 字节

```python
def crc32_ota(data: bytes) -> int:
    crc = 1
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ (0xEDB88320 if (crc & 1) else 0)
    return crc & 0xFFFFFFFF
```

### 1.2 切帧与重同步

1. 在缓冲区中查找 `AA 55`；
2. 读取 `frameId`（偏移 2，u16 LE）与 `payloadLen`（偏移 4，u16 LE）；
3. 按帧 ID 匹配固定 payload 长度（`0x0002→44`、`0x0022→49`、`0x0023→53`），不匹配则视为假帧头，偏移 +1 继续找；
4. 数据不足整帧长度则等待后续字节；
5. 计算 CRC32 与帧尾比对，不符则偏移 +1 重新同步；
6. 通过后消费整帧。

补充：解析时应对 payload 长度设上限保护，避免数据中偶然出现的 `AA 55` 假帧头导致超大长度分配。

---

## 2. Payload 字段布局

### 2.1 `0x0002` AHRS 基本模式（payload 44 B）

| payload 偏移 | 长度 | 字段 | 类型 | 单位 | 说明 |
|---|---|---|---|---|---|
| 0 | 4 | timer | u32 | µs 或 ms | 时间戳，单位随固件版本不同 |
| 4 | 4 | pitch | f32 | deg | 俯仰角（注意在 roll 之前） |
| 8 | 4 | roll | f32 | deg | 横滚角 |
| 12 | 4 | yaw | f32 | deg | 航向角 |
| 16 | 4 | ax | f32 | g | 加计 X |
| 20 | 4 | ay | f32 | g | 加计 Y |
| 24 | 4 | az | f32 | g | 加计 Z |
| 28 | 4 | gx | f32 | deg/s | 陀螺 X |
| 32 | 4 | gy | f32 | deg/s | 陀螺 Y |
| 36 | 4 | gz | f32 | deg/s | 陀螺 Z |
| 40 | 4 | temp | f32 | °C | 温度 |

### 2.2 `0x0022` AHRS 扩展模式（payload 49 B）

前 44 B 与 `0x0002` 完全一致，尾部追加 5 B（**无对齐填充**）：

| payload 偏移 | 长度 | 字段 | 类型 | 说明 |
|---|---|---|---|---|
| 0..43 | 44 | 同 `0x0002` | — | timer / pitch / roll / yaw / ax..az / gx..gz / temp |
| 44 | 1 | flag | u8 | `0`=未扣除偏，`1`=已扣除偏 |
| 45 | 4 | status | u32 LE | 状态位 |

### 2.3 `0x0023` 四元数模式（payload 53 B）

| payload 偏移 | 长度 | 字段 | 类型 | 单位 | 说明 |
|---|---|---|---|---|---|
| 0 | 4 | timer | u32 | µs 或 ms | 时间戳，单位随固件版本不同 |
| 4 | 4 | qw | f32 | — | 四元数 w |
| 8 | 4 | qx | f32 | — | 四元数 x |
| 12 | 4 | qy | f32 | — | 四元数 y |
| 16 | 4 | qz | f32 | — | 四元数 z |
| 20 | 4 | ax | f32 | g | 加计 X |
| 24 | 4 | ay | f32 | g | 加计 Y |
| 28 | 4 | az | f32 | g | 加计 Z |
| 32 | 4 | gx | f32 | deg/s | 陀螺 X |
| 36 | 4 | gy | f32 | deg/s | 陀螺 Y |
| 40 | 4 | gz | f32 | deg/s | 陀螺 Z |
| 44 | 4 | temp | f32 | °C | 温度 |
| 48 | 1 | flag | u8 | — | `0`=未扣除偏，`1`=已扣除偏 |
| 49 | 4 | status | u32 LE | — | 状态位 |

### 2.4 timer 字段说明

`timer` 为 `uint32` 无符号计数，常见两种单位：

- 以 **µs** 为单位：100 Hz 时相邻帧差值约 `10000`；
- 以 **ms** 为单位：100 Hz 时相邻帧差值约 `10`。

解析/比较前应先确认设备固件的单位，不要写死换算。

---

## 3. 解析流程与参考代码

### 3.1 步骤

1. 按第 1 节完成 AA55 切帧与 CRC32 校验；
2. 根据 `frameId` 选择 `0x0002` / `0x0022` / `0x0023` 布局；
3. 按第 2 节偏移用小端读取 u32 / f32；
4. 需要丢帧统计时，对相邻帧 `timer` 做无符号差值分析（见第 4 节）。

### 3.2 Python 解析示例

```python
import struct

def crc32_ota(data: bytes) -> int:
    crc = 1
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ (0xEDB88320 if (crc & 1) else 0)
    return crc & 0xFFFFFFFF

def parse_ahrs_frame(buf: bytes, pos: int = 0):
    """解析一帧 AA55 AHRS 数据，返回 (dict, 整帧长度)"""
    assert buf[pos:pos + 2] == b"\xAA\x55"
    fid, plen = struct.unpack_from("<HH", buf, pos + 2)
    total = 6 + plen + 4
    if len(buf) - pos < total:
        return None, 0
    crc_rx, = struct.unpack_from("<I", buf, pos + 6 + plen)
    if crc_rx != crc32_ota(buf[pos:pos + 6 + plen]):
        return None, 1          # CRC 错，调用方 pos += 1 重同步
    p = buf[pos + 6: pos + 6 + plen]
    if fid == 0x0002 and plen == 44:
        v = struct.unpack("<Iffffffffff", p)
        return dict(id=fid, timer=v[0], pitch=v[1], roll=v[2], yaw=v[3],
                    ax=v[4], ay=v[5], az=v[6],
                    gx=v[7], gy=v[8], gz=v[9], temp=v[10]), total
    if fid == 0x0022 and plen == 49:
        v = struct.unpack("<IffffffffffBI", p)
        return dict(id=fid, timer=v[0], pitch=v[1], roll=v[2], yaw=v[3],
                    ax=v[4], ay=v[5], az=v[6],
                    gx=v[7], gy=v[8], gz=v[9], temp=v[10],
                    flag=v[11], status=v[12]), total
    if fid == 0x0023 and plen == 53:
        v = struct.unpack("<IffffffffffBI", p)
        return dict(id=fid, timer=v[0], qw=v[1], qx=v[2], qy=v[3], qz=v[4],
                    ax=v[5], ay=v[6], az=v[7],
                    gx=v[8], gy=v[9], gz=v[10], temp=v[11],
                    flag=v[12], status=v[13]), total
    return None, 1
```

---

## 4. 时间戳与丢帧判定

对相邻两帧的 `timer` 计算无符号差值 `diff = timer_now - timer_prev`（uint32 减法自动处理回绕）：

- `diff == 0`：重复时间戳；
- 设标称帧间隔为 `T`（100 Hz 时：µs 单位 `T = 10000`，ms 单位 `T = 10`）：
  - `diff > 1.5 × T` 且不超过重启阈值（如 60 s 对应计数）时，判定为丢帧：
    `missing = round(diff / T) - 1`
  - 超过重启阈值：视为设备重启或异常大间隔，不计入丢帧；
- 可同时统计 CRC 错误数、未同步丢弃字节数、最大/平均帧间隔与帧率。

注意：先确认 `timer` 的单位，再套用对应的 `T` 与阈值。

---

## 5. TASoftware 中的字段与导出约定

| 协议 | CSV 表头 |
|---|---|
| AHRS基本 | `Timer(ms),Pitch,Roll,Yaw,Ax(g),Ay(g),Az(g),Gx(dps),Gy(dps),Gz(dps),Temp(C)` |
| AHRS扩展 | `Timer(ms),Pitch,Roll,Yaw,Ax(g),Ay(g),Az(g),Gx(dps),Gy(dps),Gz(dps),Temp(C),Flag,Status` |
| 四元数 | `Timer(ms),Qw,Qx,Qy,Qz,Ax(g),Ay(g),Az(g),Gx,Gy,Gz,Temp(C),Flag,Status` |

输出精度约定：

- 姿态角 pitch/roll/yaw：6 位小数
- 加计 ax/ay/az：6 位小数
- 陀螺：基本/扩展 6 位小数，四元数 4 位小数
- 温度：2 位小数
- 四元数 qw/qx/qy/qz：8 位小数
- `Flag`：十进制；`Status`：十六进制 `0x...`

对应代码位置（项目内相对路径）：

| 内容 | 文件 |
|---|---|
| 结构体 `AhRsBasic` / `AhRsExtended` / `QuaternionData` | `modules/parse/parser/core/protocoldefs.h` |
| 帧 ID/长度映射、CRC32、切帧重同步 | `modules/parse/parser/core/frameparser.cpp` |
| payload 解析 `parseAhRsBasic` / `parseAhRsExtended` / `parseQuaternion` | `modules/parse/parser/core/frameparser.cpp` |
| 字段列表与 CSV 输出 | `modules/parse/parser/aa55/protocolregistry.cpp` |
| 时间戳映射 | `modules/parse/parser/parserbase.cpp` |

---

## 6. 注意事项

1. **pitch 在 roll 之前**（payload 偏移 4 是 pitch、8 是 roll），与常见“roll,pitch,yaw”顺序不同。
2. **`0x0022` 的 flag/status 紧接在 44 B 之后**，没有结构体对齐填充：flag 在偏移 44（1 B），status 在偏移 45（u32 LE）。
3. **CRC 初值为 1、无最终异或**，不要直接用 `zlib.crc32()`；CRC 覆盖范围包含 `AA 55` 帧头。
4. **timer 单位不固定**：可能是 µs（100 Hz 步长 10000）或 ms（步长 10），解析/比较前需确认固件。
5. **`0x0002` 不是 `0x0166`**：`0x0166`（94 B）是组合导航融合结果，字段完全不同，勿混用布局。
6. **AA A5 26 B 是另一套协议**：`AA A5` 帧头、int16 缩放、双校验和 `0D 0A` 结尾，不属于 AA55 封装。
7. 四元数模式不包含欧拉角；若需姿态角需自行由 qw/qx/qy/qz 转换。
