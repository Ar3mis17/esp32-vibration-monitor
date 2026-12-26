idf_component_register(
    SRCS main.c vib.c screen.c mpu6050.c ssd1306.c web.c record.c
    INCLUDE_DIRS .
    PRIV_REQUIRES esp_driver_i2c esp_driver_gpio esp_driver_uart esp_timer esp_wifi esp_netif
                  esp_event esp_http_server nvs_flash bootloader_support
    EMBED_TXTFILES index.html)
