#include "sensor_init.h"
#include "esp_log.h"
#include "esp_sccb_i2c.h"
#include "ov5647.h"
#include "video.h"

// Retain the driver's binned RAW10 timing and open the readout window to
// the full OV5647 array. The optical black margins are excluded from output.
static void set_full_window(esp_cam_sensor_device_t *device)
{
    const esp_cam_sensor_reg_val_t window[] = {
        {0x3800, 0}, {0x3801, 0}, {0x3802, 0}, {0x3803, 0},
        {0x3804, 0x0a}, {0x3805, 0x3f}, {0x3806, 0x07}, {0x3807, 0xa3},
        {0x3808, SENSOR_WIDTH >> 8},  {0x3809, SENSOR_WIDTH & 0xff},
        {0x380a, SENSOR_HEIGHT >> 8}, {0x380b, SENSOR_HEIGHT & 0xff},
        {0x3811, 12}, {0x3813, 6},
    };
    for (size_t i = 0; i < sizeof(window) / sizeof(window[0]); i++)
    {
        esp_cam_sensor_reg_val_t reg = window[i];
        ESP_ERROR_CHECK(esp_cam_sensor_ioctl(device, ESP_CAM_SENSOR_IOC_S_REG, &reg));
        ESP_ERROR_CHECK(esp_cam_sensor_ioctl(device, ESP_CAM_SENSOR_IOC_G_REG, &reg));
        ESP_ERROR_CHECK(reg.value == window[i].value ? ESP_OK : ESP_ERR_INVALID_RESPONSE);
    }
}

void sensor_init(sensor_handle_t *sensor)
{
    const i2c_master_bus_config_t bus = {
        .i2c_port = I2C_NUM_0,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .sda_io_num = GPIO_NUM_7,
        .scl_io_num = GPIO_NUM_8,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus, &sensor->bus));

    const sccb_i2c_config_t sccb = {
        .scl_speed_hz = 100000,
        .device_address = OV5647_SCCB_ADDR,
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
    };
    ESP_ERROR_CHECK(sccb_new_i2c_io(sensor->bus, &sccb, &sensor->sccb));

    esp_cam_sensor_config_t config = {
        .sccb_handle = sensor->sccb,
        .sensor_port = ESP_CAM_SENSOR_MIPI_CSI,
        .reset_pin = -1,
        .pwdn_pin = -1,
        .xclk_pin = -1,
    };
    sensor->device = ov5647_detect(&config);
    ESP_ERROR_CHECK(sensor->device ? ESP_OK : ESP_ERR_NOT_FOUND);

    esp_cam_sensor_format_array_t formats;
    ESP_ERROR_CHECK(esp_cam_sensor_query_format(sensor->device, &formats));
    for (int i = 0; i < formats.count; i++)
    {
        const esp_cam_sensor_format_t *fmt = &formats.format_array[i];
        if (fmt->width == 1280 && fmt->height == 960 && fmt->fps == SENSOR_FPS &&
            fmt->format == ESP_CAM_SENSOR_PIXFORMAT_RAW10)
        {
            ESP_ERROR_CHECK(esp_cam_sensor_set_format(sensor->device, fmt));
            set_full_window(sensor->device);
            ESP_LOGI("sensor", "Verified %dx%d RAW10, 2x2 binning, nominal %d fps",
                     SENSOR_WIDTH, SENSOR_HEIGHT, SENSOR_FPS);
            return;
        }
    }
    ESP_ERROR_CHECK(ESP_ERR_NOT_SUPPORTED);
}

void sensor_set_stream(sensor_handle_t *sensor, bool enabled)
{
    int stream = enabled;
    ESP_ERROR_CHECK(esp_cam_sensor_ioctl(sensor->device, ESP_CAM_SENSOR_IOC_S_STREAM, &stream));
}

void sensor_deinit(sensor_handle_t *sensor)
{
    ESP_ERROR_CHECK(esp_cam_sensor_del_dev(sensor->device));
    ESP_ERROR_CHECK(esp_sccb_del_i2c_io(sensor->sccb));
    ESP_ERROR_CHECK(i2c_del_master_bus(sensor->bus));
}
