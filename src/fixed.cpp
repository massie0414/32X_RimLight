#include "fixed.hpp"

namespace {
// コンパイラーが計算するので、ROM に入るのは整数の表だけ
constexpr double taylorSine(double x) {
    double term = x, sum = x;
    for (int n = 1; n < 12; ++n) {
        term *= -x * x / ((2 * n) * (2 * n + 1));
        sum += term;
    }
    return sum;
}
struct SineTable {
    fx value[257] = {};  // 1/4 周
    constexpr SineTable() {
        for (int i = 0; i <= 256; ++i)
            value[i] = static_cast<fx>(taylorSine(i * 1.5707963267948966 / 256) * 65536.0 + 0.5);
    }
};
constexpr SineTable table;
}  // namespace

fx sine(uint16_t angle) {
    const int i = (angle >> 6) & 255;
    const fx v = (angle & 0x4000) ? table.value[256 - i] : table.value[i];
    return (angle & 0x8000) ? -v : v;
}
