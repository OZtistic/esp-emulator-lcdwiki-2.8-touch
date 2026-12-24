#include "screens.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "lcd.hpp"

// The embedded screen blob, made by scripts/make-screens-data.py.
extern const uint8_t screens_bin_start[] asm("_binary_screens_bin_start");
extern const uint8_t screens_bin_end[] asm("_binary_screens_bin_end");

namespace screens {
namespace {

struct Screen {
    const char *name;
    unsigned offset;
    unsigned size;
};

#include "screens_data.inc"

}  // namespace

int count()
{
    return kScreenCount;
}

esp_err_t show(int index)
{
    if (index < 0 || index >= kScreenCount) return ESP_ERR_INVALID_ARG;
    const Screen &screen = kScreens[index];
    const std::size_t total = static_cast<std::size_t>(screens_bin_end - screens_bin_start);
    if (static_cast<std::size_t>(screen.offset) + screen.size > total) {
        return ESP_ERR_INVALID_SIZE;
    }
    esp_err_t err = lcd::show_rgb565(screens_bin_start + screen.offset, screen.size);
    if (err != ESP_OK) return err;
    std::printf("SCREEN: %d/%d %s\n", index + 1, kScreenCount, screen.name);
    return ESP_OK;
}

}  // namespace screens
