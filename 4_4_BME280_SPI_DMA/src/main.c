#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "BME280_SPI_DMA";

// Піни для ESP32-S3 (можна змінити на будь-які вільні GPIO)
#define PIN_NUM_MISO 13
#define PIN_NUM_MOSI 11
#define PIN_NUM_CLK 12
#define PIN_NUM_CS 10

// Регістри BME280
#define BME280_REG_ID 0xD0
#define BME280_REG_RESET 0xE0
#define BME280_REG_CTRL_HUM 0xF2
#define BME280_REG_CTRL_MEAS 0xF4
#define BME280_REG_CONFIG 0xF5
#define BME280_REG_PRESS_MSB 0xF7
#define BME280_REG_CALIB_00 0x88
#define BME280_REG_CALIB_26 0xE1

// Структура для калібрувальних даних
typedef struct
{
    uint16_t dig_T1;
    int16_t dig_T2;
    int16_t dig_T3;
    uint16_t dig_P1;
    int16_t dig_P2;
    int16_t dig_P3;
    int16_t dig_P4;
    int16_t dig_P5;
    int16_t dig_P6;
    int16_t dig_P7;
    int16_t dig_P8;
    int16_t dig_P9;
    uint8_t dig_H1;
    int16_t dig_H2;
    uint8_t dig_H3;
    int16_t dig_H4;
    int16_t dig_H5;
    int8_t dig_H6;
} bme280_calib_data_t;

static bme280_calib_data_t calib;
static int32_t t_fine;

// Глобальні DMA-сумісні буфери
static uint8_t *dma_tx_buf = NULL;
static uint8_t *dma_rx_buf = NULL;
#define MAX_DMA_BUF_SIZE 64

// Функція запису в регістр через DMA
esp_err_t bme280_write_reg(spi_device_handle_t spi, uint8_t reg, uint8_t value)
{
    dma_tx_buf[0] = reg & 0x7F; // Біт 7 = 0 (Запис)
    dma_tx_buf[1] = value;

    spi_transaction_t t = {
        .length = 2 * 8, // Довжина в бітах
        .tx_buffer = dma_tx_buf,
        .rx_buffer = NULL,
    };
    return spi_device_polling_transmit(spi, &t); // Або spi_device_transmit для переривань
}

// Функція читання декількох регістрів через DMA (Burst Read)
esp_err_t bme280_read_regs(spi_device_handle_t spi, uint8_t start_reg, uint8_t *out_data, size_t len)
{
    if (len + 1 > MAX_DMA_BUF_SIZE)
        return ESP_ERR_INVALID_SIZE;

    memset(dma_tx_buf, 0x00, len + 1);
    dma_tx_buf[0] = start_reg | 0x80; // Біт 7 = 1 (Читання)

    spi_transaction_t t = {
        .length = (len + 1) * 8, // 1 байт адреси + len байтів даних
        .tx_buffer = dma_tx_buf,
        .rx_buffer = dma_rx_buf,
    };

    esp_err_t ret = spi_device_transmit(spi, &t); // Використовує DMA та переривання FreeRTOS
    if (ret == ESP_OK)
    {
        // Перший прийнятий байт (rx_buf[0]) — сміття під час передачі адреси
        memcpy(out_data, &dma_rx_buf[1], len);
    }
    return ret;
}

// Зчитування заводських калібрувальних коефіцієнтів
void bme280_read_calibration(spi_device_handle_t spi)
{
    uint8_t buf1[26];
    uint8_t buf2[7];

    bme280_read_regs(spi, BME280_REG_CALIB_00, buf1, 26);
    bme280_read_regs(spi, BME280_REG_CALIB_26, buf2, 7);

    calib.dig_T1 = (buf1[1] << 8) | buf1[0];
    calib.dig_T2 = (buf1[3] << 8) | buf1[2];
    calib.dig_T3 = (buf1[5] << 8) | buf1[4];

    calib.dig_P1 = (buf1[7] << 8) | buf1[6];
    calib.dig_P2 = (buf1[9] << 8) | buf1[8];
    calib.dig_P3 = (buf1[11] << 8) | buf1[10];
    calib.dig_P4 = (buf1[13] << 8) | buf1[12];
    calib.dig_P5 = (buf1[15] << 8) | buf1[14];
    calib.dig_P6 = (buf1[17] << 8) | buf1[16];
    calib.dig_P7 = (buf1[19] << 8) | buf1[18];
    calib.dig_P8 = (buf1[21] << 8) | buf1[20];
    calib.dig_P9 = (buf1[23] << 8) | buf1[22];

    calib.dig_H1 = buf1[25];
    calib.dig_H2 = (buf2[1] << 8) | buf2[0];
    calib.dig_H3 = buf2[2];
    calib.dig_H4 = (buf2[3] << 4) | (buf2[4] & 0x0F);
    calib.dig_H5 = (buf2[5] << 4) | (buf2[4] >> 4);
    calib.dig_H6 = (int8_t)buf2[6];
}

// Компенсаційні формули з даташиту Bosch BME280
float compensate_temperature(int32_t adc_T)
{
    int32_t var1, var2;
    var1 = ((((adc_T >> 3) - ((int32_t)calib.dig_T1 << 1))) * ((int32_t)calib.dig_T2)) >> 11;
    var2 = (((((adc_T >> 4) - ((int32_t)calib.dig_T1)) * ((adc_T >> 4) - ((int32_t)calib.dig_T1))) >> 12) *
            ((int32_t)calib.dig_T3)) >>
           14;
    t_fine = var1 + var2;
    return ((t_fine * 5 + 128) >> 8) / 100.0f;
}

float compensate_pressure(int32_t adc_P)
{
    int64_t var1, var2, p;
    var1 = ((int64_t)t_fine) - 128000;
    var2 = var1 * var1 * (int64_t)calib.dig_P6;
    var2 = var2 + ((var1 * (int64_t)calib.dig_P5) << 17);
    var2 = var2 + (((int64_t)calib.dig_P4) << 35);
    var1 = ((var1 * var1 * (int64_t)calib.dig_P3) >> 8) + ((var1 * (int64_t)calib.dig_P2) << 12);
    var1 = (((((int64_t)1) << 47) + var1)) * ((int64_t)calib.dig_P1) >> 33;
    if (var1 == 0)
        return 0;
    p = 1048576 - adc_P;
    p = (((p << 31) - var2) * 3125) / var1;
    var1 = (((int64_t)calib.dig_P9) * (p >> 13) * (p >> 13)) >> 25;
    var2 = (((int64_t)calib.dig_P8) * p) >> 19;
    p = ((p + var1 + var2) >> 8) + (((int64_t)calib.dig_P7) << 4);
    return (float)p / 25600.0f; // у гектопаскалях (гПа)
}

float compensate_humidity(int32_t adc_H)
{
    int32_t v_x1_u32r;
    v_x1_u32r = (t_fine - ((int32_t)76800));
    v_x1_u32r = (((((adc_H << 14) - (((int32_t)calib.dig_H4) << 20) - (((int32_t)calib.dig_H5) * v_x1_u32r)) +
                   ((int32_t)16384)) >>
                  15) *
                 (((((((v_x1_u32r * ((int32_t)calib.dig_H6)) >> 10) *
                      (((v_x1_u32r * ((int32_t)calib.dig_H3)) >> 11) + ((int32_t)32768))) >>
                     10) +
                    ((int32_t)2097152)) *
                       ((int32_t)calib.dig_H2) +
                   8192) >>
                  14));
    v_x1_u32r = (v_x1_u32r - (((((v_x1_u32r >> 15) * (v_x1_u32r >> 15)) >> 7) * ((int32_t)calib.dig_H1)) >> 4));
    v_x1_u32r = (v_x1_u32r < 0 ? 0 : v_x1_u32r);
    v_x1_u32r = (v_x1_u32r > 419430400 ? 419430400 : v_x1_u32r);
    return (v_x1_u32r >> 12) / 1024.0f;
}

void app_main(void)
{
    // 1. Виділення пам'яті з підтримкою DMA (вирівняної по 4 байти)
    dma_tx_buf = heap_caps_malloc(MAX_DMA_BUF_SIZE, MALLOC_CAP_DMA);
    dma_rx_buf = heap_caps_malloc(MAX_DMA_BUF_SIZE, MALLOC_CAP_DMA);
    assert(dma_tx_buf != NULL && dma_rx_buf != NULL);

    // 2. Конфігурація шини SPI
    spi_bus_config_t buscfg = {
        .miso_io_num = PIN_NUM_MISO,
        .mosi_io_num = PIN_NUM_MOSI,
        .sclk_io_num = PIN_NUM_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = MAX_DMA_BUF_SIZE,
    };
    // SPI_DMA_CH_AUTO автоматично виділяє вільний канал GDMA на ESP32-S3
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));

    // 3. Конфігурація пристрою BME280 на шині
    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 1 * 1000 * 1000, // 1 МГц (BME280 підтримує до 10 МГц)
        .mode = 0,                         // SPI Mode 0 (CPOL=0, CPHA=0) або Mode 3
        .spics_io_num = PIN_NUM_CS,
        .queue_size = 7,
    };
    spi_device_handle_t spi;
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &devcfg, &spi));

    // 4. Перевірка ID датчика (для BME280 має бути 0x60)
    uint8_t chip_id = 0;
    bme280_read_regs(spi, BME280_REG_ID, &chip_id, 1);
    ESP_LOGI(TAG, "BME280 Chip ID: 0x%02X", chip_id);
    if (chip_id != 0x60)
    {
        ESP_LOGE(TAG, "Невірний ID датчика! Перевірте підключення.");
        return;
    }

    // 5. Зчитування калібрувальних коефіцієнтів
    bme280_read_calibration(spi);

    // 6. Налаштування режимів вимірювання датчика
    // Важливо: ctrl_hum записується ПЕРЕД ctrl_meas, щоб налаштування набули чинності!
    bme280_write_reg(spi, BME280_REG_CTRL_HUM, 0x01);  // Oversampling вологості x1
    bme280_write_reg(spi, BME280_REG_CONFIG, 0xA0);    // Standby 1000ms, фільтр вимкнено
    bme280_write_reg(spi, BME280_REG_CTRL_MEAS, 0x27); // Temp x1, Press x1, Normal mode

    uint8_t raw_data[8];

    while (1)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));

        // 7. Пакетне читання 8 регістрів (0xF7..0xFE) за одну DMA-транзакцію
        if (bme280_read_regs(spi, BME280_REG_PRESS_MSB, raw_data, 8) == ESP_OK)
        {
            int32_t adc_P = (raw_data[0] << 12) | (raw_data[1] << 4) | (raw_data[2] >> 4);
            int32_t adc_T = (raw_data[3] << 12) | (raw_data[4] << 4) | (raw_data[5] >> 4);
            int32_t adc_H = (raw_data[6] << 8) | raw_data[7];

            // Температура має обчислюватися першою, оскільки вона оновлює глобальну змінну t_fine
            float temp = compensate_temperature(adc_T);
            float press = compensate_pressure(adc_P);
            float hum = compensate_humidity(adc_H);

            ESP_LOGI(TAG, "Темп: %.2f °C | Тиск: %.2f гПа | Вологість: %.2f %%", temp, press, hum);
        }
    }
}
