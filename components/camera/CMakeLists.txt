idf_component_register(SRCS "camera.c"
                            "video.c"
                            "mp4.c"
                            "sensor_init.c"
                    INCLUDE_DIRS "include"
                    PRIV_REQUIRES esp_driver_cam
                                  esp_driver_i2c
                                  esp_hw_support
                                  esp_driver_isp
                                  esp_h264
                                  esp_timer
                                  file_manager
                                  esp_cam_sensor)
