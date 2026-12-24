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
// ES8311 ADC serial port (0x0A): 32-bit I2S data, plus bit 6 to mute it.
constexpr uint8_t kAdcSdp = 0x10;
constexpr uint8_t kAdcMute = 0x40;

// Full ES8311 setup from Espressif's esp_codec_dev ES8311 driver, for:
// - slave I2S, MCLK from the MCLK pin (4.096 MHz = 256 x 16 kHz)
// - 32-bit I2S words
// - DAC playback at 0 dB
// - ADC and microphone on, with the ADC serial output muted
// The firmware starts the I2S clocks before this sequence so the codec has
// MCLK and BCLK during power-up.
struct RegisterWrite {
    uint8_t reg;
    uint8_t value;
};

constexpr RegisterWrite kCodecSetup[] = {
    {0x00, 0x00},  // release reset, power-up state machine off
    {0x00, 0x80},  // power-on command, slave mode
    {0x0D, 0xFA},  // power down analog blocks during setup
    {0x44, 0x08},  // I2C noise immunity: the driver writes this twice on purpose
    {0x44, 0x08},
    {0x01, 0x30},  // enable MCLK and BCLK
    {0x02, 0x00},  // MCLK pre-divider 1, pre-multiplier 1
    {0x03, 0x10},  // ADC OSR 64 x Fs
    {0x16, 0x24},  // ADC gain
    {0x04, 0x10},  // DAC OSR 64 x Fs during setup
    {0x05, 0x00},  // ADC and DAC clock dividers 1
    {0x0B, 0x00},  // power-up stage A and B
    {0x0C, 0x00},  // power-up stage B and C
    {0x10, 0x1F},  // analog bias setting
    {0x11, 0x7F},  // analog reference setting
    {0x01, 0x3F},  // MCLK from MCLK pin, all clocks on
    {0x13, 0x10},  // enable output driver
    {0x1B, 0x0A},  // ADC equalizer bypass
    {0x1C, 0x6A},  // ADC DC offset cancel
    {0x44, 0x58},  // internal reference for ADC left and DAC right
    {0x09, 0x10},  // DAC serial port: left channel, 32-bit, I2S
    {0x0A, kAdcSdp | kAdcMute},  // ADC serial port: 32-bit, I2S, serial output muted
    {0x04, 0x20},  // DAC OSR 128 x Fs
    {0x07, 0x00},  // LRCK divider high byte
    {0x08, 0xFF},  // LRCK divider low byte
    {0x06, 0x03},  // BCLK divider, not inverted
    {0x17, 0xBF},  // ADC volume
    {0x0E, 0x02},  // analog PGA and ADC modulator on
    {0x12, 0x00},  // DAC on
    {0x14, 0x1A},  // analog microphone, PGA gain
    {0x0D, 0x01},  // analog circuits and references on
    {0x15, 0x40},  // ADC ramp rate
    {0x37, 0x08},  // DAC equalizer bypass
    {0x45, 0x00},  // GPIO
    {0x31, 0x00},  // DAC unmuted
    {0x32, 0xBF},  // DAC volume 0 dB
};

struct Note {
    uint16_t hz;
    uint16_t ms;
};

// A short tune in C major, about 3.8 s in total.
constexpr Note kMelody[] = {
    {523, 300}, {659, 300}, {784, 300}, {1047, 450},
    {784, 300}, {659, 300}, {784, 300}, {659, 300},
    {698, 300}, {784, 300}, {523, 600},
};

i2c_master_dev_handle_t s_codec = nullptr;
i2s_chan_handle_t s_tx = nullptr;
i2s_chan_handle_t s_rx = nullptr;

// Read the I2S receiver and throw the samples away. The microphone ADC runs
// while muted, and a receiver that nobody reads backs up and overflows its
// DMA buffers.
void rx_drain_task(void *)
{
    static int32_t rx_block[kBlockFrames * 2];
    for (;;) {
        std::size_t got = 0;
        esp_err_t err = i2s_channel_read(s_rx, rx_block, sizeof(rx_block), &got,
                                         pdMS_TO_TICKS(1000));
        if (err != ESP_OK) {
            // A timeout is normal; try again a little later.
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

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

esp_err_t set_microphone_muted(bool muted)
{
    // Keep the ADC and I2S receiver on; bit 6 mutes only the ADC serial output.
    return codec_write(0x0A, kAdcSdp | (muted ? kAdcMute : 0));
}

esp_err_t init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address = board::CODEC_ADDR;
    cfg.scl_speed_hz = 100 * 1000;
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &s_codec);
    if (err != ESP_OK) return err;

    // Amplifier enable, off until the melody plays.
    gpio_config_t pa = {};
    pa.pin_bit_mask = 1ULL << board::PA_ENABLE;
    pa.mode = GPIO_MODE_OUTPUT;
    err = gpio_config(&pa);
    if (err != ESP_OK) return err;
    err = set_amplifier(false);
    if (err != ESP_OK) return err;

    // Start the I2S clocks first: MCLK = 16 kHz x 256 = 4.096 MHz.
    // Full duplex: the receiver enables the microphone path on DIN (GPIO 6).
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    err = i2s_new_channel(&chan_cfg, &s_tx, &s_rx);
    if (err != ESP_OK) return err;

    i2s_std_config_t std_cfg = {};
    std_cfg.clk_cfg = i2s_std_clk_config_t I2S_STD_CLK_DEFAULT_CONFIG(kRate);
    std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    std_cfg.slot_cfg = i2s_std_slot_config_t I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
    std_cfg.gpio_cfg.mclk = static_cast<gpio_num_t>(board::I2S_MCLK);
    std_cfg.gpio_cfg.bclk = static_cast<gpio_num_t>(board::I2S_BCLK);
    std_cfg.gpio_cfg.ws = static_cast<gpio_num_t>(board::I2S_LRCK);
    std_cfg.gpio_cfg.dout = static_cast<gpio_num_t>(board::I2S_DOUT);
    std_cfg.gpio_cfg.din = static_cast<gpio_num_t>(board::I2S_DIN);
    err = i2s_channel_init_std_mode(s_tx, &std_cfg);
    if (err != ESP_OK) return err;
    err = i2s_channel_init_std_mode(s_rx, &std_cfg);
    if (err != ESP_OK) return err;
    err = i2s_channel_enable(s_tx);
    if (err != ESP_OK) return err;
    err = i2s_channel_enable(s_rx);
    if (err != ESP_OK) return err;
    // Keep the receiver drained for as long as it runs.
    if (xTaskCreate(rx_drain_task, "audio_rx", 2048, nullptr, 5, nullptr) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    // Reset the codec, then write the full clock and analog setup.
    err = codec_write(0x00, 0x1F);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(20));
    for (const RegisterWrite &w : kCodecSetup) {
        err = codec_write(w.reg, w.value);
        if (err != ESP_OK) return err;
    }
    // Let the analog outputs settle before the melody.
    vTaskDelay(pdMS_TO_TICKS(20));
    return ESP_OK;
}

esp_err_t play_melody()
{
    esp_err_t err = set_amplifier(true);
    if (err != ESP_OK) return err;

    constexpr double kTwoPi = 6.28318530717958647692;
    constexpr double kAmplitude = 6000.0;
    constexpr uint32_t kFadeFrames = kRate * 8 / 1000;
    // Static, so the 2 KB block does not sit on the main task stack.
    static int32_t block[kBlockFrames * 2];

    for (const Note &note : kMelody) {
        const uint32_t total = kRate * note.ms / 1000;
        for (uint32_t done = 0; done < total;) {
            uint32_t n = total - done;
            if (n > kBlockFrames) n = kBlockFrames;
            for (uint32_t i = 0; i < n; ++i) {
                uint32_t pos = done + i;
                double gain = 1.0;
                if (pos < kFadeFrames) {
                    gain = static_cast<double>(pos) / kFadeFrames;
                } else if (total - pos < kFadeFrames) {
                    gain = static_cast<double>(total - 1 - pos) / kFadeFrames;
                }
                double phase = kTwoPi * static_cast<double>(note.hz) * static_cast<double>(pos) / static_cast<double>(kRate);
                int32_t sample = static_cast<int32_t>(std::sin(phase) * kAmplitude * gain);
                int32_t slot = sample << 16;  // left-aligned in a 32-bit slot
                block[2 * i] = slot;
                block[2 * i + 1] = slot;
            }
            std::size_t written = 0;
            err = i2s_channel_write(s_tx, block, n * 2 * sizeof(int32_t), &written, pdMS_TO_TICKS(1000));
            if (err != ESP_OK) break;
            done += n;
        }
        if (err != ESP_OK) break;
    }

    if (err == ESP_OK) {
        // Silence for one block so the last samples leave the DMA buffers.
        for (int32_t &v : block) v = 0;
        std::size_t written = 0;
        err = i2s_channel_write(s_tx, block, sizeof(block), &written, pdMS_TO_TICKS(1000));
        if (err == ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
    // Always switch the amplifier off, even on a write error.
    esp_err_t off_err = set_amplifier(false);
    return err != ESP_OK ? err : off_err;
}

}  // namespace audio
