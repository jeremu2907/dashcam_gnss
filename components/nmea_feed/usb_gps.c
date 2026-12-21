#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "usb/usb_host.h"
#include "usb/cdc_host_types.h"
#include "usb/cdc_acm_host.h"
#include "usb/vcp_ch34x.h"
#include "usb/vcp_cp210x.h"
#include "usb/vcp_ftdi.h"
#include "nmea_feed.h"

#include "usb_gps.h"

#define TAG "usb_gps"

static QueueHandle_t s_gps_events;

typedef enum
{
    GPS_DEVICE_CONNECTED,
    GPS_DEVICE_DISCONNECTED,
} gps_event_type_t;

typedef struct
{
    gps_event_type_t type;
    union
    {
        struct
        {
            uint16_t vid;
            uint16_t pid;
        } connected;
        cdc_acm_dev_hdl_t disconnected;
    } device;
} gps_event_t;

static void post_gps_event(const gps_event_t *event)
{
    if (xQueueSend(s_gps_events, event, 0) != pdPASS)
    {
        ESP_LOGW(TAG, "USB event queue is full");
    }
}

static void new_device_cb(usb_device_handle_t dev)
{
    const usb_device_desc_t *desc;
    esp_err_t err = usb_host_get_device_descriptor(dev, &desc);
    if (err != ESP_OK)
    {
        ESP_LOGW(TAG, "Could not read USB descriptor (%s)", esp_err_to_name(err));
        return;
    }

    const gps_event_t event = {
        .type = GPS_DEVICE_CONNECTED,
        .device.connected = {
            .vid = desc->idVendor,
            .pid = desc->idProduct,
        },
    };
    post_gps_event(&event);
}

static bool handle_rx(const uint8_t *data, size_t len, void *arg)
{
    (void)arg;
    push_nmea_to_queue((const char *)data, len);
    return true;
}

static void handle_event(const cdc_acm_host_dev_event_data_t *event, void *arg)
{
    (void)arg;

    if (event->type == CDC_ACM_HOST_DEVICE_DISCONNECTED)
    {
        const gps_event_t message = {
            .type = GPS_DEVICE_DISCONNECTED,
            .device.disconnected = event->data.cdc_hdl,
        };
        post_gps_event(&message);
    }
    else if (event->type == CDC_ACM_HOST_ERROR)
    {
        ESP_LOGW(TAG, "USB serial error (%d)", event->data.error);
    }
}

static esp_err_t open_usb_serial(uint16_t vid, uint16_t pid,
                                 const cdc_acm_host_device_config_t *config,
                                 cdc_acm_dev_hdl_t *dev)
{
    switch (vid)
    {
    case FTDI_VID:
        return ftdi_vcp_open(pid, 0, config, dev);
    case SILICON_LABS_VID:
        return cp210x_vcp_open(pid, 0, config, dev);
    case NANJING_QINHENG_MICROE_VID:
        return ch34x_vcp_open(pid, 0, config, dev);
    default:
        return cdc_acm_host_open(vid, pid, 0, config, dev);
    }
}

static void task_usb_host(void *pvParameters)
{
    (void)pvParameters;

    for (;;)
    {
        uint32_t event_flags;
        ESP_ERROR_CHECK(usb_host_lib_handle_events(portMAX_DELAY, &event_flags));
    }
}

void task_usb_gps(void *pvParameters)
{
    (void)pvParameters;

    s_gps_events = xQueueCreate(10, sizeof(gps_event_t));
    ESP_ERROR_CHECK(s_gps_events != NULL ? ESP_OK : ESP_ERR_NO_MEM);

    const usb_host_config_t host_config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LOWMED,
    };
    ESP_ERROR_CHECK(usb_host_install(&host_config));

    BaseType_t created = xTaskCreate(task_usb_host, "usb_host", 4096, NULL, 20, NULL);
    ESP_ERROR_CHECK(created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);

    const cdc_acm_host_driver_config_t driver_config = {
        .driver_task_stack_size = 4096,
        .driver_task_priority = 21,
        .xCoreID = 0,
        .new_dev_cb = new_device_cb,
    };
    ESP_ERROR_CHECK(cdc_acm_host_install(&driver_config));

    const cdc_acm_host_device_config_t device_config = {
        .connection_timeout_ms = 0,
        .out_buffer_size = 512,
        .in_buffer_size = 512,
        .event_cb = handle_event,
        .data_cb = handle_rx,
    };

    cdc_acm_dev_hdl_t gps = NULL;
    ESP_LOGI(TAG, "Waiting for USB GPS");

    for (;;)
    {
        gps_event_t event;
        if (xQueueReceive(s_gps_events, &event, portMAX_DELAY) != pdTRUE)
        {
            continue;
        }

        switch (event.type)
        {
        case GPS_DEVICE_CONNECTED:
        {
            if (gps != NULL)
            {
                break;
            }

            uint16_t vid = event.device.connected.vid;
            uint16_t pid = event.device.connected.pid;
            ESP_LOGI(TAG, "Found USB device %04X:%04X",
                     (unsigned)vid, (unsigned)pid);

            cdc_acm_dev_hdl_t dev = NULL;
            esp_err_t err = open_usb_serial(vid, pid, &device_config, &dev);
            if (err == ESP_OK)
            {
                gps = dev;
                ESP_LOGI(TAG, "USB serial device opened");
            }
            else
            {
                ESP_LOGW(TAG, "Could not open USB device (%s)",
                         esp_err_to_name(err));
            }
            break;
        }

        case GPS_DEVICE_DISCONNECTED:
            if (gps != NULL && gps == event.device.disconnected)
            {
                ESP_ERROR_CHECK(cdc_acm_host_close(gps));
                gps = NULL;
                ESP_LOGI(TAG, "USB serial device disconnected");
            }
            break;
        }
    }
}
