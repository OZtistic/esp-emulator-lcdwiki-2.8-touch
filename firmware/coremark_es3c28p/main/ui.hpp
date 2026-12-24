#pragma once

#include <cstdint>

namespace ui {

void draw_boot();
void draw_running(bool calibrating, uint32_t done, uint32_t total, uint32_t elapsed_ms);
void draw_result(uint32_t iterations, uint32_t ticks_ms, int errors);

}  // namespace ui
