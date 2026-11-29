#include "driver/i2c_master.h"
#include "esp_log.h"
#include "eng_font5x7.h"
#include "ds1307.h"
#include "freertos/FreeRTOS.h"
#include <string.h>

#define I2C_MASTER_SDA_PIN GPIO_NUM_8
#define I2C_MASTER_SCL_PIN GPIO_NUM_9
#define I2C_MASTER_NUM I2C_NUM_0
#define I2C_MASTER_FREQ_HZ 100000 // 100 кГц
#define SSD1306_I2C_ADDR 0x3C     // Або 0x3D

static const char *TAG = "REG_SSD1306_DS1307";


void app_main(void)
{
    // 1. Налаштування шини I2C
    i2c_master_bus_config_t bus_config = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_MASTER_NUM,
        .scl_io_num = I2C_MASTER_SCL_PIN,
        .sda_io_num = I2C_MASTER_SDA_PIN,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus_handle;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &bus_handle));

    // 2. Додавання пристрою DS1307 на шину
    i2c_master_dev_handle_t ds1307_handle;
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DS1307_I2C_ADDR,
        .scl_speed_hz = I2C_MASTER_FREQ_HZ,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus_handle, &dev_cfg, &ds1307_handle));

    // 3. Початкове встановлення часу (закоментуйте після першого прошивання, якщо підключена батарейка CR2032)
    /*
    ds1307_time_t init_time = {
        .seconds = 50,
        .minutes = 01,
        .hours = 22,
        .day = 3, // Середа
        .date = 25,
        .month = 10,
        .year = 26 // 2026 рік
    };
    ESP_ERROR_CHECK(ds1307_set_time(ds1307_handle, &init_time));
    */

    // 3. Додавання пристрою SSD1306 на шину
    i2c_device_config_t dev_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SSD1306_I2C_ADDR,
        .scl_speed_hz = I2C_MASTER_FREQ_HZ,
    };
    i2c_master_dev_handle_t ssd1306_handle;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus_handle, &dev_config, &ssd1306_handle));

    // 3. Послідовність ініціалізації 128x64
    ESP_LOGI(TAG, "Ініціалізація дисплея...");
    ssd1306_init(ssd1306_handle);
    
    ssd1306_clear(ssd1306_handle);

    ds1307_time_t now;
    char time_str[32];
    char date_str[32];

    while(1)
    {
        if (ds1307_get_time(ds1307_handle, &now) == ESP_OK)
        {
            ESP_LOGI(TAG, "Дата: 20%02d-%02d-%02d | Час: %02d:%02d:%02d", now.year, now.month,
                        now.date, now.hours, now.minutes, now.seconds);

            snprintf(time_str, sizeof(time_str), "%02d:%02d:%02d", now.hours, now.minutes, now.seconds);
            snprintf(date_str, sizeof(date_str), "20%02d-%02d-%02d", now.year, now.month + 1, now.date);

            ssd1306_print_eng(ssd1306_handle, 0, 0, date_str);
            ssd1306_print_eng(ssd1306_handle, 2, 0, time_str);
        }
        else
        {
            ESP_LOGE(TAG, "Помилка читання DS1307. Перевірте підключення I2C та живлення 5В.");
            ssd1306_print_eng(ssd1306_handle, 0, 0, "DS1307 Error");
            return;
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
