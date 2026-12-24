// Shared state between the CoreMark task and the LCD task.
#pragma once

#include <cstdint>

enum CoreMarkPhase : int {
    kPhaseBoot = 0,
    kPhaseCalibrating = 1,
    kPhaseRunning = 2,
    kPhaseDone = 3,
};

struct CoreMarkState {
    volatile int phase;
    volatile uint32_t done;
    volatile uint32_t total;
    volatile uint32_t result_iterations;
    volatile uint32_t result_ticks_ms;
    volatile int result_errors;
};

inline CoreMarkState g_cm = {};

inline double coremark_score(uint32_t iterations, uint32_t ticks_ms)
{
    return ticks_ms > 0
               ? static_cast<double>(iterations) * 1000.0 / static_cast<double>(ticks_ms)
               : 0.0;
}
