// リムライトの計算
//
//   rim = (1 - N・V) ^ power                N: 法線  V: 面からカメラへの向き
//   色  = 物体の色 x (環境光 + 拡散光) + リムライトの色 x rim
//
// カメラを向いた面は N・V = 1 で rim = 0、輪郭は N・V = 0 で rim = 1 になる。
//
// V を (0, 0, 1) とみなせるように法線を回しておくと (raster.cpp の transformVertices)、見えている面の色は
// 法線の x, y だけで決まる。そこで、すべての向きの色を先に計算して表にする。描画は表を引くだけなので、
// べき乗や内積を含むライティングをピクセル単位で行える。
#include "rimlight.hpp"

#include "dual.hpp"
#include "fixed.hpp"
#include "hardware.hpp"

ShadeTable plainTable, rimTable;
uint16_t texturedPlain[1 << (kLightLevelBits + kTexelBits)];

const char* const rimColorNames[kRimColorCount] = {"BLUE", "GOLD", "RED", "GREEN", "WHITE"};
constexpr uint16_t colorValues[kRimColorCount] = {rgb555(9, 21, 31), rgb555(31, 22, 7), rgb555(31, 7, 6),
                                                  rgb555(9, 31, 12), rgb555(29, 29, 31)};
const uint16_t rimColors[kRimColorCount] = {colorValues[0], colorValues[1], colorValues[2], colorValues[3],
                                            colorValues[4]};

namespace {
constexpr int kAmbient = 48, kDiffuse = 200;             // 256 = 1.0
constexpr int kBaseRed = 11, kBaseGreen = 11, kBaseBlue = 14;  // 単色のモデルの色
constexpr int kTextureAmbient = 56, kTextureDiffuse = 124;  // 暗めにして、リムライトを引き立てる

uint8_t facing[kTableSize * kTableSize];  // 表の各マスの N・V (255 = 1.0)
uint16_t rimByFacing[256];                // N・V → rim (256 = 1.0)
RimSettings current;
const uint16_t* textureColors;

int squareRoot(uint32_t v) {
    uint32_t root = 0;
    for (uint32_t bit = 1u << 30; bit; bit >>= 2) {
        if (v >= root + bit) {
            v -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
    }
    return static_cast<int>(root);
}

// 表の座標 → 法線の成分 (127 = 1.0)
constexpr int normalAt(int i) { return 2 * i - (kTableSize - 1); }
constexpr int kOne = kTableSize - 1;

int saturate(int v) { return v < 0 ? 0 : v > 256 ? 256 : v; }

// 表の各マスの N・V。平方根が重いので、起動時に 1 回だけ計算する
void buildFacingRows(int cpu) {
    for (int row = cpu; row < kTableSize; row += 2)
        for (int column = 0; column < kTableSize; ++column) {
            const int x = normalAt(column), y = normalAt(row);
            const int zz = kOne * kOne - x * x - y * y;
            const int z = zz > 0 ? squareRoot(static_cast<uint32_t>(zz) << 8) : 0;  // 127 x 16 = 1.0
            facing[row * kTableSize + column] = static_cast<uint8_t>(z * 255 / (kOne * 16));
        }
}

// 拡散光 (256 = 1.0)。主光源は左上の手前: (-0.56, 0.56, 手前 0.61)
inline int diffuseAt(int x, int y, int facingValue) {
    return saturate((143 * (y - x) >> 7) + (156 * facingValue >> 8));
}

void buildPlainRows(int cpu) {
    for (int row = cpu; row < kTableSize; row += 2)
        for (int column = 0; column < kTableSize; ++column) {
            const int i = row * kTableSize + column;
            const int light = kAmbient + (diffuseAt(normalAt(column), normalAt(row), facing[i]) * kDiffuse >> 8);
            plainTable[i] = rgb555(kBaseRed * light >> 8, kBaseGreen * light >> 8, kBaseBlue * light >> 8);
        }
}

inline int addClamped(int base, int light) { return base + light > 31 ? 31 : base + light; }

inline uint16_t addRim(int base, int color, int rim) {
    return rgb555(addClamped(base & 31, (color & 31) * rim >> 8), addClamped(base >> 5 & 31, (color >> 5 & 31) * rim >> 8),
                  addClamped(base >> 10, (color >> 10) * rim >> 8));
}

// 法線の表を 1 行おきに計算する。textured なら光の番号、そうでなければ色を書く
template <bool textured>
void buildRimRows(int cpu) {
    const int color = rimColors[current.color];
    const bool backlight = current.type == kBacklight;
    const uint16_t angle = static_cast<uint16_t>(current.angle);
    const int lightX = cosine(angle) >> 8, lightY = sine(angle) >> 8;  // 256 = 1.0

    for (int row = cpu; row < kTableSize; row += 2) {
        const int start = row * kTableSize;
        int side = normalAt(0) * lightX + normalAt(row) * lightY;
        for (int column = 0; column < kTableSize; ++column, side += 2 * lightX) {
            const int i = start + column;
            int rim = rimByFacing[facing[i]];
            // 逆光: 光源は物体の奥にあるので、光の来る側の、奥へ回り込む面だけが光る。
            // 光源の向き (cos, sin, 奥へ 0.5) との内積を 1.5 倍して掛ける
            if (backlight && rim) rim = rim * saturate(((side >> 7) - (facing[i] >> 1)) * 3 >> 1) >> 8;
            if constexpr (textured) {
                rim = saturate(rim * 3 >> 1);  // 細かい絵に埋もれないように強める
                const int light = (diffuseAt(normalAt(column), normalAt(row), facing[i]) * 7 + 128) >> 8;
                lightTable[i] = static_cast<uint16_t>((light << kRimLevelBits | (rim * 15 + 128) >> 8) << kTexelBits);
            } else {
                const int base = current.rimOnly ? 0 : plainTable[i];
                rimTable[i] = rim ? addRim(base, color, rim) : static_cast<uint16_t>(base);
            }
        }
    }
}

// 光の番号とテクスチャの色の、すべての組み合わせを計算する
void buildTexturedColors(int cpu) {
    constexpr int kTexels = 1 << kTexelBits, kRims = 1 << kRimLevelBits;
    const int rimColor = rimColors[current.color];
    for (int light = cpu; light < 1 << kLightLevelBits; light += 2) {
        const int level = kTextureAmbient + light * kTextureDiffuse / 7;
        for (int texel = 0; texel < kTexels; ++texel) {
            const int c = textureColors[texel];
            const uint16_t lit = rgb555((c & 31) * level >> 8, (c >> 5 & 31) * level >> 8, (c >> 10) * level >> 8);
            texturedPlain[light * kTexels + texel] = lit;
            uint16_t* out = &texturedTable[light * kRims * kTexels + texel];
            for (int rim = 0; rim < kRims; ++rim, out += kTexels) *out = addRim(current.rimOnly ? 0 : lit, rimColor, rim * 256 / 15);
        }
    }
}
}  // namespace

void initRimLight() { runOnBoth(buildFacingRows); }

void updateRimTable(const RimSettings& settings, const uint16_t* colors) {
    static bool started;
    const bool modelChanged = !started || colors != textureColors;
    const bool colorChanged = modelChanged || settings.color != current.color || settings.rimOnly != current.rimOnly;
    started = true;
    textureColors = colors;
    current = settings;
    for (int i = 0; i < 256; ++i) {
        const int edge = (255 - i) * 257;  // 1 - N・V (65536 = 1.0)
        uint32_t rim = 65535;
        for (uint32_t n = 0; n < settings.power; ++n) rim = rim * static_cast<uint32_t>(edge) >> 16;
        rimByFacing[i] = static_cast<uint16_t>((rim + 128) >> 8);
    }
    if (colors) {
        runOnBoth(buildRimRows<true>);
        if (colorChanged) runOnBoth(buildTexturedColors);
    } else {
        if (modelChanged) runOnBoth(buildPlainRows);
        runOnBoth(buildRimRows<false>);
    }
}
