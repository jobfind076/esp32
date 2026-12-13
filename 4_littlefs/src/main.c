// Enable LittleFS in menuconfig:
// Component config --> LittleFS --> Expose the raw upstream LittleFS API
// CONFIG_LITTLEFS_EXPOSE_RAW_API=y

#include "esp_littlefs.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "LITTLEFS_DEMO";

void app_main(void)
{
    ESP_LOGI(TAG, "Mounting LittleFS...");

    esp_vfs_littlefs_conf_t conf = {
        .base_path = "/littlefs",
        .partition_label = "storage", // Відповідає імені в partitions.csv
        .format_if_mount_failed = true,
        .dont_mount = false,
    };

    // Монтування файлової системи
    esp_err_t ret = esp_vfs_littlefs_register(&conf);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to mount or format filesystem");
        return;
    }

    // --- Читання попередньо записаного файлу ---
    ESP_LOGI(TAG, "Reading pre-flashed file...");
    FILE *f = fopen("/littlefs/hello.txt", "r");
    if (f == NULL)
    {
        ESP_LOGE(TAG, "Failed to open file for reading");
    }
    else
    {
        char line[128];
        if (fgets(line, sizeof(line), f))
        {
            // Видалення символу нового рядка
            line[strcspn(line, "\r\n")] = 0;
            ESP_LOGI(TAG, "Read from file: '%s'", line);
        }
        fclose(f);
    }

    // --- Запис нового файлу ---
    ESP_LOGI(TAG, "Writing new file...");
    f = fopen("/littlefs/test.txt", "w");
    if (f == NULL)
    {
        ESP_LOGE(TAG, "Failed to open file for writing");
    }
    else
    {
        fprintf(f, "Hello ESP32-S3 LittleFS!\n");
        fclose(f);
        ESP_LOGI(TAG, "File written");
    }

    // Демонтування
    esp_vfs_littlefs_unregister(conf.partition_label);
    ESP_LOGI(TAG, "Done");
}