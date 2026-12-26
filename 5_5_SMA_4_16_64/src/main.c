#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "SMA_WINDOW_TEST";

// ========== Конфігурація ==========
#define ADC_UNIT ADC_UNIT_1
#define ADC_CHANNEL ADC_CHANNEL_3 // GPIO4 (ADC1_CH3)
#define ADC_ATTEN ADC_ATTEN_DB_12
#define PRINT_INTERVAL 100 // Інтервал виводу, мс
// =================================

static adc_oneshot_unit_handle_t adc_handle;

// ---------- Структура SMA з кільцевим буфером ----------
typedef struct
{
    int *buf;   // Кільцевий буфер
    int window; // Розмір вікна
    int idx;    // Поточний вказівник запису
    int count;  // Кількість дійсних даних (до заповнення)
    long sum;   // Інкрементальна сума
} sma_t;

static void sma_init(sma_t *s, int window)
{
    s->buf = calloc(window, sizeof(int));
    s->window = window;
    s->idx = 0;
    s->count = 0;
    s->sum = 0;
}

static float sma_update(sma_t *s, int raw)
{
    // Якщо буфер заповнений, відняти найстаріше значення
    if (s->count == s->window)
    {
        s->sum -= s->buf[s->idx];
    }
    else
    {
        s->count++;
    }

    // Записати нове значення та оновити суму
    s->buf[s->idx] = raw;
    s->sum += raw;

    // Циклічно перемістити вказівник
    s->idx = (s->idx + 1) % s->window;

    return (float)s->sum / s->count;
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

    // Створити три SMA з різними розмірами вікна
    sma_t sma4, sma16, sma64;
    sma_init(&sma4, 4);
    sma_init(&sma16, 16);
    sma_init(&sma64, 64);

    ESP_LOGI(TAG, "SMA window comparison: 4 / 16 / 64 on ADC1_CH%d", ADC_CHANNEL);
    ESP_LOGI(TAG, "RAW  |  SMA4  |  SMA16 |  SMA64");

    int sample_idx = 0;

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

        float v4 = sma_update(&sma4, raw);
        float v16 = sma_update(&sma16, raw);
        float v64 = sma_update(&sma64, raw);

        // Вивід: індекс вибірки + RAW + три фільтри
        ESP_LOGI(TAG, "%4d | %5d | %7.1f | %7.1f | %7.1f", sample_idx, raw, v4, v16, v64);

        sample_idx++;
        vTaskDelay(pdMS_TO_TICKS(PRINT_INTERVAL));
    }
}
