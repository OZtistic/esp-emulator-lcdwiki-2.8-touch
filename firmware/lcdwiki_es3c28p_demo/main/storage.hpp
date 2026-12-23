#pragma once

#include "esp_err.h"

namespace storage {

// Mount the microSD card's FAT filesystem on /sdcard over the SDMMC host
// (slot 1, 4-bit bus). On success, print the card size and the files in the
// root folder. Return an error when no card answers or mounting fails.
esp_err_t init();

}  // namespace storage
