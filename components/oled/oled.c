#include "oled.h"

#include <string.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "screen.h"

#define TAG "oled"
#define TIMEOUT_MS 100
#define OLED_SDA GPIO_NUM_20
#define OLED_SCL GPIO_NUM_21

_Static_assert(OLED_HEIGHT == 64 || OLED_HEIGHT == 32, "Expected 128x64 or 128x32 OLED");

static i2c_master_dev_handle_t connect_display(i2c_master_bus_handle_t bus, bool report)
{
    // Some modules print the eight-bit write addresses 0x78 and 0x7A.
    for (int addr = 0x3c; addr <= 0x3d; ++addr)
    {
        esp_err_t err = i2c_master_probe(bus, addr, TIMEOUT_MS);
        if (err != ESP_OK)
        {
            if (report)
                ESP_LOGW(TAG, "Probe 0x%02x: %s, SDA%d=%d SCL%d=%d", addr, esp_err_to_name(err),
                         OLED_SDA, gpio_get_level(OLED_SDA), OLED_SCL, gpio_get_level(OLED_SCL));
            continue;
        }
        const i2c_device_config_t config = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = addr,
            .scl_speed_hz = 400000,
        };
        i2c_master_dev_handle_t dev = NULL;
        err = i2c_master_bus_add_device(bus, &config, &dev);
        if (err != ESP_OK)
        {
            if (report) ESP_LOGW(TAG, "Cannot add 0x%02x: %s", addr, esp_err_to_name(err));
            return NULL;
        }

        const uint8_t init[] = {
            0x00, 0xae,                   // Commands, display off
            0xa8, OLED_HEIGHT - 1,        // Multiplex ratio and COM pin layout
            0xda, OLED_HEIGHT == 64 ? 0x12 : 0x02,
            0xd3, 0x00, 0x40,             // No offset, first row at zero
            0x8d, 0x14, 0x20, 0x02,       // Charge pump, page addressing
            0xa1, 0xc8, 0xa4, 0xa6,       // Orientation, normal RAM display
        };
        err = i2c_master_transmit(dev, init, sizeof(init), TIMEOUT_MS);
        if (err == ESP_OK)
        {
            ESP_LOGI(TAG, "OLED at 0x%02x, SDA %d, SCL %d", addr, OLED_SDA, OLED_SCL);
            return dev;
        }
        if (report) ESP_LOGW(TAG, "0x%02x acknowledged but init failed: %s", addr, esp_err_to_name(err));
        i2c_master_bus_rm_device(dev);
    }
    return NULL;
}

static bool refresh(i2c_master_dev_handle_t dev, const screen_t *status)
{
    static uint8_t pixels[OLED_PAGES][OLED_WIDTH];
    screen_render(status, pixels);
    uint8_t data[1 + OLED_WIDTH] = {0x40};
    for (int page = 0; page < OLED_PAGES; ++page)
    {
        const uint8_t position[] = {0x00, 0xb0 | page, 0x00, 0x10};
        memcpy(data + 1, pixels[page], OLED_WIDTH);
        if (i2c_master_transmit(dev, position, sizeof(position), TIMEOUT_MS) != ESP_OK ||
            i2c_master_transmit(dev, data, sizeof(data), TIMEOUT_MS) != ESP_OK) return false;
    }
    return true;
}

static void task_oled(void *arg)
{
    const i2c_master_bus_config_t config = {
        .i2c_port = I2C_NUM_1, // The OV5647 uses controller 0.
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .sda_io_num = OLED_SDA,
        .scl_io_num = OLED_SCL,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&config, &bus) != ESP_OK)
    {
        ESP_LOGW(TAG, "OLED bus unavailable");
        vTaskDelete(NULL);
        return;
    }

    unsigned attempts = 0;
    for (;;)
    {
        // Probe every three seconds, logging the first failure and then once a minute.
        i2c_master_dev_handle_t dev = connect_display(bus, attempts++ % 20 == 0);
        if (dev)
        {
            attempts = 0;
            screen_t previous = {0};
            bool first = true;
            while (true)
            {
                screen_t status = screen_status();
                if (first || status.recording != previous.recording || strcmp(status.detail, previous.detail))
                {
                    if (!refresh(dev, &status)) break;
                    const uint8_t on[] = {0x00, 0xaf};
                    if (first && i2c_master_transmit(dev, on, sizeof(on), TIMEOUT_MS) != ESP_OK) break;
                    if (first || status.recording != previous.recording)
                        ESP_LOGI(TAG, "%s %s", status.recording ? "recording" : "stopped", status.detail);
                    previous = status;
                    first = false;
                }
                vTaskDelay(pdMS_TO_TICKS(250));
            }
            ESP_LOGW(TAG, "Display write failed, reconnecting");
            i2c_master_bus_rm_device(dev);
        }
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
}

void oled_start(void)
{
    if (xTaskCreate(task_oled, "oled", 4096, NULL, 1, NULL) != pdPASS)
        ESP_LOGW(TAG, "Could not start OLED task");
}
