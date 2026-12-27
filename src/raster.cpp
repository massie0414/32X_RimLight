// 1 フレームの流れ (どの段階も 2 基の SH-2 で分担する)
//   1. transformVertices: 頂点を画面座標に、法線を色の表の座標に変換する
//   2. sortQuads:         裏向きの面を捨て、奥行きごとに分ける
//   3. drawRows:          前の絵を消し、奥の面から塗る。ピクセルごとに法線を補間して表を引く
#include "raster.hpp"

#include "dual.hpp"
#include "fixed.hpp"
#include "mesh.hpp"
#include "rimlight.hpp"

namespace {
constexpr int kCameraDistance = 4;                // モデルの半径を 1 として
constexpr int kFocal = 278;                       // 半径 1 の球が、画面で半径 72 ピクセルになる
constexpr int kBuckets = 257;
constexpr int kLiningBias = 16;  // 裏地をこれだけ奥の区分に入れ、折れ目で表地から突き抜けて見えるのを防ぐ

struct ScreenVertex {
    int16_t x, y;  // 枠の中心からの位置 (1/16 ピクセル)
    int16_t u, v;  // 色の表の座標 (Q8)
    int16_t z;     // 奥行き (Q14)
};
ScreenVertex screen[kMaxVertices];
const Mesh* mesh;
const Vertex* vertices;  // 今のコマ
int16_t matrix[3][3];  // Q14

// 奥行きの区分ごとの、面の連結リスト。CPU ごとに分けておけば、書き込みがぶつからない
int16_t heads[2][kBuckets];
int16_t nextQuad[kMaxQuads];

int targetBuffer;
int boundary = (kViewTop + kViewBottom) / 2;  // これより上の行をマスター、下をスレーブが描く

// 前回その面に描いた範囲 (枠の中心から)。次に描くとき、ここだけを消す
struct Extent { int16_t left, right; };
Extent extents[2][kScreenHeight];

// n = 1 ～ 160 の 65536 / n
struct ReciprocalTable {
    int32_t value[161] = {};
    constexpr ReciprocalTable() {
        for (int i = 1; i <= 160; ++i) value[i] = 65536 / i;
    }
};
constexpr ReciprocalTable reciprocal;

void transformVertices(int cpu) {
    const int half = mesh->vertexCount / 2;
    const int first = cpu ? half : 0, last = cpu ? mesh->vertexCount : half;
    for (int i = first; i < last; ++i) {
        const Vertex& in = vertices[i];
        ScreenVertex& out = screen[i];
        const auto rotate = [](const int16_t* m, int16_t x, int16_t y, int16_t z) {
            return (m[0] * x + m[1] * y + m[2] * z) >> 14;
        };
        const int x = rotate(matrix[0], in.x, in.y, in.z);
        const int y = rotate(matrix[1], in.x, in.y, in.z);
        const int z = rotate(matrix[2], in.x, in.y, in.z);
        const int nx = rotate(matrix[0], in.nx, in.ny, in.nz);
        const int ny = rotate(matrix[1], in.nx, in.ny, in.nz);
        const int nz = rotate(matrix[2], in.nx, in.ny, in.nz);

        const int inverse = divide(kNormalOne, z + kCameraDistance * kNormalOne);  // 1 / 奥行き (Q16)
        const int px = (x * inverse) >> 16, py = (y * inverse) >> 16;              // x / 奥行き (Q14)
        out.x = static_cast<int16_t>((px * kFocal) >> 10);
        out.y = static_cast<int16_t>(-((py * kFocal) >> 10));
        out.z = static_cast<int16_t>(z);

        // 画面の端では視線が斜めになる。法線をそのぶん回し、どの頂点でも「カメラの向き = 手前」とみなせるように
        // する。これで、輪郭 (法線と視線が直角の場所) は必ず表の円周上に来る
        int sx = nx - (nz * px >> 14), sy = ny - (nz * py >> 14);
        const int toward = -(nz + (nx * px >> 14) + (ny * py >> 14));
        const int lengthSquared = (sx * sx + sy * sy) >> 14;
        if (toward < 0 || lengthSquared > kNormalOne) {
            // 輪郭のすぐ裏側の頂点は、輪郭の上にあるものとして扱う。1 / √a を、1 の近くで (3 - a) / 2 とみなす
            const int scale = (3 * kNormalOne - lengthSquared) >> 1;
            sx = sx * scale >> 14;
            sy = sy * scale >> 14;
        }
        const auto clamp = [](int n) { return n < -kNormalOne ? -kNormalOne : n > kNormalOne ? kNormalOne : n; };
        out.u = static_cast<int16_t>(tableCoordinate(clamp(sx)));
        out.v = static_cast<int16_t>(tableCoordinate(clamp(sy)));
    }
}

void sortQuads(int cpu) {
    int16_t* const head = heads[cpu];
    for (int i = 0; i < kBuckets; ++i) head[i] = -1;
    const int half = mesh->quadCount / 2;
    const int first = cpu ? half : 0, last = cpu ? mesh->quadCount : half;
    for (int i = first; i < last; ++i) {
        const uint16_t* q = mesh->quads[i].v;
        const ScreenVertex &a = screen[q[0]], &b = screen[q[1]], &c = screen[q[2]], &d = screen[q[3]];
        if ((c.x - a.x) * (d.y - b.y) - (c.y - a.y) * (d.x - b.x) <= 0) continue;  // 裏向き
        int bucket = (a.z + b.z + c.z + d.z + 4 * kNormalOne) >> 9;
        if (i < mesh->liningCount) bucket += kLiningBias;
        if (bucket < 0) bucket = 0;
        if (bucket >= kBuckets) bucket = kBuckets - 1;
        nextQuad[i] = head[bucket];
        head[bucket] = static_cast<int16_t>(i);
    }
}

// 面の左右の辺が各行を横切る場所 (Q16)
struct EdgePoint { int32_t x, u, v, s, t; };  // s, t: テクスチャの位置
struct Corner { const ScreenVertex* p; fx s, t; };
EdgePoint edges[2][2][kScreenHeight];  // [CPU][左, 右][面の一番上からの行]

inline int firstRow(int y) { return (y + 7) >> 4; }  // ピクセルの中心が y 以下 (下側) にある最初の行

// a から b (下) への辺をたどる。top, bottom は描く行の範囲
template <bool textured>
void walkEdge(EdgePoint* points, const Corner& from, const Corner& to, int top, int bottom) {
    const ScreenVertex &a = *from.p, &b = *to.p;
    int row = firstRow(a.y), last = firstRow(b.y);
    if (row < top) row = top;
    if (last > bottom) last = bottom;
    if (row >= last) return;
    const fx inverse = divide(16, b.y - a.y);  // 1 / 高さ
    const fx dx = mul((b.x - a.x) << 12, inverse);
    const fx du = mul((b.u - a.u) << 8, inverse);
    const fx dv = mul((b.v - a.v) << 8, inverse);
    const fx skip = (row * 16 + 8 - a.y) << 12;
    fx x = (a.x << 12) + mul(dx, skip), u = (a.u << 8) + mul(du, skip), v = (a.v << 8) + mul(dv, skip);
    fx ds = 0, dt = 0, s = 0, t = 0;
    if constexpr (textured) {
        ds = mul(to.s - from.s, inverse);
        dt = mul(to.t - from.t, inverse);
        s = from.s + mul(ds, skip);
        t = from.t + mul(dt, skip);
    }
    EdgePoint* p = points + (row - top);
    for (; row < last; ++row, ++p) {
        p->x = x;
        p->u = u;
        p->v = v;
        if constexpr (textured) {
            p->s = s;
            p->t = t;
            s += ds;
            t += dt;
        }
        x += dx;
        u += du;
        v += dv;
    }
}

// 1 行ぶんを、左右の枠へ同時に塗る
template <bool textured>
inline void drawSpan(int y, const EdgePoint& l, const EdgePoint& r, Extent& extent) {
    const int left = (l.x + 0x7fff) >> 16;
    int count = ((r.x + 0x7fff) >> 16) - left;
    if (count <= 0) return;
    if (left < extent.left) extent.left = static_cast<int16_t>(left);
    if (left + count > extent.right) extent.right = static_cast<int16_t>(left + count);

    const fx inverse = reciprocal.value[count];
    const fx du = mul(r.u - l.u, inverse), dv = mul(r.v - l.v, inverse);
    // v を 7 ビットずらして u の整数部のすぐ上に置くと、1 回のシフトで表の番号になる
    uint32_t u = static_cast<uint32_t>(l.u + (du >> 1)), v = static_cast<uint32_t>(l.v + (dv >> 1)) << kTableBits;
    const uint32_t uStep = static_cast<uint32_t>(du), vStep = static_cast<uint32_t>(dv) << kTableBits;
    constexpr uint32_t kRowMask = (kTableSize - 1u) << (16 + kTableBits);
    volatile uint16_t* plain = backBuffer(kLeftCenterX + left, kViewCenterY + y);
    volatile uint16_t* rim = plain + (kRightCenterX - kLeftCenterX);
    if constexpr (textured) {
        const fx ds = mul(r.s - l.s, inverse), dt = mul(r.t - l.t, inverse);
        fx s = l.s + (ds >> 1), t = l.t + (dt >> 1);
        const uint8_t* const texels = mesh->texture->texels;
        do {
            // 光の番号とテクスチャの色番号を足すと、色の表の番号になる
            const int light = lightTable[((v & kRowMask) | u) >> 16];
            const int texel = texels[(t >> 16) * kTextureWidth + (s >> 16)];
            *plain++ = texturedPlain[(light >> (kTexelBits + kRimLevelBits) << kTexelBits) + texel];
            *rim++ = texturedTable[light + texel];
            u += uStep;
            v += vStep;
            s += ds;
            t += dt;
        } while (--count);
        return;
    }
    do {
        const uint32_t i = ((v & kRowMask) | u) >> 16;
        *plain++ = plainTable[i];
        *rim++ = rimTable[i];
        u += uStep;
        v += vStep;
    } while (--count);
}

template <bool textured>
void drawQuad(int cpu, int index, int bandTop, int bandBottom) {
    const Quad& quad = mesh->quads[index];
    Corner corner[4];
    int low = 0x7fff, high = -0x8000;
    for (int i = 0; i < 4; ++i) {
        const ScreenVertex* const p = corner[i].p = &screen[quad.v[i]];
        if (p->y < low) low = p->y;
        if (p->y > high) high = p->y;
    }
    int top = firstRow(low), bottom = firstRow(high);
    if (top < bandTop) top = bandTop;
    if (bottom > bandBottom) bottom = bandBottom;
    if (top >= bottom) return;

    if constexpr (textured) {
        const TextureRect& r = mesh->texture->rects[index];
        // 右端と下端は、隣の絵にはみ出さないようにわずかに縮める
        const fx left = r.x << 16, right = left + (r.width << 16) - 256;
        const fx upper = r.y << 16, lower = upper + (r.height << 16) - 256;
        corner[0].s = corner[1].s = left;
        corner[2].s = corner[3].s = right;
        corner[0].t = corner[3].t = upper;
        corner[1].t = corner[2].t = lower;
    }

    // 時計回りなので、下へ向かう辺が右、上へ向かう辺が左になる
    for (int i = 0; i < 4; ++i) {
        const Corner &a = corner[i], &b = corner[(i + 1) & 3];
        if (a.p->y < b.p->y) walkEdge<textured>(edges[cpu][1], a, b, top, bottom);
        else if (a.p->y > b.p->y) walkEdge<textured>(edges[cpu][0], b, a, top, bottom);
    }
    const EdgePoint *l = edges[cpu][0], *r = edges[cpu][1];
    Extent* extent = &extents[targetBuffer][kViewCenterY + top];
    for (int y = top; y < bottom; ++y) drawSpan<textured>(y, *l++, *r++, *extent++);
}

template <bool textured>
void drawRows(int cpu) {
    const int top = cpu ? boundary : kViewTop, bottom = cpu ? kViewBottom : boundary;
    for (int y = top; y < bottom; ++y) {
        Extent& e = extents[targetBuffer][y];
        if (e.left < e.right) {
            clearBackground(kLeftCenterX + e.left, y, e.right - e.left, 1);
            clearBackground(kRightCenterX + e.left, y, e.right - e.left, 1);
        }
        e = {kScreenWidth, -kScreenWidth};
    }
    for (int bucket = kBuckets - 1; bucket >= 0; --bucket)
        for (int list = 0; list < 2; ++list)
            for (int i = heads[list][bucket]; i >= 0; i = nextQuad[i])
                drawQuad<textured>(cpu, i, top - kViewCenterY, bottom - kViewCenterY);
}
}  // namespace

uint16_t backgroundColor(int y) { return rgb555(1, 1, 3 + (y - kViewTop) / 43); }

void clearBackground(int x, int y, int width, int height) {
    for (int row = y; row < y + height; ++row) {
        const uint16_t color = backgroundColor(row);
        volatile uint16_t* p = backBuffer(x, row);
        for (int i = 0; i < width; ++i) p[i] = color;
    }
}

void prepareModel(int index, uint16_t yaw, uint16_t pitch, uint32_t time) {
    mesh = meshes[index];
    vertices = mesh->vertices + time % static_cast<uint32_t>(mesh->frameCount) * mesh->vertexCount;
    const int cy = cosine(yaw) >> 2, sy = sine(yaw) >> 2, cp = cosine(pitch) >> 2, sp = sine(pitch) >> 2;
    const int rows[3][3] = {{cy, 0, sy}, {sp * sy >> 14, cp, -(sp * cy >> 14)}, {-(cp * sy >> 14), sp, cp * cy >> 14}};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) matrix[i][j] = static_cast<int16_t>(rows[i][j]);
    runOnBoth(transformVertices);
    runOnBoth(sortQuads);
}

void drawModel(int buffer) {
    targetBuffer = buffer;
    // 早く終わった CPU の受け持ちを少しずつ広げ、負荷をそろえる
    const bool slaveWasFaster = runOnBoth(mesh->texture ? drawRows<true> : drawRows<false>);
    if (slaveWasFaster && boundary > kViewTop + 20) --boundary;
    if (!slaveWasFaster && boundary < kViewBottom - 20) ++boundary;
}
