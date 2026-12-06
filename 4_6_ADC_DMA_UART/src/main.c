#include "driver/uart.h"
#include "esp_adc/adc_continuous.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "ADC_DMA_UART";

// Налаштування ADC DMA
#define ADC_UNIT ADC_UNIT_1
#define ADC_CHANNEL ADC_CHANNEL_0 // GPIO 1 на ESP32-S3
#define ADC_ATTEN ADC_ATTEN_DB_12 // Діапазон до ~3.1V
#define ADC_BIT_WIDTH SOC_ADC_DIGI_MAX_BITWIDTH
#define ADC_SAMPLE_FREQ_HZ 20000 // 20 kHz
#define READ_LEN 256             // Розмір порції даних (кратно 4 байтам)

// Налаштування UART DMA
#define UART_PORT_NUM UART_NUM_1 // Використовуємо UART1, щоб не заважати логам на UART0
#define UART_TX_PIN 17
#define UART_RX_PIN 18
#define UART_BAUD_RATE 115200 // Висока швидкість для потоку ADC
#define UART_BUF_SIZE 1024

static TaskHandle_t s_task_handle;

// Callback переривання DMA при заповненні буфера ADC
static bool IRAM_ATTR s_conv_done_cb(adc_continuous_handle_t handle, const adc_continuous_evt_data_t *edata,
                                     void *user_data)
{
    BaseType_t mustYield = pdFALSE;
    vTaskNotifyGiveFromISR(s_task_handle, &mustYield);
    return (mustYield == pdTRUE);
}

// Ініціалізація UART (ESP-IDF автоматично задіює GDMA для TX буфера)
static void init_uart_dma(void)
{
    const uart_config_t uart_config = {
        .baud_rate = UART_BAUD_RATE,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    // Встановлення драйвера з TX буфером (у ESP32-S3 це автоматично вмикає DMA для TX)
    ESP_ERROR_CHECK(uart_driver_install(UART_PORT_NUM, UART_BUF_SIZE, UART_BUF_SIZE, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(UART_PORT_NUM, &uart_config));
    ESP_ERROR_CHECK(uart_set_pin(UART_PORT_NUM, UART_TX_PIN, UART_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
}

// Ініціалізація ADC у безперервному режимі (GDMA)
static void init_adc_dma(adc_continuous_handle_t *out_handle)
{
    adc_continuous_handle_t handle = NULL;

    adc_continuous_handle_cfg_t adc_config = {
        .max_store_buf_size = 1024,
        .conv_frame_size = READ_LEN,
    };
    ESP_ERROR_CHECK(adc_continuous_new_handle(&adc_config, &handle));

    adc_continuous_config_t dig_cfg = {
        .sample_freq_hz = ADC_SAMPLE_FREQ_HZ,
        .conv_mode = ADC_CONV_SINGLE_UNIT_1,
        .format = ADC_DIGI_OUTPUT_FORMAT_TYPE2, // Формат TYPE2 обов'язковий для ESP32-S3
    };

    adc_digi_pattern_config_t adc_pattern = {
        .atten = ADC_ATTEN,
        .channel = ADC_CHANNEL,
        .unit = ADC_UNIT,
        .bit_width = ADC_BIT_WIDTH,
    };

    dig_cfg.pattern_num = 1;
    dig_cfg.adc_pattern = &adc_pattern;
    ESP_ERROR_CHECK(adc_continuous_config(handle, &dig_cfg));

    adc_continuous_evt_cbs_t cbs = {
        .on_conv_done = s_conv_done_cb,
    };
    ESP_ERROR_CHECK(adc_continuous_register_event_callbacks(handle, &cbs, NULL));

    *out_handle = handle;
}

void app_main(void)
{
    esp_err_t ret;
    uint32_t ret_num = 0;
    uint8_t result[READ_LEN] = {0};

    s_task_handle = xTaskGetCurrentTaskHandle();

    init_uart_dma();

    adc_continuous_handle_t adc_handle = NULL;
    init_adc_dma(&adc_handle);

    ESP_ERROR_CHECK(adc_continuous_start(adc_handle));
    ESP_LOGI(TAG, "ADC DMA та UART DMA запущено!");

    while (1)
    {
        // Чекаємо сповіщення від DMA переривання ADC (0% навантаження на CPU під час очікування)
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        while (1)
        {
            ret = adc_continuous_read(adc_handle, result, READ_LEN, &ret_num, 0);
            if (ret == ESP_OK)
            {
                // Варіант А: Відправка сирих DMA-пакетів (4 байти на семпл: канал + 12-біт значення)
                // uart_write_bytes копіює дані в кільцевий буфер, звідки GDMA сам виштовхує їх у UART TX
                uart_write_bytes(UART_PORT_NUM, (const char *)result, ret_num);

                /*
                // Варіант Б: Якщо потрібно запакувати значення перед відправкою:
                for (int i = 0; i < ret_num; i += SOC_ADC_DIGI_RESULT_BYTES) {
                    adc_digi_output_data_t *p = (adc_digi_output_data_t *)&result[i];
                    uint16_t raw_val = p->type2.data;
                    uint8_t channel = p->type2.channel;
                    // Тут можна скласти у свій масив і відправити через uart_write_bytes
                }
                */
            }
            else if (ret == ESP_ERR_TIMEOUT)
            {
                // Усі доступні дані з буфера прочитано
                break;
            }
        }
    }
}
