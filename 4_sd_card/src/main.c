#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include <string.h>
#include <sys/stat.h>
#include <sys/unistd.h>

static const char *TAG = "SD_CARD_EXAMPLE";

// Точка монтування файлової системи
#define MOUNT_POINT "/sdcard"

// Визначення пінів SPI для ESP32-S3
#define PIN_NUM_MISO 13
#define PIN_NUM_MOSI 11
#define PIN_NUM_CLK 12
#define PIN_NUM_CS 10

void app_main(void)
{
    esp_err_t ret;

    // 1. Налаштування монтування файлової системи
    esp_vfs_fat_sdmmc_mount_config_t mount_config = {.format_if_mount_failed =
                                                         false, // Змініть на true, якщо треба форматувати нову карту
                                                     .max_files = 5,
                                                     .allocation_unit_size = 16 * 1024};

    sdmmc_card_t *card;
    const char mount_point[] = MOUNT_POINT;

    ESP_LOGI(TAG, "Ініціалізація SD-карти через SPI...");

    // 2. Конфігурація хоста (використовуємо SPI2_HOST, він же FSPI на ESP32-S3)
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = PIN_NUM_MOSI,
        .miso_io_num = PIN_NUM_MISO,
        .sclk_io_num = PIN_NUM_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4000,
    };

    // Ініціалізація шини SPI
    ret = spi_bus_initialize(host.slot, &bus_cfg, SDSPI_DEFAULT_DMA);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Помилка ініціалізації шини SPI.");
        return;
    }

    // 3. Налаштування слота SD-карти
    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = PIN_NUM_CS;
    slot_config.host_id = host.slot;

    // 4. Монтування файлової системи
    ESP_LOGI(TAG, "Монтування файлової системи...");
    ret = esp_vfs_fat_sdspi_mount(mount_point, &host, &slot_config, &mount_config, &card);

    if (ret != ESP_OK)
    {
        if (ret == ESP_FAIL)
        {
            ESP_LOGE(TAG, "Не вдалося змонтувати ФС. Перевірте форматування (має бути FAT32).");
        }
        else
        {
            ESP_LOGE(TAG, "Помилка ініціалізації карти (%s). Перевірте підтягуючі резистори (pull-up).",
                     esp_err_to_name(ret));
        }
        return;
    }
    ESP_LOGI(TAG, "Файлову систему успішно змонтовано!");

    // Вивід інформації про карту в консоль
    sdmmc_card_print_info(stdout, card);

    // 5. ЗАПИС У ФАЙЛ
    const char *file_path = MOUNT_POINT "/hello.txt";
    ESP_LOGI(TAG, "Відкриття файлу для запису: %s", file_path);

    FILE *f = fopen(file_path, "w");
    if (f == NULL)
    {
        ESP_LOGE(TAG, "Не вдалося відкрити файл для запису");
        return;
    }
    fprintf(f, "Привіт з ESP32-S3! Запис на SD-карту працює.\n");
    fclose(f);
    ESP_LOGI(TAG, "Файл успішно записано.");

    // 6. ЧИТАННЯ З ФАЙЛУ
    ESP_LOGI(TAG, "Читання файлу: %s", file_path);
    f = fopen(file_path, "r");
    if (f == NULL)
    {
        ESP_LOGE(TAG, "Не вдалося відкрити файл для читання");
        return;
    }

    char line[128];
    fgets(line, sizeof(line), f);
    fclose(f);

    // Видаляємо символ переносу рядка для гарного виводу
    char *pos = strchr(line, '\n');
    if (pos)
    {
        *pos = '\0';
    }
    ESP_LOGI(TAG, "Прочитано з файлу: '%s'", line);

    // 7. Розмонтування (робиться при завершенні роботи з картою)
    esp_vfs_fat_sdcard_unmount(mount_point, card);
    ESP_LOGI(TAG, "Карту розмонтовано.");

    // Звільнення шини SPI
    spi_bus_free(host.slot);
}
