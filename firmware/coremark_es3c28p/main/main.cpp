// CoreMark 1.0 benchmark for the LCDWIKI 2.8inch IPS ESP32-S3 display
// (ES3C28P). The CoreMark task runs on core 0. A second task on core 1 draws
// progress, the final score and the pass/fail state on the LCD, and prints
// progress lines to UART.

#include <cstdint>
#include <cstdio>

#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lcd.hpp"
#include "state.hpp"
#include "ui.hpp"

extern "C" int coremark_main(void);

namespace {

uint32_t now_ms()
{
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

void flush_display()
{
    if (lcd::flush() != ESP_OK) {
        std::printf("ERROR: display flush failed\n");
    }
}

void ui_task(void*)
{
    int last_phase = -1;
    uint32_t phase_start_ms = 0;
    uint32_t last_draw_ms = 0;
    uint32_t last_log_ms = 0;
    bool result_drawn = false;

    for (;;) {
        const uint32_t now = now_ms();
        const int phase = g_cm.phase;

        if (phase != last_phase) {
            last_phase = phase;
            phase_start_ms = now;
            last_draw_ms = 0;
            last_log_ms = 0;
            if (phase == kPhaseCalibrating) {
                std::printf("COREMARK: calibrating\n");
            } else if (phase == kPhaseRunning) {
                std::printf("COREMARK: running iterations=%lu\n",
                            static_cast<unsigned long>(g_cm.total));
            }
        }

        if (phase == kPhaseCalibrating || phase == kPhaseRunning) {
            const bool calibrating = phase == kPhaseCalibrating;
            const uint32_t done = g_cm.done;
            const uint32_t total = g_cm.total;
            const uint32_t elapsed = now - phase_start_ms;

            if (last_draw_ms == 0 || now - last_draw_ms >= 200) {
                ui::draw_running(calibrating, done, total, elapsed);
                flush_display();
                last_draw_ms = now;
            }
            if (last_log_ms == 0 || now - last_log_ms >= 1000) {
                std::printf("COREMARK: %s iter=%lu/%lu elapsed_ms=%lu\n",
                            calibrating ? "calibrating" : "progress",
                            static_cast<unsigned long>(done),
                            static_cast<unsigned long>(total),
                            static_cast<unsigned long>(elapsed));
                last_log_ms = now;
            }
        } else if (phase == kPhaseDone && !result_drawn) {
            ui::draw_result(g_cm.result_iterations, g_cm.result_ticks_ms, g_cm.result_errors);
            flush_display();
            std::printf("COREMARK: display done\n");
            result_drawn = true;
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

}  // namespace

// Weak hooks called by the CoreMark component.
extern "C" void coremark_iteration_hook(unsigned int done, unsigned int total, int calibrating)
{
    g_cm.done = done;
    g_cm.total = total;
    g_cm.phase = calibrating ? kPhaseCalibrating : kPhaseRunning;
}

extern "C" void coremark_result_hook(unsigned int iterations, unsigned int ticks, int errors)
{
    g_cm.result_iterations = iterations;
    g_cm.result_ticks_ms = ticks;
    g_cm.result_errors = errors;
    std::printf("COREMARK: result iterations=%lu time_ms=%lu score=%.2f errors=%d\n",
                static_cast<unsigned long>(iterations), static_cast<unsigned long>(ticks),
                coremark_score(iterations, ticks), errors);
    g_cm.phase = kPhaseDone;
}

extern "C" void app_main(void)
{
    std::printf("STAGE: boot\n");

    const esp_err_t err = lcd::init();
    if (err != ESP_OK) {
        std::printf("ERROR: lcd init failed: %d\n", static_cast<int>(err));
        for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    ui::draw_boot();
    flush_display();
    std::printf("STAGE: display ready\n");

    const BaseType_t ok =
        xTaskCreatePinnedToCore(ui_task, "coremark_ui", 6144, nullptr, 2, nullptr, 1);
    if (ok != pdPASS) {
        std::printf("ERROR: ui task failed\n");
        for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    }

    std::printf("COREMARK: start\n");
    std::printf("Running coremark...\n");
    coremark_main();
    std::printf("COREMARK: benchmark done\n");

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
