"""32X_Hero の勇者 (src/hero_data.c) を、このサンプル用の src/hero_data.cpp に変換する。

使い方: python tools/convert_hero.py [C:/apps/32X_Hero/src/hero_data.c]   (Pillow が必要)

- 歩く動きの全コマを先に計算し、頂点アニメーションにする (実行時のボーン計算をなくす)
- テクスチャを 128 色にし、画面の大きさに合わせて縮める
"""
import re
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SOURCE = Path(sys.argv[1] if len(sys.argv) > 1 else 'C:/apps/32X_Hero/src/hero_data.c')
CLIP = 'Walk'
TEXTURE_SCALE = 0.8
ATLAS_WIDTH = 256
COLORS = 128
PALETTE_FIRST, NEUTRAL_LEVEL = 48, 8  # 32X_Hero のパレットの先頭と、テクスチャのままの明るさ

text = SOURCE.read_text(encoding='utf-8')


def numbers(name):
    """配列の初期値の数字を、順に並べて返す"""
    body = re.search(re.escape(name) + r'\[[^\]]*\](?: ROM_DATA)? = \{(.*?)\n\};', text, re.S).group(1)
    return [int(v) for v in re.findall(r'-?\d+', re.sub(r'"\w+"', '', body))]


def groups(values, n):
    return [values[i:i + n] for i in range(0, len(values), n)]


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def sub(a, b):
    return [x - y for x, y in zip(a, b)]


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def unit(v):
    n = dot(v, v) ** .5 or 1
    return [x / n for x in v]


# ---- 読み込み ----
influences = groups(numbers('hero_mesh_inf'), 4)
vertices = groups(numbers('hero_mesh_vert'), 7)
quads = groups(numbers('hero_mesh_quad'), 7)
lining = int(re.search(r'const mesh hero_mesh = \{\d+, \d+, \d+, (\d+)', text).group(1))
bones = groups(numbers('hero_bones'), 16)  # 親、位置 3、逆行列 12
frames = groups(numbers(f'clip_{CLIP}'), 3 + 4 * len(bones))[:-1]  # 最後のコマは最初と同じ


# ---- 動き: コマごとに全頂点の位置と法線を求める (32X_Hero の anim_bones と同じ計算) ----
def rotation(q):
    x, y, z, w = unit(q)
    return [[1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)],
            [2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)],
            [2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)]]


def pose(frame):
    world = []
    for i, bone in enumerate(bones):
        r = rotation(frame[3 + i * 4:7 + i * 4])
        p = frame[:3] if i == 0 else bone[1:4]
        if bone[0] >= 0:
            pr, pp = world[bone[0]]
            p = [dot(pr[k], p) + pp[k] for k in range(3)]
            r = [[sum(pr[a][k] * r[k][b] for k in range(3)) for b in range(3)] for a in range(3)]
        world.append((r, p))
    points, normals, at = [], [], 0
    for v in vertices:
        r = world[v[4]][0]
        normals.append(unit([dot(row, v[:3]) for row in r]))
        total = [0, 0, 0]
        for k in range(v[3]):
            x, y, z, weight = influences[at + k]
            r, p = world[v[4 + k]]
            for a in range(3):
                total[a] += dot(r[a], (x, y, z)) + p[a] * weight / 65536
        at += v[3]
        points.append(total)
    # 元は z が勇者の正面 (手前)。このサンプルは z が奥
    flip = lambda v: [v[0], v[1], -v[2]]
    return [flip(p) for p in points], [flip(n) for n in normals]


poses = [pose(f) for f in frames]

# 元の頂点は 左上、右上、右下、左下 の順で、表から見て反時計回り。このサンプルの向き (時計回り) に直す。
# テクスチャの角との対応は 左上、左下、右下、右上 になる (src/raster.cpp の drawQuad)
quads = [[q[0], q[3], q[2], q[1]] + q[4:] for q in quads]

# 裏地のように、面の表側と頂点の法線が逆を向いている所は、頂点を分けて法線を裏返す
source = list(range(len(vertices)))  # 出力する頂点 → 元の頂点
sign = [1] * len(vertices)
flipped = {}
points, normals = poses[0]
for q in quads:
    a, b, c, d = (points[v] for v in q[:4])
    face = cross(sub(c, a), sub(d, b))
    if sum(dot(face, normals[v]) for v in q[:4]) < 0:
        for k in range(4):
            v = q[k]
            if v not in flipped:
                flipped[v] = len(source)
                source.append(v)
                sign.append(-1)
            q[k] = flipped[v]

# 全コマが枠に入るように、位置と大きさをそろえる。1.0 = 画面で約 72 ピクセル
everything = [p for ps, _ in poses for p in ps]
low, high = min(p[1] for p in everything), max(p[1] for p in everything)
center = [0, (low + high) / 2, 0]  # 回転の軸は体の中心
side = max(p[0] ** 2 + p[2] ** 2 for p in everything) ** .5
radius = max((high - low) / 2 / 0.95, side)
q14 = lambda v: round(v * 16384)

# ---- テクスチャ ----
texels = numbers('hero_texels')
shades = numbers('hero_shades')
palette = numbers('hero_palette')


def original_color(index):
    c = palette[shades[NEUTRAL_LEVEL * 256 + (index ^ 128)] - PALETTE_FIRST]
    return tuple((c >> s & 31) * 255 // 31 for s in (0, 5, 10))


color_of = [original_color(i) for i in range(256)]
sheet = Image.new('RGB', (ATLAS_WIDTH, len(texels) // ATLAS_WIDTH))
sheet.putdata([color_of[t] for t in texels])
pieces = []
for i, q in enumerate(quads):
    x, y, w, h = q[4] % ATLAS_WIDTH, q[4] // ATLAS_WIDTH, q[5], q[6]
    size = max(1, round(w * TEXTURE_SCALE)), max(1, round(h * TEXTURE_SCALE))
    pieces.append((i, sheet.crop((x, y, x + w, y + h)).resize(size, Image.BOX)))
place, x, y, row = {}, 0, 0, 0
for i, im in sorted(pieces, key=lambda p: (-p[1].height, -p[1].width)):
    if x + im.width > ATLAS_WIDTH:
        x, y, row = 0, y + row, 0
    place[i] = (x, y, im)
    x, row = x + im.width, max(row, im.height)
atlas = Image.new('RGB', (ATLAS_WIDTH, y + row))
for px, py, im in place.values():
    atlas.paste(im, (px, py))
atlas = atlas.quantize(COLORS, Image.Quantize.MEDIANCUT, kmeans=4, dither=Image.Dither.NONE)
rgb = (atlas.getpalette() + [0] * COLORS * 3)[:COLORS * 3]
colors = [round(r * 31 / 255) | round(g * 31 / 255) << 5 | round(b * 31 / 255) << 10 for r, g, b in groups(rgb, 3)]


# ---- 書き出し ----
def lines(values, per):
    return ',\n'.join('    ' + ','.join(map(str, values[i:i + per])) for i in range(0, len(values), per))


out_vertices = []
for ps, ns in poses:
    for v, s in zip(source, sign):
        p = [q14((a - b) / radius) for a, b in zip(ps[v], center)]
        n = [q14(a * s) for a in ns[v]]
        out_vertices.append('{%d,%d,%d,%d,%d,%d}' % (*p, *n))
out_quads = ['{{%d,%d,%d,%d}}' % tuple(q[:4]) for q in quads]
out_rects = ['{%d,%d,%d,%d}' % (place[i][0], place[i][1], place[i][2].width, place[i][2].height) for i in range(len(quads))]
(ROOT / 'src/hero_data.cpp').write_text(f'''// tools/convert_hero.py が 32X_Hero のデータから作ったファイル。直接書き換えないこと
#include "mesh.hpp"

namespace {{
CARTRIDGE const Vertex vertices[] = {{
{lines(out_vertices, 6)}
}};
CARTRIDGE const Quad quads[] = {{
{lines(out_quads, 12)}
}};
CARTRIDGE const TextureRect rects[] = {{
{lines(out_rects, 12)}
}};
const uint8_t texels[] = {{
{lines(list(atlas.tobytes()), 64)}
}};
const uint16_t colors[kTextureColors] = {{
{lines(colors, 16)}
}};
}}  // namespace

extern const Texture heroTexture;
constinit const Texture heroTexture = {{rects, texels, colors}};
extern const Mesh heroMesh;
constinit const Mesh heroMesh = {{"HERO", vertices, quads, {len(source)}, {len(quads)}, {len(frames)}, {lining}, &heroTexture}};
''', encoding='utf-8', newline='\n')
print(f'{len(source)} vertices ({len(source) - len(vertices)} split), {len(quads)} quads, {len(frames)} frames, '
      f'atlas {atlas.width}x{atlas.height}, height {(high - low) / radius:.2f}, side {side / radius:.2f}, '
      f'cartridge {len(out_vertices) * 12 + len(quads) * 16} bytes')
