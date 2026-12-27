// スーパー32X リムライトのサンプル。左がリムライトなし、右がリムライトあり
//
// A: 輪郭全体 / 逆光  B: リム成分だけ表示  C: モデル  START: 光の色  上下: 鋭さ  左右: 逆光の方向
#include "fixed.hpp"
#include "hud.hpp"
#include "mesh.hpp"
#include "raster.hpp"
#include "rimlight.hpp"

// 検証ツールがこの名前で参照する
struct AppState {
    uint32_t frames;  // 描画したフレーム数
    uint32_t fps, mesh;
    uint32_t time;    // VBlank 単位
    RimSettings rim;
};
extern "C" AppState app_state;
AppState app_state;

namespace {
AppState& app = app_state;

enum PadBit : uint16_t { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kB = 16, kC = 32, kA = 64, kStart = 128 };

constexpr uint16_t kHudBack = rgb555(1, 1, 4), kWhite = rgb555(30, 30, 30), kGray = rgb555(12, 12, 15);
constexpr uint16_t kLabel = rgb555(12, 20, 28), kValue = rgb555(31, 25, 8);

// ---- 画面 ------------------------------------------------------------------

void drawHud() {
    const bool backlight = app.rim.type == kBacklight;
    fillRect(0, 0, kScreenWidth, kViewTop, kHudBack);
    fillRect(0, kViewBottom, kScreenWidth, kScreenHeight - kViewBottom, kHudBack);
    drawText("32X RIM LIGHT", 8, 3, kWhite);
    drawNumber(app.fps, drawText("FPS:", 276, 3, kLabel), 3, kValue);

    int y = kViewBottom + 2;
    drawText(backlight ? "BACKLIGHT" : "FULL EDGE", drawText("A:", 8, y, kLabel), y, kValue);
    drawText(app.rim.rimOnly ? "RIM ONLY" : "BASE+RIM", drawText("B:", 86, y, kLabel), y, kValue);
    drawText(meshes[app.mesh]->name, drawText("C:", 158, y, kLabel), y, kValue);
    drawText(rimColorNames[app.rim.color], drawText("START:", 212, y, kLabel), y, rimColors[app.rim.color]);
    y += 10;
    drawNumber(app.rim.power, drawText("UP/DOWN:POWER ", 8, y, kLabel), y, kValue);
    const int x = drawText("LEFT/RIGHT:LIGHT ", 158, y, backlight ? kLabel : kGray);
    if (backlight) drawNumber((app.rim.angle * 360 + 0x8000) / 0x10000 % 360, x, y, kValue);
    else drawText("-", x, y, kGray);

    // 枠の見出しと、逆光の来る方向
    clearBackground(168, 18, 80, 7);
    clearBackground(296, 17, 17, 17);
    drawText("NO RIM", 8, 18, kGray);
    drawText(app.rim.rimOnly ? "RIM ONLY" : "WITH RIM", 168, 18, kWhite);
    if (backlight) {
        const uint16_t angle = static_cast<uint16_t>(app.rim.angle);
        fillRect(303, 24, 3, 3, kGray);
        fillRect(303 + ((cosine(angle) * 7 + 0x8000) >> 16), 24 - ((sine(angle) * 7 + 0x8000) >> 16), 3, 3,
                 rimColors[app.rim.color]);
    }
}

// 描き終わった面を次の VBlank で表示するよう予約する。切り替わるまで、次の面には描けない
uint16_t shownBuffer;
void requestFlip() {
    shownBuffer ^= 1;
    reg16(kFrameControl) = shownBuffer;
}
void waitFlip() {
    while ((reg16(kFrameControl) & 1u) != shownBuffer) {}
}

void initVideo() {
    reg16(kAdapterControl) = 0x8000;  // 32X VDP を SH-2 側で使う
    while (!(reg16(kAdapterControl) & 0x8000u)) {}
    for (uint32_t address = 0x20004014; address <= 0x2000401c; address += 2) {
        reg16(address) = 0;  // 割り込み要因をすべて消す
        reg16(address) = 0;
    }
    reg16(kBitmapMode) = 0;  // 準備中は画面を消す
    while (reg16(kFrameControl) & 2u) {}
    shownBuffer = reg16(kFrameControl) & 1u;
    for (int buffer = 0; buffer < 2; ++buffer) {
        volatile uint16_t* const table = reinterpret_cast<volatile uint16_t*>(0x24000000);
        for (int i = 0; i < 256; ++i) {
            int line = i - kMargin;
            if (line < 0) line = 0;
            if (line >= kScreenHeight) line = kScreenHeight - 1;
            table[i] = static_cast<uint16_t>(kFirstPixel + line * kScreenWidth);
        }
        clearBackground(0, kViewTop, kScreenWidth, kViewBottom - kViewTop);
        fillRect(kScreenWidth / 2, kViewTop, 1, kViewBottom - kViewTop, kGray);
        requestFlip();
        waitFlip();
    }
    reg16(kScreenShift) = 0;
}

void updateTable() {
    const Texture* const texture = meshes[app.mesh]->texture;
    updateRimTable(app.rim, texture ? texture->colors : nullptr);
}

// ---- 入力 ------------------------------------------------------------------

// 戻り値: 色の表を作り直す必要があるか
bool handleInput(uint16_t held, uint16_t pressed, unsigned elapsed) {
    RimSettings& rim = app.rim;
    if (pressed & kC) app.mesh = (app.mesh + 1) % kMeshCount;
    if (pressed & kA) rim.type = (rim.type + 1) % kRimTypeCount;
    if (pressed & kB) rim.rimOnly ^= 1;
    if (pressed & kStart) rim.color = (rim.color + 1) % kRimColorCount;
    if ((pressed & kUp) && rim.power < kMaxPower) ++rim.power;
    if ((pressed & kDown) && rim.power > 1) --rim.power;
    bool changed = pressed & (kA | kB | kC | kStart | kUp | kDown);
    if (rim.type == kBacklight && (held & (kLeft | kRight))) {
        const uint32_t step = elapsed * 400;  // 押している間、1/60 秒に約 2.2 度。左で反時計回り
        rim.angle = (rim.angle + (held & kLeft ? step : 0u - step)) & 0xffff;
        changed = true;
    }
    return changed;
}
}  // namespace

extern "C" int main() {
    while (reg32(kMasterStatus) == 0x4d5f4f4bu) {}  // 68000 側の準備を待つ
    reg16(kCommand) = 0;
    initVideo();
    reg32(kSlaveStatus) = 0;  // スレーブを slave_main() へ進める
    while (readComm(kCompleted) != 0) {}

    app.rim = {kFullEdge, 0, 2, 0, 0x2000};
    initRimLight();
    updateTable();

    const unsigned refreshRate = (reg16(kBitmapMode) & 0x8000u) ? 60 : 50;
    uint16_t lastPad = readComm(kPad), lastTick = readComm(kVBlankCount), fpsTick = lastTick;
    unsigned fpsFrames = 0;
    int hudBuffers = 2;  // ダブルバッファーなので、変更は 2 面に描く

    for (;;) {
        const uint16_t tick = readComm(kVBlankCount);
        const unsigned elapsed = static_cast<uint16_t>(tick - lastTick);
        lastTick = tick;
        const uint16_t pad = readComm(kPad), pressed = static_cast<uint16_t>(pad & ~lastPad);
        lastPad = pad;
        const bool rimChanged = handleInput(pad, pressed, elapsed);
        if (rimChanged) updateTable();
        if (rimChanged || pressed) hudBuffers = 2;
        app.time += elapsed;

        const unsigned interval = static_cast<uint16_t>(tick - fpsTick);
        if (interval >= refreshRate) {
            const unsigned fps = (fpsFrames * refreshRate + interval / 2) / interval;
            if (fps != app.fps) hudBuffers = 2;
            app.fps = fps;
            fpsFrames = 0;
            fpsTick = tick;
        }

        // 表示が何 fps でも、動きの速さは実時間どおり
        const uint16_t yaw = static_cast<uint16_t>(app.time * (10800 / refreshRate));
        const uint16_t swing = static_cast<uint16_t>(app.time * (6600 / refreshRate));
        const uint16_t pitch = static_cast<uint16_t>(-sine(swing) >> 4);  // ±22 度
        prepareModel(static_cast<int>(app.mesh), yaw, pitch, app.time * 24 / refreshRate);
        waitFlip();
        drawModel(shownBuffer ^ 1);
        if (hudBuffers) {
            drawHud();
            --hudBuffers;
        }
        if (app.frames == 0) reg16(kBitmapMode) = 2;  // ダイレクトカラー、224 ライン
        requestFlip();
        ++fpsFrames;
        ++app.frames;
    }
}
