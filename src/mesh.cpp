// モデルの形。すべてコンパイラーが計算し、ROM には整数の頂点だけが入る
#include "mesh.hpp"

namespace {
constexpr double kPi = 3.14159265358979323846;

constexpr double sin(double x) {
    while (x > kPi) x -= 2 * kPi;
    while (x < -kPi) x += 2 * kPi;
    double term = x, sum = x;
    for (int n = 1; n < 14; ++n) {
        term *= -x * x / ((2 * n) * (2 * n + 1));
        sum += term;
    }
    return sum;
}
constexpr double cos(double x) { return sin(x + kPi / 2); }
constexpr double sqrt(double v) {
    double r = v > 1 ? v : 1;
    for (int i = 0; i < 40; ++i) r = (r + v / r) / 2;
    return r;
}

struct V3 { double x, y, z; };
constexpr V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
constexpr V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
constexpr V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
constexpr double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
constexpr V3 normalize(V3 a) { return a * (1 / sqrt(dot(a, a))); }

constexpr int16_t q14(double v) { return static_cast<int16_t>(v * 16384 + (v < 0 ? -0.5 : 0.5)); }

template <int V, int Q>
struct MeshData {
    Vertex vertices[V] = {};
    Quad quads[Q] = {};
    int vertexCount = 0, quadCount = 0;

    constexpr void vertex(V3 p, V3 n) {
        vertices[vertexCount++] = {q14(p.x), q14(p.y), q14(p.z), q14(n.x), q14(n.y), q14(n.z)};
    }
    constexpr V3 position(int i) const {
        return {double(vertices[i].x), double(vertices[i].y), double(vertices[i].z)};
    }
    constexpr V3 normal(int i) const {
        return {double(vertices[i].nx), double(vertices[i].ny), double(vertices[i].nz)};
    }
    // 法線の向きに合わせて、頂点の並び順をそろえる
    constexpr void quad(int a, int b, int c, int d) {
        const V3 face = cross(position(c) - position(a), position(d) - position(b));
        const bool flip = dot(face, normal(a) + normal(b) + normal(c) + normal(d)) < 0;
        quads[quadCount++] = {{static_cast<uint16_t>(a), static_cast<uint16_t>(flip ? d : b),
                               static_cast<uint16_t>(c), static_cast<uint16_t>(flip ? b : d)}};
    }
};

// 輪になった管。knot が true なら三葉結び目、false ならトーラス
template <int Around, int Tube>
constexpr auto makeTube(bool knot) {
    MeshData<Around * Tube, Around * Tube> m;
    const double major = knot ? 2.0 : 0.68, minor = 0.85, radius = knot ? 0.60 : 0.32;
    const double scale = knot ? 1 / (2.0 + 0.85 + 0.60) : 1.0;
    for (int i = 0; i < Around; ++i) {
        const double t = 2 * kPi * i / Around;
        V3 center, tangent;
        if (knot) {
            // トーラスの表面を、軸のまわりに 2 周する間に管のまわりを 3 周する曲線
            const double ring = major + minor * cos(3 * t);
            center = {ring * cos(2 * t), ring * sin(2 * t), minor * sin(3 * t)};
            const double shrink = -3 * minor * sin(3 * t);
            tangent = normalize({shrink * cos(2 * t) - 2 * ring * sin(2 * t),
                                 shrink * sin(2 * t) + 2 * ring * cos(2 * t), 3 * minor * cos(3 * t)});
        } else {
            center = {major * cos(t), major * sin(t), 0};
            tangent = {-sin(t), cos(t), 0};
        }
        // 断面の基準の向き。z 軸から決めると管がねじれず、四角形の形が整う
        const V3 up = normalize(V3{0, 0, 1} - tangent * tangent.z), side = cross(tangent, up);
        for (int j = 0; j < Tube; ++j) {
            const double a = 2 * kPi * j / Tube;
            const V3 n = side * cos(a) + up * sin(a);
            m.vertex((center + n * radius) * scale, n);
        }
    }
    for (int i = 0; i < Around; ++i)
        for (int j = 0; j < Tube; ++j) {
            const int i1 = (i + 1) % Around * Tube, j1 = (j + 1) % Tube;
            m.quad(i * Tube + j, i1 + j, i1 + j1, i * Tube + j1);
        }
    return m;
}

// 断面を y 軸のまわりに回した、チェスのポーン
struct PawnBuilder {
    static constexpr int kSides = 20, kRings = 2 + 5 + 7 + 5 + 9;
    MeshData<kSides * kRings, kSides * (kRings - 5)> m;

    // 断面の 1 点。first なら前の輪とはつながない (法線を分けて角を立てる)
    constexpr void ring(double r, double y, double nr, double ny, bool first) {
        constexpr double scale = 0.92;
        const V3 n = normalize({nr, ny, 0});
        const int start = m.vertexCount;
        for (int i = 0; i < kSides; ++i) {
            const double a = 2 * kPi * i / kSides;
            m.vertex(V3{r * cos(a), y, r * sin(a)} * scale, {n.x * cos(a), n.y, n.x * sin(a)});
        }
        if (first) return;
        for (int i = 0; i < kSides; ++i) {
            const int next = (i + 1) % kSides;
            m.quad(start - kSides + i, start - kSides + next, start + next, start + i);
        }
    }
    constexpr void ellipse(double r, double y, double rx, double ry, double from, double to, int steps) {
        for (int i = 0; i <= steps; ++i) {
            const double a = (from + (to - from) * i / steps) * kPi / 180;
            ring(r + rx * cos(a), y + ry * sin(a), cos(a) / rx, sin(a) / ry, i == 0);
        }
    }
    constexpr PawnBuilder() {
        ring(0.02, -1, 0, -1, true);  // 底
        ring(0.46, -1, 0, -1, false);
        ellipse(0.46, -0.9, 0.1, 0.1, -90, 90, 4);  // 台座
        for (int i = 0; i <= 6; ++i) {              // 胴
            const double s = 1 - i / 6.0;
            ring(0.17 + 0.29 * s * s, -0.8 + 1.02 * i / 6, 1.02, 0.58 * s, i == 0);
        }
        ellipse(0.17, 0.29, 0.13, 0.07, -90, 90, 4);     // 襟
        ellipse(0, 0.631, 0.32, 0.32, -57.9, 88, 8);  // 頭
    }
};

CARTRIDGE constexpr auto knot = makeTube<72, 10>(true);
CARTRIDGE constexpr auto torus = makeTube<32, 14>(false);
CARTRIDGE constexpr PawnBuilder pawn;

template <class M>
constexpr Mesh describe(const char* name, const M& m) {
    static_assert(sizeof(m.vertices) / sizeof(Vertex) <= kMaxVertices && sizeof(m.quads) / sizeof(Quad) <= kMaxQuads);
    return {name, m.vertices, m.quads, m.vertexCount, m.quadCount, 1, 0, nullptr};
}
}  // namespace

constinit const Mesh knotMesh = describe("KNOT", knot), pawnMesh = describe("PAWN", pawn.m),
                     torusMesh = describe("TORUS", torus);
extern const Mesh heroMesh;  // hero_data.cpp
constinit const Mesh* const meshes[kMeshCount] = {&heroMesh, &knotMesh, &pawnMesh, &torusMesh};
