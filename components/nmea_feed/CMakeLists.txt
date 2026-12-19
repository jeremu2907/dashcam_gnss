idf_component_register(SRCS "nmea_feed.c"
                            "nmea_helper.c"
                            "gps_data.c"
                            "usb_gps.c"
                    INCLUDE_DIRS "include"
                                 ".."
                    PRIV_REQUIRES esp_timer espressif__usb)
