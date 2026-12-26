#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>

static const char *TAG = "FILTERS_COMPARE";

// ========== Конфігурація ==========
#define ADC_UNIT ADC_UNIT_1
#define ADC_CHANNEL ADC_CHANNEL_3 // GPIO4 (ADC1_CH3)
#define ADC_ATTEN ADC_ATTEN_DB_12

#define SMA_WINDOW 16      // Розмір вікна SMA
#define EMA_ALPHA 0.2f     // Коефіцієнт EMA (0~1, менше = більш гладкий)
#define PRINT_INTERVAL 200 // Інтервал виводу, мс
// =================================

static adc_oneshot_unit_handle_t adc_handle;

// ---------- SMA: кільцевий буфер + інкрементальне оновлення суми ----------
static int sma_buf[SMA_WINDOW];
static int sma_idx = 0;
static int sma_count = 0;
static int sma_sum = 0;

static float sma_update(int raw)
{
    // Відняти найстаріше значення (якщо буфер заповнений)
    if (sma_count == SMA_WINDOW)
    {
        sma_sum -= sma_buf[sma_idx];
    }
    else
    {
        sma_count++;
    }

    // Записати нове значення
    sma_buf[sma_idx] = raw;
    sma_sum += raw;

    // Перемістити вказівник
    sma_idx = (sma_idx + 1) % SMA_WINDOW;

    return (float)sma_sum / sma_count;
}

// ---------- EMA: лише одна змінна стану ----------
static float ema_value = 0.0f;
static bool ema_inited = false;

static float ema_update(int raw)
{
    if (!ema_inited)
    {
        ema_value = (float)raw;
        ema_inited = true;
    }
    else
    {
        ema_value = EMA_ALPHA * (float)raw + (1.0f - EMA_ALPHA) * ema_value;
    }
    return ema_value;
}

// ---------- Ініціалізація ADC ----------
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

void app_main(void)
{
    adc_init();

    ESP_LOGI(TAG, "SMA(window=%d) vs EMA(alpha=%.2f) on NTC ADC1_CH%d", SMA_WINDOW, EMA_ALPHA, ADC_CHANNEL);
    ESP_LOGI(TAG, "RAW | SMA | EMA");

    while (1)
    {
        int raw = 0;
        esp_err_t ret = adc_oneshot_read(adc_handle, ADC_CHANNEL, &raw);
        if (ret != ESP_OK)
        {
            ESP_LOGW(TAG, "ADC read failed: %s", esp_err_to_name(ret));
            vTaskDelay(pdMS_TO_TICKS(PRINT_INTERVAL));
            continue;
        }

        float sma = sma_update(raw);
        float ema = ema_update(raw);

        // Вивід у форматі, зручному для порівняння
        ESP_LOGI(TAG, "RAW=%4d | SMA=%7.2f | EMA=%7.2f", raw, sma, ema);

        vTaskDelay(pdMS_TO_TICKS(PRINT_INTERVAL));
    }
}
