#include "storage.hpp"

#include <cstdint>
#include <cstdio>
#include <dirent.h>

#include "board.hpp"
#include "driver/sdmmc_host.h"
#include "esp_vfs_fat.h"

namespace storage {
namespace {

constexpr const char *kMountPoint = "/sdcard";

void list_root()
{
    DIR *dir = opendir(kMountPoint);
    if (dir == nullptr) {
        std::printf("SD: could not list %s\n", kMountPoint);
        return;
    }
    while (struct dirent *entry = readdir(dir)) {
        if (entry->d_name[0] == '.') {
            continue;
        }
        std::printf("SD: file %s\n", entry->d_name);
    }
    closedir(dir);
}

}  // namespace

esp_err_t init()
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_1;

    // The ES3C28P wires the microSD socket to the SDIO pins of the board's
    // IO table. The slot has no card-detect pin.
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.clk = static_cast<gpio_num_t>(board::SD_CLK);
    slot.cmd = static_cast<gpio_num_t>(board::SD_CMD);
    slot.d0 = static_cast<gpio_num_t>(board::SD_D0);
    slot.d1 = static_cast<gpio_num_t>(board::SD_D1);
    slot.d2 = static_cast<gpio_num_t>(board::SD_D2);
    slot.d3 = static_cast<gpio_num_t>(board::SD_D3);
    slot.width = 4;

    // Do not format a card that fails to mount.
    esp_vfs_fat_mount_config_t mount = {};
    mount.max_files = 5;

    sdmmc_card_t *card = nullptr;
    esp_err_t err = esp_vfs_fat_sdmmc_mount(kMountPoint, &host, &slot, &mount, &card);
    if (err != ESP_OK) {
        std::printf("SD: no card (%s)\n", esp_err_to_name(err));
        return err;
    }

    const std::uint64_t bytes = static_cast<std::uint64_t>(card->csd.capacity) *
                                static_cast<std::uint64_t>(card->csd.sector_size);
    std::printf("SD: mounted %u MiB\n", static_cast<unsigned>(bytes / (1024ULL * 1024ULL)));
    list_root();
    return ESP_OK;
}

}  // namespace storage
