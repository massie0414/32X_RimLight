// 頂点ごとに法線を持つモデル (半径 1 の球に収まる大きさ)
#pragma once
#include <stdint.h>

struct Vertex {
    int16_t x, y, z;     // 位置 (Q14)。x 右, y 上, z 奥
    int16_t nx, ny, nz;  // 法線 (Q14)
};
struct Quad { uint16_t v[4]; };  // 表から見て時計回り

struct Mesh {
    const char* name;
    const Vertex* vertices;
    const Quad* quads;
    int vertexCount, quadCount;
};

constexpr int kMeshCount = 3;
constexpr int kMaxVertices = 800, kMaxQuads = 800;
extern const Mesh meshes[kMeshCount];
