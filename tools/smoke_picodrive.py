"""PicoDrive の libretro コアを使う結合テスト (実機の BIOS は使わない)。

使い方: python tools/smoke_picodrive.py path/to/picodrive_libretro.dll
"""
import ctypes as c
import math
from pathlib import Path
import struct
import subprocess
import sys
import zlib

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build' / 'picodrive-smoke'
OUT.mkdir(parents=True, exist_ok=True)
CORE = c.CDLL(str(Path(sys.argv[1]).resolve()))
CB = c.CFUNCTYPE

class Descriptor(c.Structure):
    _fields_ = [('flags', c.c_uint64), ('ptr', c.c_void_p),
                ('offset', c.c_size_t), ('start', c.c_size_t),
                ('select', c.c_size_t), ('disconnect', c.c_size_t),
                ('length', c.c_size_t), ('name', c.c_char_p)]

class MemoryMap(c.Structure):
    _fields_ = [('descriptors', c.POINTER(Descriptor)), ('count', c.c_uint)]

class Game(c.Structure):
    _fields_ = [('path', c.c_char_p), ('data', c.c_void_p),
                ('size', c.c_size_t), ('meta', c.c_char_p)]

maps = {}
pixels = b''
width = height = pitch = 0
pixel_format = 0
buttons = set()
directory = str(OUT).encode()

@CB(c.c_bool, c.c_uint, c.c_void_p)
def environment(command, data):
    global pixel_format
    command &= ~0x10000  # experimental flag
    if command in (9, 30, 31):  # system/assets/save directories, deliberately empty
        c.cast(data, c.POINTER(c.c_char_p))[0] = directory
        return True
    if command == 10:
        pixel_format = c.cast(data, c.POINTER(c.c_int))[0]
        return pixel_format in (0, 1, 2)
    if command == 36:
        memory = c.cast(data, c.POINTER(MemoryMap)).contents
        for i in range(memory.count):
            d = memory.descriptors[i]
            maps[d.start] = (d.ptr + d.offset if d.ptr else 0, d.length)
        return True
    if command == 3:  # can duplicate video frames
        c.cast(data, c.POINTER(c.c_bool))[0] = True
        return True
    if command == 17:  # variable update
        c.cast(data, c.POINTER(c.c_bool))[0] = False
        return True
    return command in (11, 16, 18, 35)  # input descriptions/options/controller info

@CB(None, c.c_void_p, c.c_uint, c.c_uint, c.c_size_t)
def video(data, w, h, stride):
    global pixels, width, height, pitch
    if data:
        width, height, pitch = w, h, stride
        pixels = c.string_at(data, h * stride)

@CB(None, c.c_int16, c.c_int16)
def audio(left, right):
    pass

@CB(c.c_size_t, c.c_void_p, c.c_size_t)
def audio_batch(data, frames):
    return frames

@CB(None)
def poll():
    pass

@CB(c.c_int16, c.c_uint, c.c_uint, c.c_uint, c.c_uint)
def input_state(port, device, index, button):
    return int(port == 0 and device == 1 and button in buttons)

for name, callback in [('environment', environment), ('video_refresh', video),
                       ('audio_sample', audio), ('audio_sample_batch', audio_batch),
                       ('input_poll', poll), ('input_state', input_state)]:
    fn = getattr(CORE, 'retro_set_' + name)
    fn.argtypes = [type(callback)]
    fn(callback)
CORE.retro_init()
CORE.retro_load_game.argtypes = [c.POINTER(Game)]
CORE.retro_load_game.restype = c.c_bool
ROM = ROOT / 'build' / 'rimlight.32x'
path = str(ROM).encode()
rom = ROM.read_bytes()
assert len(rom) == 0x80000
buffer = c.create_string_buffer(rom)
game = Game(path, c.cast(buffer, c.c_void_p), len(rom), None)
assert CORE.retro_load_game(c.byref(game)), 'ROM load failed'
nm = subprocess.check_output([
    'C:/32X_Toolchain/sh2/bin/sh-elf-nm.exe', str(ROOT / 'build/rimlight.elf')], text=True)
state = int(next(line.split()[0] for line in nm.splitlines()
                 if line.endswith(' _app_state')), 16)

def frame(count=1, pad=()):
    global buttons
    buttons = set(pad)
    for _ in range(count):
        CORE.retro_run()

def value(offset):
    address, length = maps[0x06000000]
    pos = state - 0x06000000 + offset
    assert address and 0 <= pos <= length - 4
    a, b = struct.unpack('<HH', c.string_at(address + pos, 4))
    return c.c_int32((a << 16) | b).value

def poke(offset, v):
    address, _ = maps[0x06000000]
    c.memmove(address + state - 0x06000000 + offset, struct.pack('<HH', v >> 16 & 0xffff, v & 0xffff), 4)

# app_state (src/main.cpp) の並び
FRAMES, FPS, MESH, TIME, TYPE, ONLY, POWER, COLOR, ANGLE = range(0, 36, 4)
MESHES = ('hero', 'knot', 'pawn', 'torus')
# libretro のボタン番号
MD_A, MD_B, MD_C, START, UP, DOWN, LEFT, RIGHT = 1, 0, 8, 3, 4, 5, 6, 7

def settle():
    """設定の変更が 2 面とも描き終わるまで待つ"""
    first = value(FRAMES)
    while value(FRAMES) < first + 4:
        frame()

def press(button):
    frame(12, (button,))
    frame(12)
    settle()

def pixel(row, col):
    """5 ビットずつの (r, g, b)"""
    if pixel_format == 1:
        v = struct.unpack_from('<I', pixels, row*pitch+col*4)[0]
        return v >> 19 & 31, v >> 11 & 31, v >> 3 & 31
    v = struct.unpack_from('<H', pixels, row*pitch+col*2)[0]
    if pixel_format == 2:
        return v >> 11, v >> 6 & 31, v & 31
    return v >> 10 & 31, v >> 5 & 31, v & 31

def save(name):
    """画面を PNG で保存する"""
    raw = bytearray()
    for row in range(height):
        raw.append(0)
        for col in range(width):
            raw.extend(v * 255 // 31 for v in pixel(row, col))
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    (OUT/f'{name}.png').write_bytes(b'\x89PNG\r\n\x1a\n' +
        chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) +
        chunk(b'IDAT', zlib.compress(bytes(raw))) + chunk(b'IEND', b''))

# 枠の範囲 (src/raster.hpp の kViewTop, kViewBottom に上の余白 10 行を足したもの)。見出しの行は除く
VIEW = range(42, 194)
CENTER_ROW = 114
BLUE = (9, 21, 31)

def compare_views(name, additive):
    """左右の枠の違いがリムライトだけであることを調べる。戻り値: 光ったピクセルの数"""
    lit = 0
    for row in VIEW:
        for col in range(1, 159):
            plain, rim = pixel(row, col), pixel(row, col + 160)
            if additive:
                assert all(b >= a for a, b in zip(plain, rim)), f'{name}: rim light darkened a pixel'
            lit += plain != rim
    return lit

def trace_torus(col, row, time):
    """トーラスを 1 ピクセルずつ直接計算する (参照用)。戻り値: (法線, 視線の逆向き) か None"""
    d = [col + .5, -(row + .5), 278]
    n = math.sqrt(sum(v * v for v in d))
    d = [v / n for v in d]
    turn = 2 * math.pi / 65536
    yaw, pitch = time * 180 * turn, -math.sin(time * 110 * turn) * 4096 * turn
    cy, sy, cp, sp = math.cos(yaw), math.sin(yaw), math.cos(pitch), math.sin(pitch)
    m = ((cy, 0, sy), (sp * sy, cp, -sp * cy), (-cp * sy, sp, cp * cy))
    local = lambda v: [sum(m[i][j] * v[i] for i in range(3)) for j in range(3)]
    eye, ray = local((0, 0, -4)), local(d)
    t = 2.9
    while t < 5.1:
        p = [a + b * t for a, b in zip(eye, ray)]
        ring = math.hypot(p[0], p[1])
        distance = math.hypot(ring - .68, p[2]) - .32
        if distance < 1e-4:
            k = (ring - .68) / ring
            normal = (p[0] * k / .32, p[1] * k / .32, p[2] / .32)
            return [sum(a * b for a, b in zip(r, normal)) for r in m], [-v for v in d]
        t += distance
    return None

def reference_error(power):
    """リムライトを 1 ピクセルずつ直接計算した結果との差 (0 ～ 31 の階調) の平均と、形のずれ"""
    shown = {(col, row): (pixel(CENTER_ROW + row, 80 + col), pixel(CENTER_ROW + row, 240 + col))
             for row in range(-70, 72, 3) for col in range(-74, 75, 3)}
    background = {row: pixel(CENTER_ROW + row, 2) for row in range(-70, 72, 3)}
    best = None
    now = value(TIME)
    for time in range(now - 8, now + 1):  # 画面に出ているのは少し前の時刻の絵
        total = count = mismatch = 0
        for (col, row), (plain, rim) in shown.items():
            hit = trace_torus(col, row, time)
            if (hit is None) != (plain == background[row]):
                mismatch += 1
            elif hit:
                n, v = hit
                glow = (1 - max(0, sum(a * b for a, b in zip(n, v)))) ** power
                for k in range(3):
                    total += abs(rim[k] - min(31, plain[k] + BLUE[k] * glow))
                count += 3
        result = (mismatch, total / max(count, 1), len(shown))
        best = min(best or result, result)
    return best

try:
    while 0x06000000 not in maps or value(FRAMES) < 4:
        frame()
    assert (value(MESH), value(TYPE), value(ONLY), value(POWER), value(COLOR)) == (0, 0, 0, 2, 0)

    print('speed and rim coverage:')
    for i, name in enumerate(MESHES):
        assert value(MESH) == i
        settle()
        rates = []
        for _ in range(10):
            before = value(FRAMES)
            frame(60)
            rates.append(value(FRAMES) - before)
        full = compare_views(name, True)
        save(f'{name}-full')
        press(MD_A)
        assert value(TYPE) == 1
        back = compare_views(name, True)
        save(f'{name}-backlight')
        press(MD_A)
        print(f'  {name:6} fps {min(rates)}/{sum(rates) / len(rates):.1f} (min/avg), '
              f'pixels lit: full edge {full}, backlight {back}')
        assert min(rates) >= 15, 'Too slow'
        assert full > back > 100, 'Backlight must light only a part of the edge'
        press(MD_C)

    print('compare with a ray traced torus:')
    for _ in range(3): press(MD_C)
    for power, button in ((2, None), (3, UP), (2, DOWN), (1, DOWN)):
        if button is not None:
            press(button)
        assert value(POWER) == power
        mismatch, error, samples = reference_error(power)
        print(f'  power {power}: mean error {error:.2f}/31, outline mismatch {mismatch}/{samples}')
        assert error < 1.5 and mismatch < samples * .02, 'Rim light differs from the reference'
    press(MD_C)

    press(DOWN); assert value(POWER) == 1
    for _ in range(8): press(UP)
    assert value(POWER) == 8
    save('power-8')
    for _ in range(6): press(DOWN)
    press(MD_B); assert value(ONLY) == 1
    save('rim-only')
    angle = value(ANGLE)
    press(LEFT); assert value(ANGLE) == angle, 'Light must not turn in full edge mode'
    press(MD_A)
    press(LEFT); assert value(ANGLE) > angle
    for _ in range(2): press(RIGHT)
    assert value(ANGLE) < angle
    press(MD_B); press(START); assert value(COLOR) == 1
    frame(60, (LEFT,)); settle()
    save('gold-backlight')
    for _ in range(4): press(START)
    assert value(COLOR) == 0
    print(f'PASS: PicoDrive without console BIOS ({width}x{height})')
finally:
    CORE.retro_unload_game()
    CORE.retro_deinit()
