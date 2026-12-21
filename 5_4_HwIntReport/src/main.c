#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <stdint.h>
#include <stdio.h>

#define INTERRUPT_PIN GPIO_NUM_0 // Кнопка BOOT на платах ESP32-S3

static const char *TAG = "GPIO_ISR";
static QueueHandle_t gpio_evt_queue = NULL;

// Обробник апаратного переривання (виконується в IRAM)
static void IRAM_ATTR gpio_isr_handler(void *arg)
{
    static uint32_t interrupt_counter = 0;

    //uint32_t gpio_num = (uint32_t)arg;
    interrupt_counter++;

    // Відправляємо номер піна в чергу, щоб розбудити основну задачу
    xQueueSendFromISR(gpio_evt_queue, &interrupt_counter, NULL);
}

// Задача FreeRTOS для виведення інформації
static void print_task(void *arg)
{
    uint32_t count;
    for (;;)
    {
        // Очікуємо на подію з переривання (задача спить і не навантажує CPU)
        if (xQueueReceive(gpio_evt_queue, &count, portMAX_DELAY))
        {
            // Безпечно виводимо інформацію вже поза межами переривання
            ESP_LOGI(TAG, "Переривання на GPIO[0]! Загальна кількість: %lu", count);
        }
    }
}

void app_main(void)
{
    // 1. Налаштування конфігурації піна
    gpio_config_t io_conf = {
        .intr_type = GPIO_INTR_NEGEDGE, // Переривання по спаду фронту (1 -> 0)
        .mode = GPIO_MODE_INPUT,        // Режим входу
        .pin_bit_mask = (1ULL << INTERRUPT_PIN),
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .pull_up_en = GPIO_PULLUP_ENABLE // Вмикаємо внутрішню підтяжку до 3.3V
    };
    gpio_config(&io_conf);

    // 2. Створення черги для передачі подій з ISR у задачу
    gpio_evt_queue = xQueueCreate(10, sizeof(uint32_t));

    // 3. Запуск задачі обробки та виводу
    xTaskCreate(print_task, "print_task", 2048, NULL, 20, NULL);

    // 4. Встановлення сервісу GPIO ISR та прив'язка обробника до піна
    gpio_install_isr_service(0);
    gpio_isr_handler_add(INTERRUPT_PIN, gpio_isr_handler, (void *)INTERRUPT_PIN);

    ESP_LOGI(TAG, "Очікування переривань на GPIO %d (натисніть кнопку BOOT)...", INTERRUPT_PIN);
}
