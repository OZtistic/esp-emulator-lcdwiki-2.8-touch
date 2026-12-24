#include "ui.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "lcd.hpp"
#include "state.hpp"

namespace ui {
namespace {

constexpr uint16_t kBg = lcd::rgb565(8, 12, 24);
constexpr uint16_t kRule = lcd::rgb565(40, 58, 90);
constexpr uint16_t kTitle = lcd::rgb565(80, 200, 255);
constexpr uint16_t kWhite = lcd::rgb565(240, 244, 250);
constexpr uint16_t kDim = lcd::rgb565(130, 150, 180);
constexpr uint16_t kBarBack = lcd::rgb565(28, 40, 64);
constexpr uint16_t kBar = lcd::rgb565(0, 180, 255);
constexpr uint16_t kAmber = lcd::rgb565(255, 190, 40);
constexpr uint16_t kGreen = lcd::rgb565(0, 220, 120);
constexpr uint16_t kRed = lcd::rgb565(255, 70, 70);

void draw_header()
{
    lcd::fill_screen(kBg);
    lcd::draw_text_centered(14, "COREMARK 1.0", kTitle, 2);
    lcd::draw_text_centered(42, "ESP32-S3 240 MHZ", kDim, 1);
    lcd::fill_rect(16, 58, 223, 59, kRule);
}

void format_time_line(char* line, std::size_t len, uint32_t ms)
{
    std::snprintf(line, len, "TIME %lu.%02lu S",
                  static_cast<unsigned long>(ms / 1000),
                  static_cast<unsigned long>((ms % 1000) / 10));
}

void draw_progress_bar(uint32_t done, uint32_t total, bool calibrating)
{
    constexpr int x0 = 20;
    constexpr int y0 = 160;
    constexpr int x1 = 219;
    constexpr int y1 = 196;
    lcd::fill_rect(x0, y0, x1, y1, kBarBack);
    lcd::draw_rect(x0, y0, x1, y1, kRule);
    constexpr int innerW = x1 - x0 - 3;  // 22..217
    uint32_t filled = 0;
    if (total > 0) {
        uint64_t scaled = static_cast<uint64_t>(done) * innerW / total;
        if (scaled > static_cast<uint64_t>(innerW)) scaled = innerW;
        filled = static_cast<uint32_t>(scaled);
    }
    if (filled > 0) {
        lcd::fill_rect(x0 + 2, y0 + 2, x0 + 1 + static_cast<int>(filled), y1 - 2,
                       calibrating ? kAmber : kBar);
    }
}

}  // namespace

void draw_boot()
{
    draw_header();
    lcd::draw_text_centered(140, "STARTING...", kWhite, 2);
}

void draw_running(bool calibrating, uint32_t done, uint32_t total, uint32_t elapsed_ms)
{
    draw_header();
    if (calibrating) {
        lcd::draw_text_centered(88, "CALIBRATING", kAmber, 2);
    } else {
        lcd::draw_text_centered(84, "RUNNING", kBar, 3);
    }

    char line[40];
    std::snprintf(line, sizeof(line), "ITER %lu / %lu",
                  static_cast<unsigned long>(done), static_cast<unsigned long>(total));
    lcd::draw_text_centered(126, line, kWhite, 2);

    draw_progress_bar(done, total, calibrating);

    unsigned percent =
        total > 0 ? static_cast<unsigned>((static_cast<uint64_t>(done) * 100) / total) : 0;
    if (percent > 100) percent = 100;
    std::snprintf(line, sizeof(line), "%u%%", percent);
    lcd::draw_text_centered(212, line, calibrating ? kAmber : kTitle, 3);

    format_time_line(line, sizeof(line), elapsed_ms);
    lcd::draw_text_centered(256, line, kWhite, 2);

    lcd::draw_text_centered(296, "WATCH THE UART LOG", kDim, 1);
}

void draw_result(uint32_t iterations, uint32_t ticks_ms, int errors)
{
    draw_header();
    lcd::draw_text_centered(82, "RESULT", kDim, 2);
    lcd::draw_text_centered(110, "SCORE", kDim, 1);

    char line[40];
    std::snprintf(line, sizeof(line), "%.2f", coremark_score(iterations, ticks_ms));
    int scale = 4;
    while (scale > 1 && lcd::text_width(line, scale) > 200) --scale;
    lcd::draw_text_centered(128, line, kWhite, scale);

    lcd::draw_text_centered(176, errors == 0 ? "PASS" : "FAIL",
                            errors == 0 ? kGreen : kRed, 3);

    std::snprintf(line, sizeof(line), "ITER %lu", static_cast<unsigned long>(iterations));
    lcd::draw_text_centered(216, line, kWhite, 2);

    format_time_line(line, sizeof(line), ticks_ms);
    lcd::draw_text_centered(240, line, kWhite, 2);

    std::snprintf(line, sizeof(line), "ERRORS %d", errors);
    lcd::draw_text_centered(264, line, errors == 0 ? kDim : kRed, 2);

    lcd::draw_text_centered(296, "SEE UART LOG", kDim, 1);
}

}  // namespace ui
