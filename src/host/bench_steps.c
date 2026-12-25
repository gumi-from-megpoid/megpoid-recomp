#include "bench.h"

/* More than this a graphics chip can hardly hold, whatever its speed: 3840 by 2160, four times as many, 4 samples each. */
#define MOST_SAMPLES 140.0

int bench_steps(int w, int h, bench_step out[BENCH_STEPS]) {
    const double shown = (double)w / 480 < (double)h / 272 ? (double)w / 480 : (double)h / 272;
    int n = 0;
    for (int k = 1; k < 4 && k < shown - 0.25; k++) out[n++] = (bench_step){ k, 0, 0, k > 1 ? 2 : 1, k * k * 480 * 272 / 1e6 };
    const double whole = shown * shown * 480 * 272 / 1e6;
    for (int twice = 0; twice < 2; twice++)
        for (int msaa = 0; msaa < 4; msaa++) {
            const double samples = whole * (twice ? 4 : 1) * (1 << msaa);
            if (samples <= MOST_SAMPLES) out[n++] = (bench_step){ 0, twice, msaa, 2, samples };
        }
    return n;
}

int bench_fits(double typical, double worst, double period) { return typical <= period * 0.5 && worst <= period * 0.85; }
