#include "battery.hpp"

#include "board.hpp"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"

namespace battery {
namespace {

constexpr adc_atten_t kAtten = ADC_ATTEN_DB_12;

adc_oneshot_unit_handle_t s_adc = nullptr;
adc_cali_handle_t s_cali = nullptr;
adc_channel_t s_chan = ADC_CHANNEL_0;

}  // namespace

esp_err_t init()
{
    adc_unit_t unit = ADC_UNIT_1;
    esp_err_t err = adc_oneshot_io_to_channel(board::BATTERY_ADC, &unit, &s_chan);
    if (err != ESP_OK) {
        return err;
    }

    adc_oneshot_unit_init_cfg_t unit_cfg = {};
    unit_cfg.unit_id = unit;
    err = adc_oneshot_new_unit(&unit_cfg, &s_adc);
    if (err != ESP_OK) {
        return err;
    }

    adc_oneshot_chan_cfg_t chan_cfg = {};
    chan_cfg.atten = kAtten;
    chan_cfg.bitwidth = ADC_BITWIDTH_DEFAULT;
    err = adc_oneshot_config_channel(s_adc, s_chan, &chan_cfg);
    if (err != ESP_OK) {
        return err;
    }

#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cali = {};
    cali.unit_id = unit;
    cali.chan = s_chan;
    cali.atten = kAtten;
    cali.bitwidth = ADC_BITWIDTH_DEFAULT;
    return adc_cali_create_scheme_curve_fitting(&cali, &s_cali);
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t read(uint32_t &adc_mv, uint32_t &battery_mv)
{
    int mv = 0;
    esp_err_t err = adc_oneshot_get_calibrated_result(s_adc, s_cali, s_chan, &mv);
    if (err != ESP_OK) {
        return err;
    }
    adc_mv = static_cast<uint32_t>(mv);
    battery_mv = adc_mv * board::BATTERY_DIVIDER;
    return ESP_OK;
}

}  // namespace battery
