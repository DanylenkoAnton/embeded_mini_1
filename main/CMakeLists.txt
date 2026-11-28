idf_component_register(SRCS "main.c"
                            "ssd1306.c"
                            "ds1307.c"
                            "bme280.c"
                            "font8x8.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_driver_i2c esp_timer)
