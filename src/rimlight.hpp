// リムライト本体: 「画面から見た法線の向き → 色」の表を作る
#pragma once
#include <stdint.h>

// 表の 1 辺。横が法線の x (左 -1 ～ 右 +1)、縦が法線の y (下 -1 ～ 上 +1)
constexpr int kTableBits = 7, kTableSize = 1 << kTableBits;
using ShadeTable = uint16_t[kTableSize * kTableSize];

// 法線の成分 (Q14, -1 ～ +1) → 表の座標 (Q8)。端のマスの中心を ±1 に合わせる
constexpr int kNormalOne = 1 << 14;
inline int tableCoordinate(int n) { return kTableSize * 128 + ((n * (kTableSize - 1)) >> 7); }

enum RimType : uint32_t { kFullEdge, kBacklight, kRimTypeCount };
constexpr int kRimColorCount = 5, kMaxPower = 8;
extern const char* const rimColorNames[kRimColorCount];
extern const uint16_t rimColors[kRimColorCount];

struct RimSettings {
    uint32_t type;
    uint32_t rimOnly;  // 1: リムの成分だけを表示する
    uint32_t power;    // 大きいほど光が細い
    uint32_t color;
    uint32_t angle;    // 逆光の来る方向 (0: 右, 0x4000: 上)
};

extern ShadeTable plainTable;  // 環境光 + 拡散光だけ
extern ShadeTable rimTable;    // それにリムライトを足したもの

void initRimLight();
void updateRimTable(const RimSettings& settings);  // 設定が変わったときだけ呼ぶ
