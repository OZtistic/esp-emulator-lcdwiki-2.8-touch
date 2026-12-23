#include "led.hpp"

#include <cstddef>
#include <cstdint>

#include "board.hpp"
#include "driver/rmt_tx.h"

namespace led {
namespace {

// 10 MHz: one tick is 100 ns. WS2812B: T0H 400 ns, T0L 800 ns; T1H 800 ns,
// T1L 400 ns; a low of 120 us latches the frame.
constexpr uint32_t kResolutionHz = 10 * 1000 * 1000;
constexpr uint32_t kT0H = 4;
constexpr uint32_t kT0L = 8;
constexpr uint32_t kT1H = 8;
constexpr uint32_t kT1L = 4;
constexpr uint32_t kResetTicks = 600;

rmt_channel_handle_t s_chan = nullptr;
rmt_encoder_handle_t s_encoder = nullptr;
rmt_symbol_word_t s_symbols[24 + 1];

}  // namespace

esp_err_t init()
{
    rmt_tx_channel_config_t cfg = {};
    cfg.gpio_num = static_cast<gpio_num_t>(board::RGB_LED);
    cfg.clk_src = RMT_CLK_SRC_DEFAULT;
    cfg.resolution_hz = kResolutionHz;
    cfg.mem_block_symbols = 64;
    cfg.trans_queue_depth = 4;
    esp_err_t err = rmt_new_tx_channel(&cfg, &s_chan);
    if (err != ESP_OK) return err;

    rmt_copy_encoder_config_t enc_cfg = {};
    err = rmt_new_copy_encoder(&enc_cfg, &s_encoder);
    if (err != ESP_OK) return err;
    return rmt_enable(s_chan);
}

esp_err_t set_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    const uint8_t grb[3] = {g, r, b};
    std::size_t k = 0;
    for (uint8_t byte : grb) {
        for (int bit = 7; bit >= 0; --bit) {
            bool one = (byte >> bit) & 1;
            rmt_symbol_word_t sym = {};
            sym.level0 = 1;
            sym.duration0 = one ? kT1H : kT0H;
            sym.level1 = 0;
            sym.duration1 = one ? kT1L : kT0L;
            s_symbols[k++] = sym;
        }
    }
    rmt_symbol_word_t reset = {};
    reset.level0 = 0;
    reset.duration0 = kResetTicks;
    reset.level1 = 0;
    reset.duration1 = kResetTicks;
    s_symbols[k++] = reset;

    rmt_transmit_config_t tx = {};
    tx.loop_count = 0;
    esp_err_t err = rmt_transmit(s_chan, s_encoder, s_symbols, k * sizeof(s_symbols[0]), &tx);
    if (err != ESP_OK) return err;
    return rmt_tx_wait_all_done(s_chan, 1000);
}

}  // namespace led
