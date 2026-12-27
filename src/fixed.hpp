// 固定小数点 (Q16.16) とベクトル。SH-2 には FPU がないため、すべて整数で計算する
#pragma once
#include <stdint.h>

using fx = int32_t;

// 定数専用。必ずコンパイル時に計算され、実行時に浮動小数点は残らない
consteval fx FX(double v) { return static_cast<fx>(v * 65536.0 + (v < 0 ? -0.5 : 0.5)); }

// DMULS.L (32x32 -> 64 ビット) の中央 32 ビット
inline fx mul(fx a, fx b) { return static_cast<fx>((static_cast<int64_t>(a) * b) >> 16); }

// a / b。SH-2 内蔵除算器 DIVU の 64/32 ビット除算を使う (約 39 サイクル)
inline fx divide(fx a, fx b) {
    auto* divu = reinterpret_cast<volatile int32_t*>(0xffffff00);
    divu[0] = b;                                                     // DVSR
    divu[4] = a >> 16;                                               // DVDNTH
    divu[5] = static_cast<int32_t>(static_cast<uint32_t>(a) << 16);  // DVDNTL: 書き込みで開始
    return divu[5];                                                  // 完了まで自動で待たされる
}

struct Vec3 { fx x, y, z; };
inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(const Vec3& a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(const Vec3& a, fx s) { return {mul(a.x, s), mul(a.y, s), mul(a.z, s)}; }
inline fx dot(const Vec3& a, const Vec3& b) { return mul(a.x, b.x) + mul(a.y, b.y) + mul(a.z, b.z); }

// 角度は 65536 で 1 周。uint16_t の桁あふれがそのまま周期になる
fx sine(uint16_t angle);
inline fx cosine(uint16_t angle) { return sine(static_cast<uint16_t>(angle + 0x4000)); }
