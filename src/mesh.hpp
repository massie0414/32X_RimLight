// 頂点ごとに法線を持つモデル (半径 1 の球に収まる大きさ)
#pragma once
#include <stdint.h>

struct Vertex {
    int16_t x, y, z;     // 位置 (Q14)。x 右, y 上, z 奥
    int16_t nx, ny, nz;  // 法線 (Q14)
};
struct Quad { uint16_t v[4]; };  // 表から見て時計回り

// 面ごとの絵の位置と大きさ。頂点の順に 左上、左下、右下、右上 の角を割り当てる
struct TextureRect { uint8_t x; uint16_t y; uint8_t width, height; };
constexpr int kTextureWidth = 256, kTextureColors = 128;
struct Texture {
    const TextureRect* rects;
    const uint8_t* texels;   // 色番号。幅 kTextureWidth
    const uint16_t* colors;
};

struct Mesh {
    const char* name;
    const Vertex* vertices;  // 動くモデルでは、全頂点がコマの順に並ぶ
    const Quad* quads;
    int vertexCount, quadCount;
    int frameCount;          // 24 コマ/秒
    int liningCount;         // 先頭からこの数の面は、並べ替えで少し奥とみなす (マントの裏地)
    const Texture* texture;  // なければ単色
};

// SDRAM (256 KB) へコピーせず、カートリッジから直接読むデータ
#define CARTRIDGE __attribute__((section(".romdata")))

constexpr int kMeshCount = 4;
constexpr int kMaxVertices = 800, kMaxQuads = 800;
extern const Mesh* const meshes[kMeshCount];
