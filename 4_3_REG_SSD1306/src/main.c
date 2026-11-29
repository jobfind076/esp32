#include "driver/i2c_master.h"
#include "esp_log.h"
#include "eng_font5x7.h"
#include "ukr_font5x7.h"
#include "freertos/FreeRTOS.h"
#include <string.h>

#define I2C_MASTER_SDA_PIN GPIO_NUM_8
#define I2C_MASTER_SCL_PIN GPIO_NUM_9
#define I2C_MASTER_NUM I2C_NUM_0
#define I2C_MASTER_FREQ_HZ 400000 // 400 кГц
#define SSD1306_I2C_ADDR 0x3C     // Або 0x3D

static const char *TAG = "REG_SSD1306";

// Приклад іконки 16x16 пікселів (смайлик, посторінковий формат)
static const uint8_t smiley_16x16[] = {
    // Верхні 8 рядків (Page 0)
    0xE0, 0x18, 0x04, 0x02, 0x02, 0x31, 0x31, 0x01, 0x01, 0x31, 0x31, 0x02, 0x02, 0x04, 0x18, 0xE0,
    // Нижні 8 рядків (Page 1)
    0x07, 0x18, 0x20, 0x44, 0x48, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x48, 0x44, 0x20, 0x18, 0x07};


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

    // 2. Додавання пристрою SSD1306 на шину
    i2c_device_config_t dev_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SSD1306_I2C_ADDR,
        .scl_speed_hz = I2C_MASTER_FREQ_HZ,
    };
    i2c_master_dev_handle_t dev_handle;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus_handle, &dev_config, &dev_handle));

    // 3. Послідовність ініціалізації 128x64
    ESP_LOGI(TAG, "Ініціалізація дисплея...");
    ssd1306_init(dev_handle);
    
    ssd1306_clear(dev_handle);

    // 4. Вивід тестового зображення (1024 байти для 128x64)
    // Кожен байт кодує вертикальний стовпчик із 8 пікселів
    static uint8_t graph_buffer[BUFFER_SIZE];
    memset(graph_buffer, 0xAA, sizeof(graph_buffer)); // Патерн 10101010 (горизонтальні смуги)

    ESP_LOGI(TAG, "Запис пікселів у пам'ять...");
    ESP_ERROR_CHECK(ssd1306_send_data(dev_handle, graph_buffer, sizeof(graph_buffer)));

    vTaskDelay(pdMS_TO_TICKS(3000));

    // 5. Очищаємо екран (чорний фон)
    memset(graph_buffer, 0x00, BUFFER_SIZE); // Очищаємо екран (чорний фон)

    // 6. Копіюємо смайлик 16x16 у центр екрана (X = 56, Page = 3 та 4)
    int start_x = (SSD1306_WIDTH - 16) / 2;
    memcpy(&graph_buffer[3 * SSD1306_WIDTH + start_x], &smiley_16x16[0], 16);
    memcpy(&graph_buffer[4 * SSD1306_WIDTH + start_x], &smiley_16x16[16], 16);

    // 7. Виводимо буфер на дисплей
    ssd1306_draw_buffer(dev_handle, graph_buffer);

    // 8. Виводимо текст на дисплей
    ssd1306_print_eng(dev_handle, 0, 0, "ESP-IDF SSD1306");
    ssd1306_print_ukr(dev_handle, 7, 0, "Слава УКРАЇНІ!");
}
