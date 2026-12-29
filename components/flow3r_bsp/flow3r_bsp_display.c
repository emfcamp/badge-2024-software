#include "flow3r_bsp.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "flow3r_bsp_gc9a01.h"

static const char *TAG = "flow3r-bsp-display";

flow3r_bsp_gc9a01_config_t gc9a01_config = {
    .reset_used = 0,
    .backlight_used = 0,

    .pin_sck = 8,
    .pin_mosi = 7,
    .pin_cs = 1,
    .pin_dc = 2,
    .pin_backlight = 0,

    .host = 2,
};

static flow3r_bsp_gc9a01_t gc9a01;
static uint8_t gc9a01_initialized = 0;

void flow3r_bsp_display_init(void) {
    ESP_LOGI(TAG, "gc9a01 initializing...");
    esp_err_t ret = flow3r_bsp_gc9a01_init(&gc9a01, &gc9a01_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "gc9a01 init failed: %s", esp_err_to_name(ret));
    } else {
        gc9a01_initialized = 1;
        ESP_LOGI(TAG, "gc9a01 initialized");
    }
}

void flow3r_bsp_display_send_fb_osd(void *fb_data, int bits, int scale,
                                    void *osd_data, int osd_x0, int osd_y0,
                                    int osd_x1, int osd_y1) {
    if (!gc9a01_initialized) {
        return;
    }
    static bool had_error = false;

    esp_err_t ret =
        flow3r_bsp_gc9a01_blit_osd(&gc9a01, fb_data, bits, scale, osd_data,
                                   osd_x0, osd_y0, osd_x1, osd_y1);
    if (ret != ESP_OK) {
        if (!had_error) {
            ESP_LOGE(TAG, "display blit failed: %s", esp_err_to_name(ret));
            had_error = true;
        }
    } else {
        if (had_error) {
            ESP_LOGI(TAG, "display blit success!");
            had_error = false;
        }
    }
}

void flow3r_bsp_display_send_fb(void *fb_data, int bits) {
    flow3r_bsp_display_send_fb_osd(fb_data, bits, 1, NULL, 0, 0, 0, 0);
}

void flow3r_bsp_display_send_rect(const void *data,
                                   uint16_t x, uint16_t y,
                                   uint16_t w, uint16_t h) {
    if (!gc9a01_initialized) return;
    esp_err_t ret = flow3r_bsp_gc9a01_blit_rect(&gc9a01, data, x, y, w, h);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "display rect blit failed: %s", esp_err_to_name(ret));
    }
}

void flow3r_bsp_display_set_sleep(uint8_t sleep) {
    if (!gc9a01_initialized) {
        return;
    }
    flow3r_bsp_gc9a01_sleep_mode_set(&gc9a01, sleep);
    // the controller needs 120 ms between sleep in and out
    vTaskDelay(120 / portTICK_PERIOD_MS);
}

void flow3r_bsp_display_set_backlight(uint8_t percent) {
    if (!gc9a01_initialized) {
        return;
    }
    flow3r_bsp_gc9a01_backlight_set(&gc9a01, percent);
}
