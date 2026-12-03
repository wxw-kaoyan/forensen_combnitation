#ifndef BYTEORDER_H
#define BYTEORDER_H

#include <cstdint>
#include <cstring>

// ════════════════════════════════════════════════════════════════
//  byteorder.h — 定长字节序读取（无对齐要求，纯内联）
//  统一解析层各处重复实现的 u16/u32/i16/i32/f32/f64 读取。
//  小端用于 AA55 / 串口定长帧，大端用于联适 CAN 帧。
// ════════════════════════════════════════════════════════════════
namespace byteorder {

inline uint16_t u16le(const uint8_t *p)
{
    return static_cast<uint16_t>(p[0])
         | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t u32le(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

inline int16_t i16le(const uint8_t *p) { return static_cast<int16_t>(u16le(p)); }
inline int32_t i32le(const uint8_t *p) { return static_cast<int32_t>(u32le(p)); }

inline float f32le(const uint8_t *p)
{
    float v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline double f64le(const uint8_t *p)
{
    double v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline uint16_t u16be(const uint8_t *p)
{
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

inline uint32_t u32be(const uint8_t *p)
{
    return (static_cast<uint32_t>(p[0]) << 24)
         | (static_cast<uint32_t>(p[1]) << 16)
         | (static_cast<uint32_t>(p[2]) << 8)
         |  static_cast<uint32_t>(p[3]);
}

inline int16_t i16be(const uint8_t *p) { return static_cast<int16_t>(u16be(p)); }
inline int32_t i32be(const uint8_t *p) { return static_cast<int32_t>(u32be(p)); }

} // namespace byteorder

#endif // BYTEORDER_H
