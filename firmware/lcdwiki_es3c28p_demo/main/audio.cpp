#include "audio.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "board.hpp"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace audio {
namespace {

constexpr uint32_t kRate = 16000;
// 32-bit stereo slots: the ES8311 takes the left slot, as the emulator's
// codec part reads it.
constexpr int kBlockFrames = 256;

i2c_master_dev_handle_t s_codec = nullptr;
i2s_chan_handle_t s_tx = nullptr;

esp_err_t codec_write(uint8_t reg, uint8_t value)
{
    uint8_t buf[2] = {reg, value};
    return i2c_master_transmit(s_codec, buf, sizeof(buf), 100);
}

esp_err_t set_amplifier(bool on)
{
    // FM8002E pin 1 is SHUTDOWN: low enables the amplifier.
    return gpio_set_level(static_cast<gpio_num_t>(board::PA_ENABLE), on ? 0 : 1);
}

}  // namespace

esp_err_t init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address = board::CODEC_ADDR;
    cfg.scl_speed_hz = 100 * 1000;
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &s_codec);
    if (err != ESP_OK) return err;

    // Minimal ES8311 setup: reset, then unmute the DAC at 0 dB.
    err = codec_write(0x00, 0x80);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(20));
    err = codec_write(0x00, 0x00);
    if (err != ESP_OK) return err;
    err = codec_write(0x31, 0x00);  // DAC unmuted
    if (err != ESP_OK) return err;
    err = codec_write(0x32, 0xBF);  // DAC volume 0 dB
    if (err != ESP_OK) return err;

    // Amplifier enable, off until a tone plays.
    gpio_config_t pa = {};
    pa.pin_bit_mask = 1ULL << board::PA_ENABLE;
    pa.mode = GPIO_MODE_OUTPUT;
    err = gpio_config(&pa);
    if (err != ESP_OK) return err;
    err = set_amplifier(false);
    if (err != ESP_OK) return err;

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    err = i2s_new_channel(&chan_cfg, &s_tx, nullptr);
    if (err != ESP_OK) return err;

    i2s_std_config_t std_cfg = {};
    std_cfg.clk_cfg = i2s_std_clk_config_t I2S_STD_CLK_DEFAULT_CONFIG(kRate);
    std_cfg.slot_cfg = i2s_std_slot_config_t I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
    std_cfg.gpio_cfg.mclk = static_cast<gpio_num_t>(board::I2S_MCLK);
    std_cfg.gpio_cfg.bclk = static_cast<gpio_num_t>(board::I2S_BCLK);
    std_cfg.gpio_cfg.ws = static_cast<gpio_num_t>(board::I2S_LRCK);
    std_cfg.gpio_cfg.dout = static_cast<gpio_num_t>(board::I2S_DOUT);
    std_cfg.gpio_cfg.din = static_cast<gpio_num_t>(board::I2S_DIN);
    err = i2s_channel_init_std_mode(s_tx, &std_cfg);
    if (err != ESP_OK) return err;
    return i2s_channel_enable(s_tx);
}

esp_err_t play_tone(uint32_t hz, uint32_t ms)
{
    esp_err_t err = set_amplifier(true);
    if (err != ESP_OK) return err;

    const uint32_t total = kRate * ms / 1000;
    constexpr double kTwoPi = 6.28318530717958647692;
    constexpr double kAmplitude = 6000.0;
    // Static, so the 2 KB block does not sit on the main task stack.
    static int32_t block[kBlockFrames * 2];

    for (uint32_t done = 0; done < total;) {
        uint32_t n = total - done;
        if (n > kBlockFrames) n = kBlockFrames;
        for (uint32_t i = 0; i < n; ++i) {
            double phase = kTwoPi * static_cast<double>(hz) * static_cast<double>(done + i) / static_cast<double>(kRate);
            int32_t sample = static_cast<int32_t>(std::sin(phase) * kAmplitude);
            int32_t slot = sample << 16;  // left-aligned in a 32-bit slot
            block[2 * i] = slot;
            block[2 * i + 1] = slot;
        }
        std::size_t written = 0;
        err = i2s_channel_write(s_tx, block, n * 2 * sizeof(int32_t), &written, pdMS_TO_TICKS(1000));
        if (err != ESP_OK) return err;
        done += n;
    }

    // Silence for one block so the last samples leave the DMA buffers, then
    // switch the amplifier off.
    for (int32_t &v : block) v = 0;
    std::size_t written = 0;
    err = i2s_channel_write(s_tx, block, sizeof(block), &written, pdMS_TO_TICKS(1000));
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(20));
    return set_amplifier(false);
}

}  // namespace audio
