#include "esp_log.h"
#include "esp_spiffs.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "SPIFFS_DEMO";
#define BASE_PATH "/spiffs"

void app_main(void)
{
    ESP_LOGI(TAG, "Початок монтування SPIFFS...");

    // 1. Налаштування та монтування SPIFFS
    esp_vfs_spiffs_conf_t conf = {
        .base_path = BASE_PATH,        // Точка монтування в VFS
        .partition_label = "storage",  // Назва розділу з partitions.csv
        .max_files = 5,                // Максимальна кількість одночасно відкритих файлів
        .format_if_mount_failed = true // Автоматичне форматування, якщо монтування не вдалося (зручно для розробки)
    };

    esp_err_t ret = esp_vfs_spiffs_register(&conf);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Не вдалося змонтувати SPIFFS (%s)", esp_err_to_name(ret));
        return;
    }

    // Отримання інформації про розділ (необов'язково)
    size_t total = 0, used = 0;
    esp_spiffs_info(conf.partition_label, &total, &used);
    ESP_LOGI(TAG, "Розмір розділу: всього %d, використано %d", total, used);

    // 2. Запис текстового файлу
    ESP_LOGI(TAG, "Запис файлу...");
    FILE *f = fopen(BASE_PATH "/hello.txt", "w");
    if (f == NULL)
    {
        ESP_LOGE(TAG, "Не вдалося відкрити файл для запису");
        return;
    }
    fprintf(f, "Привіт, ESP32-S3!\n");
    fprintf(f, "Це тестовий текстовий файл.\n");
    fclose(f);
    ESP_LOGI(TAG, "Запис завершено");

    // 3. Читання текстового файлу
    ESP_LOGI(TAG, "Читання файлу...");
    f = fopen(BASE_PATH "/hello.txt", "r");
    if (f == NULL)
    {
        ESP_LOGE(TAG, "Не вдалося відкрити файл для читання");
        return;
    }

    char line[128];
    while (fgets(line, sizeof(line), f) != NULL)
    {
        // Видалення символу нового рядка для красивого виводу
        line[strcspn(line, "\n")] = 0;
        ESP_LOGI(TAG, "Прочитано: %s", line);
    }
    fclose(f);

    // 4. Розмонтування SPIFFS (зазвичай не потрібно викликати в кінці app_main, але корисно для демонстрації)
    esp_vfs_spiffs_unregister(conf.partition_label);
    ESP_LOGI(TAG, "SPIFFS розмонтовано");
}