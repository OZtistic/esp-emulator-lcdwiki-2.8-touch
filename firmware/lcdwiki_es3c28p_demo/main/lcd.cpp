#include "lcd.hpp"

#include <cstddef>
#include <cstdint>

#include "board.hpp"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_io.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace lcd {
namespace {

constexpr int W = 240;
constexpr int H = 320;

// Native portrait RGB565 frame buffer, rows top to bottom. The ILI9341 takes
// the high byte of each pixel first on SPI, so pixels are stored byte-swapped.
uint16_t s_fb[W * H];
esp_lcd_panel_io_handle_t s_io = nullptr;
SemaphoreHandle_t s_done = nullptr;

bool on_color_done(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(ctx), &woken);
    return woken == pdTRUE;
}

esp_err_t send_cmd(uint8_t cmd, const uint8_t *data = nullptr, std::size_t len = 0)
{
    return esp_lcd_panel_io_tx_param(s_io, cmd, data, len);
}

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return static_cast<uint16_t>((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3);
}

void fill_rect(int x0, int y0, int x1, int y1, uint16_t colour)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= W) x1 = W - 1;
    if (y1 >= H) y1 = H - 1;
    const uint16_t wire = static_cast<uint16_t>((colour >> 8) | (colour << 8));
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            s_fb[y * W + x] = wire;
        }
    }
}

// The ILI9341V init list from docs/ILI9341V_Init.txt (2.8" IPS).
struct InitCmd {
    uint8_t cmd;
    uint8_t len;
    uint8_t data[15];
};

const InitCmd kInit[] = {
    {0xCF, 3, {0x00, 0xC1, 0x30}},
    {0xED, 4, {0x64, 0x03, 0x12, 0x81}},
    {0xE8, 3, {0x85, 0x00, 0x78}},
    {0xCB, 5, {0x39, 0x2C, 0x00, 0x34, 0x02}},
    {0xF7, 1, {0x20}},
    {0xEA, 2, {0x00, 0x00}},
    {0xC0, 1, {0x13}},
    {0xC1, 1, {0x13}},
    {0xC5, 2, {0x22, 0x35}},
    {0xC7, 1, {0xBD}},
    {0x21, 0, {}},  // display inversion on (vendor init)
    {0x36, 1, {0x08}},  // MADCTL: BGR, portrait
    {0xB6, 2, {0x0A, 0xA2}},
    {0x3A, 1, {0x55}},  // RGB565
    {0xF6, 2, {0x01, 0x30}},
    {0xB1, 2, {0x00, 0x1B}},
    {0xF2, 1, {0x00}},
    {0x26, 1, {0x01}},
    {0xE0, 15, {0x0F, 0x35, 0x31, 0x0B, 0x0E, 0x06, 0x49, 0xA7, 0x33, 0x07, 0x0F, 0x03, 0x0C, 0x0A, 0x00}},
    {0xE1, 15, {0x00, 0x0A, 0x0F, 0x04, 0x11, 0x08, 0x36, 0x58, 0x4D, 0x07, 0x10, 0x0C, 0x32, 0x34, 0x0F}},
};

}  // namespace

esp_err_t init()
{
    // Backlight off while the panel is set up.
    gpio_config_t bl = {};
    bl.pin_bit_mask = 1ULL << board::LCD_BL;
    bl.mode = GPIO_MODE_OUTPUT;
    esp_err_t err = gpio_config(&bl);
    if (err != ESP_OK) return err;
    gpio_set_level(static_cast<gpio_num_t>(board::LCD_BL), 0);

    spi_bus_config_t bus = {};
    bus.mosi_io_num = board::LCD_MOSI;
    bus.miso_io_num = board::LCD_MISO;
    bus.sclk_io_num = board::LCD_SCK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = W * H * 2;
    err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) return err;

    s_done = xSemaphoreCreateBinary();
    if (s_done == nullptr) return ESP_ERR_NO_MEM;

    esp_lcd_panel_io_spi_config_t io = {};
    io.cs_gpio_num = static_cast<gpio_num_t>(board::LCD_CS);
    io.dc_gpio_num = static_cast<gpio_num_t>(board::LCD_DC);
    io.spi_mode = 0;
    io.pclk_hz = 40 * 1000 * 1000;
    io.trans_queue_depth = 10;
    io.lcd_cmd_bits = 8;
    io.lcd_param_bits = 8;
    io.on_color_trans_done = on_color_done;
    io.user_ctx = s_done;
    err = esp_lcd_new_panel_io_spi(static_cast<esp_lcd_spi_bus_handle_t>(SPI2_HOST), &io, &s_io);
    if (err != ESP_OK) return err;

    // Software reset, then the vendor init list.
    err = send_cmd(0x01);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(120));

    for (const InitCmd &c : kInit) {
        err = send_cmd(c.cmd, c.data, c.len);
        if (err != ESP_OK) return err;
    }

    // Sleep out, wait, display on.
    err = send_cmd(0x11);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(120));
    err = send_cmd(0x29);
    if (err != ESP_OK) return err;

    // Backlight on.
    gpio_set_level(static_cast<gpio_num_t>(board::LCD_BL), 1);
    vTaskDelay(pdMS_TO_TICKS(20));
    return ESP_OK;
}

void draw_test_pattern()
{
    fill_rect(0, 0, W - 1, H - 1, 0x0000);
    static constexpr uint16_t kColours[] = {
        rgb565(255, 0, 0),   rgb565(255, 128, 0), rgb565(255, 255, 0),
        rgb565(0, 255, 0),   rgb565(0, 255, 255), rgb565(0, 0, 255),
        rgb565(255, 0, 255), rgb565(255, 255, 255),
    };
    constexpr int kCount = static_cast<int>(sizeof(kColours) / sizeof(kColours[0]));
    for (int i = 0; i < kCount; ++i) {
        int x0 = i * W / kCount;
        int x1 = (i + 1) * W / kCount - 1;
        fill_rect(x0, 0, x1, H - 1, kColours[i]);
    }
    // White border.
    fill_rect(0, 0, W - 1, 2, 0xFFFF);
    fill_rect(0, H - 3, W - 1, H - 1, 0xFFFF);
    fill_rect(0, 0, 2, H - 1, 0xFFFF);
    fill_rect(W - 3, 0, W - 1, H - 1, 0xFFFF);
}

void draw_marker(int x, int y)
{
    fill_rect(x - 7, y - 7, x + 7, y + 7, 0x0000);
    fill_rect(x - 5, y - 5, x + 5, y + 5, 0xFFFF);
    fill_rect(x - 3, y - 3, x + 3, y + 3, 0x0000);
    fill_rect(x - 1, y - 1, x + 1, y + 1, 0xFFFF);
}

esp_err_t flush()
{
    xSemaphoreTake(s_done, 0);
    esp_err_t err = esp_lcd_panel_io_tx_color(s_io, 0x2C, s_fb, sizeof(s_fb));
    if (err != ESP_OK) return err;
    if (xSemaphoreTake(s_done, pdMS_TO_TICKS(2000)) != pdTRUE) return ESP_ERR_TIMEOUT;
    return ESP_OK;
}

}  // namespace lcd
