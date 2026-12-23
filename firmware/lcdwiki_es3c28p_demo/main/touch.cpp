#include "touch.hpp"

#include <cstdint>

#include "board.hpp"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace touch {
namespace {

constexpr uint8_t kRegTdStatus = 0x02;

i2c_master_dev_handle_t s_dev = nullptr;

}  // namespace

esp_err_t init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address = board::TOUCH_ADDR;
    cfg.scl_speed_hz = 400 * 1000;
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &s_dev);
    if (err != ESP_OK) return err;

    // Reset pulse: low 10 ms, then high, then wait for the controller.
    gpio_config_t rst = {};
    rst.pin_bit_mask = 1ULL << board::TOUCH_RST;
    rst.mode = GPIO_MODE_OUTPUT;
    err = gpio_config(&rst);
    if (err != ESP_OK) return err;
    gpio_set_level(static_cast<gpio_num_t>(board::TOUCH_RST), 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(static_cast<gpio_num_t>(board::TOUCH_RST), 1);
    vTaskDelay(pdMS_TO_TICKS(300));
    return ESP_OK;
}

esp_err_t read(bool &touched, uint16_t &x, uint16_t &y)
{
    touched = false;
    x = 0;
    y = 0;

    // Read TD_STATUS, P1_XH, P1_XL, P1_YH and P1_YL in one transfer, so a
    // finger that lifts between two reads cannot give a count with an empty
    // point (0, 0).
    uint8_t report[5] = {};
    uint8_t reg = kRegTdStatus;
    esp_err_t err = i2c_master_transmit_receive(s_dev, &reg, 1, report, sizeof(report), 100);
    if (err != ESP_OK) return err;
    if ((report[0] & 0x0F) == 0) return ESP_OK;

    uint16_t tx = static_cast<uint16_t>((report[1] & 0x0F) << 8 | report[2]);
    uint16_t ty = static_cast<uint16_t>((report[3] & 0x0F) << 8 | report[4]);
    if (tx >= 240) tx = 239;
    if (ty >= 320) ty = 319;
    x = tx;
    y = ty;
    touched = true;
    return ESP_OK;
}

}  // namespace touch
