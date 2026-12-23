idf_component_register(
    SRCS "main.cpp" "lcd.cpp" "touch.cpp" "audio.cpp" "led.cpp" "storage.cpp" "battery.cpp"
    INCLUDE_DIRS "."
    REQUIRES esp_lcd esp_driver_spi esp_driver_i2c esp_driver_i2s esp_driver_rmt esp_driver_gpio esp_driver_sdmmc fatfs esp_adc
)
