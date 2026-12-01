#include "driver/spi_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "BME280_SPI";

// Піни для ESP32-S3 (можна змінити на будь-які вільні GPIO)
#define PIN_NUM_MISO 13
#define PIN_NUM_MOSI 11
#define PIN_NUM_CLK 12
#define PIN_NUM_CS 10

// Регістри BME280
#define BME280_REG_ID 0xD0
#define BME280_REG_CTRL_MEAS 0xF4
#define BME280_REG_PRES_MSB 0xF7
#define BME280_REG_TEMP_MSB 0xFA
#define BME280_REG_HUM_MSB 0xFD


// Функція запису 1 байта в регістр BME280
esp_err_t bme280_write_reg(spi_device_handle_t spi, uint8_t reg_addr, uint8_t data)
{
    uint8_t tx_data[2] = {reg_addr & 0x7F, data}; // Біт 7 = 0 (запис)
    spi_transaction_t t = {
        .length = 16, // 2 байти = 16 біт
        .tx_buffer = tx_data,
    };

    ESP_LOGI(TAG, "WR: 0x%02X 0x%02X", tx_data[0], tx_data[1]);

    return spi_device_polling_transmit(spi, &t);
}

// Функція читання декількох байтів підряд (burst read) з регістрів BME280
esp_err_t bme280_read_regs(spi_device_handle_t spi, uint8_t reg_addr, uint8_t *rx_buf, size_t len)
{
    // Виділяємо буфер: 1 байт на адресу + len байтів на дані
    uint8_t tx_data[16] = {0};
    uint8_t rx_data[16] = {0};

    if (len + 1 > sizeof(tx_data))
        return ESP_ERR_INVALID_SIZE;

    tx_data[0] = reg_addr | 0x80; // Біт 7 = 1 (читання)

    spi_transaction_t t = {
        .length = (len + 1) * 8, // Загальна довжина транзакції в бітах
        .tx_buffer = tx_data,
        .rx_buffer = rx_data,
    };

    ESP_LOGI(TAG, "RQ: 0x%02X ", tx_data[0]);
    //for(int i = 0; i < len; i++) { ESP_LOGI(TAG, "RQ: 0x%02X ", tx_data[i + 1]); }

    esp_err_t ret = spi_device_polling_transmit(spi, &t);
    if (ret == ESP_OK)
    {
        // Перший прийнятий байт (rx_data[0]) — сміття під час передачі адреси, копіюємо з індексу 1
        memcpy(rx_buf, &rx_data[1], len);
    }

    for(int i = 0; i < len; i++) { ESP_LOGI(TAG, "ANSW: 0x%02X ", rx_data[i + 1]); }

    return ret;
}

void app_main(void)
{
    spi_device_handle_t spi;

    // 1. Конфігурація шини SPI
    spi_bus_config_t buscfg = {
        .miso_io_num = PIN_NUM_MISO,
        .mosi_io_num = PIN_NUM_MOSI,
        .sclk_io_num = PIN_NUM_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 32,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));

    // 2. Конфігурація пристрою BME280 на шині (з апаратним CS)
    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 1 * 500 * 1000,  // 500 KГц (BME280 підтримує до 10 МГц)
        .mode = 0,                         // SPI Mode 0
        .spics_io_num = PIN_NUM_CS,        // Драйвер сам опускає CS перед транзакцією і піднімає після
        .queue_size = 7,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &devcfg, &spi));

    // 3. Перевірка зв'язку: читання Chip ID (має повернути 0x60 для BME280 або 0x58 для BMP280)
    uint8_t chip_id = 0;
    ESP_ERROR_CHECK(bme280_read_regs(spi, BME280_REG_ID, &chip_id, 1));
    ESP_LOGI(TAG, "BME280 Chip ID: 0x%02X", chip_id);

    // 4. Налаштування датчика (Forced або Normal mode, інакше він спить і віддає 0x80000)
    // osrs_t = x1 (001), osrs_p = x1 (001), mode = Normal (11) -> 0b00100111 = 0x27
    ESP_ERROR_CHECK(bme280_write_reg(spi, BME280_REG_CTRL_MEAS, 0x27));

    while (1)
    {        
        uint8_t temp_raw[3] = {0};
                
        // Читаємо 3 байти тиcre (0xF7, 0xF8, 0xF9) однією транзакцією
        if (bme280_read_regs(spi, BME280_REG_PRES_MSB, temp_raw, 3) == ESP_OK)
        {
            ESP_LOGI(TAG, "Raw pressure: (Bytes: 0x%02X 0x%02X 0x%02X)", temp_raw[0], temp_raw[1], temp_raw[2]);
        }
        
        // Читаємо 3 байти температури (0xFA, 0xFB, 0xFC) однією транзакцією
        if (bme280_read_regs(spi, BME280_REG_TEMP_MSB, temp_raw, 3) == ESP_OK)
        {
            int32_t adc_T = (temp_raw[0] << 12) | (temp_raw[1] << 4) | (temp_raw[2] >> 4);
            ESP_LOGI(TAG, "Raw Temp ADC: %ld (Bytes: 0x%02X 0x%02X 0x%02X)", adc_T, temp_raw[0], temp_raw[1],
                     temp_raw[2]);
        }
        
        // Читаємо 2 байти вологості (0xFD, 0xFE) однією транзакцією
        if (bme280_read_regs(spi, BME280_REG_HUM_MSB, temp_raw, 2) == ESP_OK)
        {
            ESP_LOGI(TAG, "Raw humidity (Bytes: 0x%02X 0x%02X)", temp_raw[0], temp_raw[1]);
        }
        

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
