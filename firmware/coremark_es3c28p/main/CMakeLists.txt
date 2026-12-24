idf_component_register(
    SRCS "main.cpp" "lcd.cpp" "ui.cpp"
    INCLUDE_DIRS "."
    REQUIRES esp_lcd esp_driver_spi esp_driver_gpio esp_timer coremark
)
