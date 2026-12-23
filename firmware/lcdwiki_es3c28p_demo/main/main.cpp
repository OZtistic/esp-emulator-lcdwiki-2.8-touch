// LCDWIKI 2.8inch IPS ESP32-S3 display (ES3C28P) bring-up demo.
//
// Order of work, printed as STAGE lines so the emulator can match them:
//   display -> touch -> audio -> led -> tone -> sd -> battery -> ready
// Then it polls the touch panel, draws a marker where a finger is, and
// prints TOUCH lines. It reads the battery every 5 s and prints a BATTERY
// line when the voltage changes.

#include <cstdint>
#include <cstdio>

#include "audio.hpp"
#include "battery.hpp"
#include "board.hpp"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lcd.hpp"
#include "led.hpp"
#include "storage.hpp"
#include "touch.hpp"

namespace {

i2c_master_bus_handle_t s_bus = nullptr;

esp_err_t init_i2c()
{
    i2c_master_bus_config_t cfg = {};
    cfg.i2c_port = I2C_NUM_0;
    cfg.sda_io_num = static_cast<gpio_num_t>(board::I2C_SDA);
    cfg.scl_io_num = static_cast<gpio_num_t>(board::I2C_SCL);
    cfg.clk_source = I2C_CLK_SRC_DEFAULT;
    cfg.glitch_ignore_cnt = 7;
    cfg.flags.enable_internal_pullup = true;
    return i2c_new_master_bus(&cfg, &s_bus);
}

void print_battery(uint32_t adc_mv, uint32_t battery_mv)
{
    std::printf("BATTERY: adc_mv=%u battery_mv=%u\n",
                static_cast<unsigned>(adc_mv), static_cast<unsigned>(battery_mv));
}

}  // namespace

extern "C" void app_main(void)
{
    std::printf("STAGE: boot\n");

    ESP_ERROR_CHECK(init_i2c());

    ESP_ERROR_CHECK(lcd::init());
    lcd::draw_test_pattern();
    ESP_ERROR_CHECK(lcd::flush());
    std::printf("STAGE: display ready\n");

    ESP_ERROR_CHECK(touch::init(s_bus));
    std::printf("STAGE: touch ready\n");

    ESP_ERROR_CHECK(audio::init(s_bus));
    std::printf("STAGE: audio ready\n");

    ESP_ERROR_CHECK(led::init());
    std::printf("STAGE: led ready\n");

    ESP_ERROR_CHECK(led::set_rgb(0, 16, 0));
    std::printf("STAGE: led set\n");

    ESP_ERROR_CHECK(audio::play_melody());
    std::printf("STAGE: tone done\n");

    if (storage::init() == ESP_OK) {
        std::printf("STAGE: sd ready\n");
    }

    ESP_ERROR_CHECK(battery::init());
    uint32_t adc_mv = 0;
    uint32_t battery_mv = 0;
    ESP_ERROR_CHECK(battery::read(adc_mv, battery_mv));
    print_battery(adc_mv, battery_mv);
    std::printf("STAGE: battery ready\n");

    std::printf("STAGE: ready\n");

    bool was_touched = false;
    uint16_t last_x = 0;
    uint16_t last_y = 0;
    TickType_t last_battery = xTaskGetTickCount();
    const auto flush_marker = [](int x, int y) {
        if (lcd::flush_marker(x, y) != ESP_OK) {
            std::printf("ERROR: display flush failed\n");
        }
    };

    for (;;) {
        bool touched = false;
        uint16_t x = 0;
        uint16_t y = 0;
        if (touch::read(touched, x, y) == ESP_OK) {
            if (touched && (!was_touched || x != last_x || y != last_y)) {
                std::printf("TOUCH: x=%u y=%u\n", static_cast<unsigned>(x), static_cast<unsigned>(y));
                if (was_touched) {
                    lcd::restore_marker(last_x, last_y);
                    flush_marker(last_x, last_y);
                }
                lcd::draw_marker(x, y);
                flush_marker(x, y);
                was_touched = true;
                last_x = x;
                last_y = y;
            } else if (!touched && was_touched) {
                std::printf("TOUCH: released\n");
                lcd::restore_marker(last_x, last_y);
                flush_marker(last_x, last_y);
                was_touched = false;
            }
        }

        TickType_t now = xTaskGetTickCount();
        if (now - last_battery >= pdMS_TO_TICKS(5000)) {
            last_battery = now;
            uint32_t new_adc_mv = 0;
            uint32_t new_battery_mv = 0;
            if (battery::read(new_adc_mv, new_battery_mv) == ESP_OK && new_battery_mv != battery_mv) {
                battery_mv = new_battery_mv;
                print_battery(new_adc_mv, battery_mv);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
