#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "AT24C32_EXAMPLE";

// Налаштування пінів I2C для ESP32-S3 (можна змінити на будь-які вільні GPIO)
#define I2C_MASTER_SCL_IO 9
#define I2C_MASTER_SDA_IO 8
#define I2C_MASTER_FREQ_HZ 100000 // DS1307 працює на 100 кГц

// Адреси пристроїв на модулі Tiny RTC
#define DS1307_I2C_ADDR 0x68
#define AT24C32_I2C_ADDR 0x50

// --- Функції для AT24C32 ---

// Запис масиву байтів у AT24C32 (увага: не перетинайте межу сторінки 32 байти за один виклик!)
esp_err_t at24c32_write(i2c_master_dev_handle_t dev_handle, uint16_t mem_addr, const uint8_t *data, size_t len) {
    // Формуємо буфер: 2 байти адреси + дані
    uint8_t write_buf[2 + len];
    write_buf[0] = (mem_addr >> 8) & 0xFF; // Старший байт адреси
    write_buf[1] = mem_addr & 0xFF;        // Молодший байт адреси
    memcpy(&write_buf[2], data, len);

    esp_err_t err = i2c_master_transmit(dev_handle, write_buf, sizeof(write_buf), -1);
    if (err == ESP_OK) {
        // Обов'язкова затримка для внутрішнього циклу запису EEPROM (зазвичай до 5-10 мс)
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return err;
}

// Читання масиву байтів з AT24C32
esp_err_t at24c32_read(i2c_master_dev_handle_t dev_handle, uint16_t mem_addr, uint8_t *data, size_t len) {
    uint8_t addr_buf[2];
    addr_buf[0] = (mem_addr >> 8) & 0xFF;
    addr_buf[1] = mem_addr & 0xFF;

    return i2c_master_transmit_receive(dev_handle, addr_buf, sizeof(addr_buf), data, len, -1);
}

void app_main(void)
{
    // 1. Ініціалізація шини I2C
    i2c_master_bus_config_t i2c_mst_config = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = I2C_MASTER_SCL_IO,
        .sda_io_num = I2C_MASTER_SDA_IO,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true, // Бажано мати і зовнішні підтяжки 4.7 кОм
    };
    i2c_master_bus_handle_t bus_handle;
    ESP_ERROR_CHECK(i2c_new_master_bus(&i2c_mst_config, &bus_handle));

    // 2. Додавання мікросхеми EEPROM AT24C32 на шину
    i2c_device_config_t eeprom_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = AT24C32_I2C_ADDR,
        .scl_speed_hz = I2C_MASTER_FREQ_HZ,
    };
    i2c_master_dev_handle_t eeprom_handle;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus_handle, &eeprom_cfg, &eeprom_handle));

    // --- Тест AT24C32 ---
    const char *test_str = "ESP32-S3 + AT24C32 OK!";
    uint16_t eeprom_addr = 0x0020; // Початок сторінки (кратно 32)
    char read_buf[32] = {0};

    ESP_LOGI(TAG, "Запис у EEPROM: '%s'", test_str);
    esp_err_t res = at24c32_write(eeprom_handle, eeprom_addr, (const uint8_t *)test_str, strlen(test_str) + 1);

    if (res == ESP_OK)
    {
        ESP_LOGI(TAG, "Запис успішний!");
        
        res = at24c32_read(eeprom_handle, eeprom_addr, (uint8_t *)read_buf, strlen(test_str) + 1);
        
        if (res == ESP_OK)
        {
            ESP_LOGI(TAG, "Зчитано з EEPROM: '%s'", read_buf);
        }
        else
        {
            ESP_LOGI(TAG, "Помилка. Зчитування не виконано!");    
        }
    }
    else
    {
        ESP_LOGI(TAG, "Помилка. Запис не виконано!");
    }
}
