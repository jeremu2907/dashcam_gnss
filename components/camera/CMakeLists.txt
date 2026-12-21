idf_component_register(SRCS "camera.c"
                            "video.c"
                            "gps_overlay.c"
                            "mp4.c"
                            "clip_storage.c"
                            "stream.c"
                            "sensor_init.c"
                    INCLUDE_DIRS "include"
                    PRIV_REQUIRES esp_driver_cam
                                  esp_driver_i2c
                                  esp_hw_support
                                  esp_driver_isp
                                  esp_driver_jpeg
                                  esp_http_server
                                  esp_wifi
                                  esp_event
                                  esp_netif
                                  nvs_flash
                                  esp_h264
                                  esp_timer
                                  fatfs
                                  file_manager
                                  nmea_feed
                                  esp_cam_sensor)

set_source_files_properties(stream.c gps_overlay.c PROPERTIES COMPILE_OPTIONS "-O3")
