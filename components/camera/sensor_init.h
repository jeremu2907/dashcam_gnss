#pragma once

#include "driver/i2c_master.h"
#include "esp_cam_sensor.h"

typedef struct
{
    i2c_master_bus_handle_t bus;
    esp_sccb_io_handle_t sccb;
    esp_cam_sensor_device_t *device;
} sensor_handle_t;

void sensor_init(sensor_handle_t *sensor);
void sensor_set_stream(sensor_handle_t *sensor, bool enabled);
void sensor_deinit(sensor_handle_t *sensor);
