idf_component_register(SRCS "file_manager.c" "sd_card.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_driver_sdmmc sdmmc fatfs nmea_feed)
