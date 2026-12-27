// 2 基の SH-2 で仕事を分担する
#pragma once

// 同じ関数をマスターが job(0)、スレーブが job(1) として同時に実行し、両方の終了を待つ。
// 戻り値: スレーブの方が早く終わったか
bool runOnBoth(void (*job)(int cpu));
