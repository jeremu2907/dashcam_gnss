idf_component_register(SRCS "oled.c" "screen.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_driver_i2c camera nmea_feed)
