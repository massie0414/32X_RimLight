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

// 単色のモデル用: 法線の座標 → 色
extern ShadeTable plainTable;  // 環境光 + 拡散光だけ
extern ShadeTable rimTable;    // それにリムライトを足したもの

// テクスチャ付きのモデル用。物体の色がピクセルごとに違うので、表を 2 段にする
//   1. 法線の座標 → 光の番号 (拡散光 8 段階 x リム 16 段階)
//   2. 光の番号 + テクスチャの色番号 → 色
// SDRAM を節約するため、単色用と同じ場所を使う (一度に描くモデルは 1 つ)
constexpr int kTexelBits = 7, kRimLevelBits = 4, kLightLevelBits = 3;
inline ShadeTable& lightTable = plainTable;     // 光の番号 << kTexelBits
inline ShadeTable& texturedTable = rimTable;    // [拡散光][リム][テクスチャの色]
extern uint16_t texturedPlain[1 << (kLightLevelBits + kTexelBits)];     // [拡散光][テクスチャの色] リムなし

void initRimLight();
// モデルか設定が変わったときに呼ぶ。colors: テクスチャの 128 色 (単色なら nullptr)
void updateRimTable(const RimSettings& settings, const uint16_t* colors);
