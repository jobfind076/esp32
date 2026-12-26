#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include <stdio.h>

static const char *TAG = "ADC_NOISE_TEST";

// ==========================
#define ADC_UNIT ADC_UNIT_1
#define ADC_CHANNEL ADC_CHANNEL_3 // GPIO4 (NTC)
#define ADC_ATTEN ADC_ATTEN_DB_12 // 12dB 0~3.3V
#define SAMPLE_COUNT 64           // 
#define PRINT_INTERVAL 500        // 500 ms

// Wi-Fi：1 = ON, 0 = OFF
#define ENABLE_WIFI_TEST 0

#if ENABLE_WIFI_TEST
#define WIFI_SSID "YourSSID"
#define WIFI_PASSWORD "YourPassword"
#endif
// ==============================

static adc_oneshot_unit_handle_t adc_handle;

static void adc_init(void)
{
    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = ADC_UNIT,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit_cfg, &adc_handle));

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc_handle, ADC_CHANNEL, &chan_cfg));
}

static void read_adc_stats(int *avg, int *min, int *max)
{
    int sum = 0;
    int lo = 4095, hi = 0;

    for (int i = 0; i < SAMPLE_COUNT; i++)
    {
        int raw = 0;
        esp_err_t ret = adc_oneshot_read(adc_handle, ADC_CHANNEL, &raw);
        if (ret != ESP_OK)
        {
            ESP_LOGW(TAG, "ADC read failed: %s", esp_err_to_name(ret));
            continue;
        }
        sum += raw;
        if (raw < lo)
            lo = raw;
        if (raw > hi)
            hi = raw;
    }

    *avg = sum / SAMPLE_COUNT;
    *min = lo;
    *max = hi;
}

#if ENABLE_WIFI_TEST
static void wifi_init_sta(void)
{
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));

    wifi_config_t wifi_cfg = {
        .sta =
            {
                .ssid = WIFI_SSID,
                .password = WIFI_PASSWORD,
            },
    };
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_connect());

    ESP_LOGI(TAG, "Wi-Fi STA started, connecting to %s ...", WIFI_SSID);
}
#endif

void app_main(void)
{
    adc_init();

#if ENABLE_WIFI_TEST
    wifi_init_sta();
    vTaskDelay(pdMS_TO_TICKS(3000)); 
#else
    ESP_LOGI(TAG, "Wi-Fi DISABLED (ADC noise baseline)");
#endif

    ESP_LOGI(TAG, "ADC raw test started, channel=%d, samples=%d", ADC_CHANNEL, SAMPLE_COUNT);

    while (1)
    {
        int avg, min, max;
        read_adc_stats(&avg, &min, &max);

        ESP_LOGI(TAG, "RAW avg=%4d  min=%4d  max=%4d  p-p=%3d", avg, min, max, max - min);

        vTaskDelay(pdMS_TO_TICKS(PRINT_INTERVAL));
    }
}