#include "esp_adc/adc_continuous.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ADC_DMA_EXAMPLE";

// Налаштування розміру кадру перетворення та буфера
#define EXAMPLE_ADC_CONV_MODE ADC_CONV_SINGLE_UNIT_1
#define EXAMPLE_ADC_OUTPUT_TYPE ADC_DIGI_OUTPUT_FORMAT_TYPE2
#define EXAMPLE_ADC_ATTEN ADC_ATTEN_DB_12
#define EXAMPLE_ADC_CHANNEL ADC_CHANNEL_0 // GPIO1

#define EXAMPLE_READ_LEN 256 // Розмір буфера для читання (байти)

static adc_continuous_handle_t handle = NULL;

void app_main(void)
{
    esp_err_t ret;
    uint32_t ret_num = 0;
    uint8_t result[EXAMPLE_READ_LEN] = {0};

    // 1. Створення дескриптора драйвера безперервного режиму ADC
    adc_continuous_handle_cfg_t adc_config = {
        .max_store_buf_size = 1024,
        .conv_frame_size = EXAMPLE_READ_LEN,
    };
    ESP_ERROR_CHECK(adc_continuous_new_handle(&adc_config, &handle));

    // 2. Налаштування каналів ADC
    adc_digi_pattern_config_t adc_pattern[1] = {0};
    adc_pattern[0].atten = EXAMPLE_ADC_ATTEN;
    adc_pattern[0].channel = EXAMPLE_ADC_CHANNEL;
    adc_pattern[0].unit = ADC_UNIT_1;
    adc_pattern[0].bit_width = SOC_ADC_DIGI_MAX_BITWIDTH;

    adc_continuous_config_t dig_cfg = {
        .sample_freq_hz = 20 * 1000, // 20kHz
        .conv_mode = EXAMPLE_ADC_CONV_MODE,
        .format = EXAMPLE_ADC_OUTPUT_TYPE,
    };
    dig_cfg.pattern_num = 1;
    dig_cfg.adc_pattern = adc_pattern;
    ESP_ERROR_CHECK(adc_continuous_config(handle, &dig_cfg));

    // 3. Запуск безперервного перетворення
    ESP_ERROR_CHECK(adc_continuous_start(handle));

    // 4. Циклічне читання та парсинг перших значень
    while (1)
    {
        // Читання сирих даних з DMA буфера, таймаут 1000ms
        ret = adc_continuous_read(handle, result, EXAMPLE_READ_LEN, &ret_num, 1000);
        if (ret == ESP_OK)
        {
            ESP_LOGI(TAG, "read %" PRIu32 " bytes", ret_num);
            // Парсинг та виведення кожного результату перетворення
            for (int i = 0; i < ret_num; i += SOC_ADC_DIGI_RESULT_BYTES)
            {
                adc_digi_output_data_t *p = (adc_digi_output_data_t *)&result[i];
                uint32_t chan_num = p->type2.channel;
                uint32_t data = p->type2.data;
                // Перевірка, чи канал відповідає налаштованому (запобігання шуму)
                if (chan_num < SOC_ADC_CHANNEL_NUM(ADC_UNIT_1))
                {
                    ESP_LOGI(TAG, "Channel: %" PRIu32 ", Value: %" PRIu32, chan_num, data);
                }
            }
            // Для демонстрації "перших значень" можна додати break для виходу з циклу
            // break;
        }
        else if (ret == ESP_ERR_TIMEOUT)
        {
            ESP_LOGW(TAG, "ADC read timeout");
        }
        vTaskDelay(pdMS_TO_TICKS(100)); // Затримка для уникнення надмірного виведення в консоль
    }
}