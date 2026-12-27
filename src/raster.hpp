// モデルを変換して、左右の枠に別々の色の表で描く
#pragma once
#include "hardware.hpp"

constexpr int kViewTop = 14, kViewBottom = 184;  // 枠の上下の範囲
constexpr int kViewCenterY = 104;
constexpr int kLeftCenterX = 80, kRightCenterX = 240;

uint16_t backgroundColor(int y);
void clearBackground(int x, int y, int width, int height);

void prepareModel(int mesh, uint16_t yaw, uint16_t pitch);  // 変換と並べ替え。フレームバッファーには触らない
void drawModel(int buffer);                                 // buffer: 今描いている面 (0 か 1)
