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

const char* const rimColorNames[kRimColorCount] = {"BLUE", "GOLD", "RED", "GREEN", "WHITE"};
constexpr uint16_t colorValues[kRimColorCount] = {rgb555(9, 21, 31), rgb555(31, 22, 7), rgb555(31, 7, 6),
                                                  rgb555(9, 31, 12), rgb555(29, 29, 31)};
const uint16_t rimColors[kRimColorCount] = {colorValues[0], colorValues[1], colorValues[2], colorValues[3],
                                            colorValues[4]};

namespace {
constexpr int kAmbient = 48, kDiffuse = 200;             // 256 = 1.0
constexpr int kBaseRed = 11, kBaseGreen = 11, kBaseBlue = 14;  // 物体の色

uint8_t facing[kTableSize * kTableSize];  // 表の各マスの N・V (255 = 1.0)
uint16_t rimByFacing[256];                // N・V → rim (256 = 1.0)
RimSettings current;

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

void buildPlainRows(int cpu) {
    for (int row = cpu; row < kTableSize; row += 2)
        for (int column = 0; column < kTableSize; ++column) {
            const int x = normalAt(column), y = normalAt(row);
            const int zz = kOne * kOne - x * x - y * y;
            const int z = zz > 0 ? squareRoot(static_cast<uint32_t>(zz) << 8) : 0;  // 127 x 16 = 1.0
            const int i = row * kTableSize + column;
            facing[i] = static_cast<uint8_t>(z * 255 / (kOne * 16));
            // 主光源は左上の手前: (-0.56, 0.56, 手前 0.61)
            const int diffuse = saturate((-143 * x + 143 * y + 156 * (z >> 4)) / kOne);
            const int light = kAmbient + (diffuse * kDiffuse >> 8);
            plainTable[i] = rgb555(kBaseRed * light >> 8, kBaseGreen * light >> 8, kBaseBlue * light >> 8);
        }
}

inline int addClamped(int base, int light) { return base + light > 31 ? 31 : base + light; }

void buildRimRows(int cpu) {
    const int color = rimColors[current.color];
    const int red = color & 31, green = color >> 5 & 31, blue = color >> 10;
    const bool backlight = current.type == kBacklight;
    const uint16_t angle = static_cast<uint16_t>(current.angle);
    const int lightX = cosine(angle) >> 8, lightY = sine(angle) >> 8;  // 256 = 1.0

    for (int row = cpu; row < kTableSize; row += 2) {
        const int start = row * kTableSize;
        int side = normalAt(0) * lightX + normalAt(row) * lightY;
        for (int i = start; i < start + kTableSize; ++i, side += 2 * lightX) {
            int rim = rimByFacing[facing[i]];
            // 逆光: 光源は物体の奥にあるので、光の来る側の、奥へ回り込む面だけが光る。
            // 光源の向き (cos, sin, 奥へ 0.5) との内積を 1.5 倍して掛ける
            if (backlight && rim) rim = rim * saturate(((side >> 7) - (facing[i] >> 1)) * 3 >> 1) >> 8;
            const int base = current.rimOnly ? 0 : plainTable[i];
            rimTable[i] = !rim ? static_cast<uint16_t>(base)
                               : rgb555(addClamped(base & 31, red * rim >> 8),
                                        addClamped(base >> 5 & 31, green * rim >> 8),
                                        addClamped(base >> 10, blue * rim >> 8));
        }
    }
}
}  // namespace

void initRimLight() { runOnBoth(buildPlainRows); }

void updateRimTable(const RimSettings& settings) {
    current = settings;
    for (int i = 0; i < 256; ++i) {
        const int edge = (255 - i) * 257;  // 1 - N・V (65536 = 1.0)
        uint32_t rim = 65535;
        for (uint32_t n = 0; n < settings.power; ++n) rim = rim * static_cast<uint32_t>(edge) >> 16;
        rimByFacing[i] = static_cast<uint16_t>((rim + 128) >> 8);
    }
    runOnBoth(buildRimRows);
}
