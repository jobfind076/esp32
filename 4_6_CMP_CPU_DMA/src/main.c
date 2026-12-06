#include "esp_async_memcpy.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "DMA_BENCHMARK";

// Розміри тестових блоків
#define SMALL_SIZE 64          // 64 байт (малий блок)
#define LARGE_SIZE (32 * 1024) // 32 КБ (великий блок)

static SemaphoreHandle_t dma_done_sem;

// Колбек, який викликається з переривання (ISR) після завершення DMA
static bool IRAM_ATTR dma_callback(async_memcpy_handle_t mcp_hdl, async_memcpy_event_t *event, void *cb_args)
{
    BaseType_t high_task_wakeup = pdFALSE;
    xSemaphoreGiveFromISR(dma_done_sem, &high_task_wakeup);
    return high_task_wakeup == pdTRUE;
}

// Імітація корисного навантаження на CPU (математичні обчислення)
static uint32_t do_cpu_work(uint32_t iterations)
{
    volatile uint32_t acc = 0;
    for (uint32_t i = 0; i < iterations; i++)
    {
        acc += (i * 3) ^ (i >> 2);
    }
    return acc;
}

void run_benchmark(async_memcpy_handle_t driver, size_t block_size, const char *label)
{
    // Виділяємо буфери у внутрішній DMA-сумісній SRAM
    uint8_t *src = heap_caps_malloc(block_size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    uint8_t *dst = heap_caps_malloc(block_size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);

    if (!src || !dst)
    {
        ESP_LOGE(TAG, "Помилка виділення пам'яті для %s", label);
        return;
    }

    memset(src, 0xAA, block_size);
    memset(dst, 0x00, block_size);

    // 1. Тест звичайного копіювання CPU (memcpy)
    int64_t t_start = esp_timer_get_time();
    memcpy(dst, src, block_size);
    int64_t cpu_copy_time = esp_timer_get_time() - t_start;

    // 2. Тест апаратного DMA (блокуюче очікування завершення)
    memset(dst, 0x00, block_size);
    t_start = esp_timer_get_time();
    ESP_ERROR_CHECK(esp_async_memcpy(driver, dst, src, block_size, dma_callback, NULL));
    xSemaphoreTake(dma_done_sem, portMAX_DELAY);
    int64_t dma_copy_time = esp_timer_get_time() - t_start;

    // 3. Концептуальна перевага: DMA + паралельна робота CPU
    memset(dst, 0x00, block_size);
    t_start = esp_timer_get_time();
    ESP_ERROR_CHECK(esp_async_memcpy(driver, dst, src, block_size, dma_callback, NULL));
    // Поки контролер GDMA переганяє байти шиною, ядро CPU виконує розрахунки
    uint32_t calc_res = do_cpu_work(5000);
    xSemaphoreTake(dma_done_sem, portMAX_DELAY);
    int64_t dma_parallel_time = esp_timer_get_time() - t_start;

    // Перевірка цілісності даних
    bool valid = (memcmp(src, dst, block_size) == 0);

    ESP_LOGI(TAG, "=== %s (%d байт) | Валідність: %s ===", label, block_size, valid ? "OK" : "FAIL");
    ESP_LOGI(TAG, "  CPU memcpy (блокує ядро):        %lld мкс", cpu_copy_time);
    ESP_LOGI(TAG, "  DMA копіювання (очікування):     %lld мкс", dma_copy_time);
    ESP_LOGI(TAG, "  DMA + паралельні обчислення CPU: %lld мкс (res=%lu)", dma_parallel_time, calc_res);

    heap_caps_free(src);
    heap_caps_free(dst);
}

void app_main(void)
{
    dma_done_sem = xSemaphoreCreateBinary();

    // Ініціалізація контролера GDMA для пам'ять-у-пам'ять
    async_memcpy_config_t config = ASYNC_MEMCPY_DEFAULT_CONFIG();
    config.backlog = 8;
    async_memcpy_handle_t driver = NULL;
    ESP_ERROR_CHECK(esp_async_memcpy_install(&config, &driver));

    vTaskDelay(pdMS_TO_TICKS(1000));

    run_benchmark(driver, SMALL_SIZE, "МАЛИЙ БЛОК");
    printf("\n");
    run_benchmark(driver, LARGE_SIZE, "ВЕЛИКИЙ БЛОК");

    ESP_ERROR_CHECK(esp_async_memcpy_uninstall(driver));
}
