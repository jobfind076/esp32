#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "bme280.h"
#include "relay.h"
#include "sg90.h"
#include "uart.h"
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

// Налаштування GPIO
#define RELAY_GPIO GPIO_NUM_4
#define PWM_GPIO GPIO_NUM_5

// Налаштування I2C
#define I2C_MASTER_NUM I2C_NUM_0
#define I2C_SDA_GPIO GPIO_NUM_8
#define I2C_SCL_GPIO GPIO_NUM_9
#define I2C_FREQ_HZ 100000

// Налаштування ADC
#define ADC_CHANNEL ADC_CHANNEL_0 // GPIO 1 на ESP32-S3

// Налаштування UART DMA
#define UART_PORT_NUM UART_NUM_1 // Використовуємо UART1, щоб не заважати логам на UART0
#define UART_TX_PIN 17
#define UART_RX_PIN 18
#define UART_BAUD_RATE 115200 // Висока швидкість для потоку ADC
#define UART_BUF_SIZE 1024

// Адреси I2C
#define BME280_ADDR 0x76 // Якщо не знайдено, змініть на 0x77
#define DS1307_ADDR 0x68

const char *TAG = "LOGGER";

// Стан системи
typedef struct
{
    float temp_threshold;
    int light_threshold;
    bool manual_override;
    bool manual_relay_state;
    int manual_pwm_percent;
} system_config_t;

static system_config_t sys_cfg = {.temp_threshold = 28.0f,
                                  .light_threshold = 2000,
                                  .manual_override = true,
                                  .manual_relay_state = false,
                                  .manual_pwm_percent = 0};

static SemaphoreHandle_t g_cfg_mutex;
static QueueHandle_t g_sensor_trigger_queue;
static adc_oneshot_unit_handle_t g_adc1_handle;
static i2c_master_bus_handle_t g_i2c_bus_handle;

// --- 1. Ініціалізація RTC (Встановлення початкового часу) ---
void init_rtc_time(void)
{
    // Встановлюємо початковий час (наприклад, 2026-12-07 14:30:00)
    struct tm tm = {.tm_year = 2026 - 1900,
                    .tm_mon = 11, // Грудень (0-11)
                    .tm_mday = 1,
                    .tm_hour = 14,
                    .tm_min = 30,
                    .tm_sec = 0};
    time_t t = mktime(&tm);
    struct timeval now = {.tv_sec = t};
    settimeofday(&now, NULL);
}

void get_timestamp_str(char *buf, size_t max_len)
{
    time_t now;
    struct tm timeinfo;
    time(&now);
    localtime_r(&now, &timeinfo);
    strftime(buf, max_len, "%Y-%m-%d %H:%M:%S", &timeinfo);
}

// --- Ініціалізація ADC ---
void init_sensors(void)
{
    // ADC (Фоторезистор / аналоговий датчик)
    adc_oneshot_unit_init_cfg_t init_config1 = {.unit_id = ADC_UNIT_1};
    adc_oneshot_new_unit(&init_config1, &g_adc1_handle);

    adc_oneshot_chan_cfg_t config = {
        .bitwidth = ADC_BITWIDTH_DEFAULT,
        .atten = ADC_ATTEN_DB_12, // Діапазон до ~3.1В
    };
    adc_oneshot_config_channel(g_adc1_handle, ADC_CHANNEL, &config);

    bme280_init(g_i2c_bus_handle, BME280_ADDR, I2C_FREQ_HZ);
}

// Імітація зчитування I2C датчика (замініть на реальний запит до BME280/SHT31)
float read_i2c_temperature(void)
{
    uint8_t raw_data[8];
    float temperature = 0.0f;

    esp_err_t res = bme280_read_regs(REG_PRESS_MSB, raw_data, 8);

    if (res == ESP_OK)
    {
        int32_t adc_T = (raw_data[3] << 12) | (raw_data[4] << 4) | (raw_data[5] >> 4);
        temperature = compensate_temp(adc_T);

        return temperature;
    }
    else
    {
        // Приклад: i2c_master_transmit_receive(...)
        return 0; //24.5f + (rand() % 60) / 10.0f; // Генерує 24.5 .. 30.4 °C для тесту
    }
}

// --- Колбек періодичного таймера (неблокуючий) ---
void periodic_timer_callback(void *arg)
{
    uint8_t dummy = 1;
    xQueueSendFromISR(g_sensor_trigger_queue, &dummy, NULL);
}

// --- Задача опитування датчиків та логіки керування ---
void sensor_task(void *pvParameters)
{
    uint8_t trigger;
    char time_str[32];

    while (1)
    {
        // Чекаємо сигналу від таймера без навантаження на CPU
        if (xQueueReceive(g_sensor_trigger_queue, &trigger, portMAX_DELAY))
        {
            int raw_light = 0;
            adc_oneshot_read(g_adc1_handle, ADC_CHANNEL, &raw_light);
            float temp = read_i2c_temperature();

            xSemaphoreTake(g_cfg_mutex, portMAX_DELAY);
            bool relay_out = false;
            int pwm_out = 0;

            if (sys_cfg.manual_override)
            {
                relay_out = sys_cfg.manual_relay_state;
                pwm_out = sys_cfg.manual_pwm_percent;
            }
            else
            {
                // Автоматичний режим за порогами
                relay_out = (temp >= sys_cfg.temp_threshold);
                pwm_out = (raw_light < sys_cfg.light_threshold) ? 80 : 0; // Якщо темно -> 80% потужності
            }
            bool is_manual = sys_cfg.manual_override;
            xSemaphoreGive(g_cfg_mutex);

            // Застосовуємо стани до периферії
            relay_switch(RELAY_GPIO, relay_out ? 1 : 0);
            sg90_set_pwm_percent(pwm_out);

            // Вивід у термінал з міткою часу RTC
            get_timestamp_str(time_str, sizeof(time_str));
            printf("[%s] TEMP: %.1f C | LIGHT(ADC): %d | MODE: %s | RELAY: %s | PWM: %d%%\n", time_str, temp, raw_light,
                   is_manual ? "MANUAL" : "AUTO", relay_out ? "ON" : "OFF", pwm_out);
        }
    }
}

// --- Задача парсингу текстового протоколу (UART / USB Serial) ---
void console_task(void *pvParameters)
{
    char line[128];
    int pos = 0;

    printf("\n--- Система готова. Доступні команди: ---\n");
    printf("SET TEMP <val>  - задати поріг температури (напр. SET TEMP 27.5)\n");
    printf("SET LIGHT <val> - задати поріг АЦП освітленості (0-4095)\n");
    printf("RELAY <ON|OFF>  - ручне керування реле\n");
    printf("PWM <0-100>     - ручне керування ШІМ (%%)\n");
    printf("MODE AUTO       - повернути автоматичний режим\n\n");

    while (1)
    {
        int c = fgetc(stdin);
        if (c != EOF)
        {
            if (c == '\n' || c == '\r')
            {
                if (pos > 0)
                {
                    line[pos] = '\0';
                    pos = 0;

                    if (xSemaphoreTake(g_cfg_mutex, portMAX_DELAY) == pdTRUE)
                    {
                        if (strncmp(line, "SET TEMP ", 9) == 0)
                        {
                            sys_cfg.temp_threshold = strtof(line + 9, NULL);
                            printf(">> OK: Поріг температури = %.1f C\n", sys_cfg.temp_threshold);
                        }
                        else if (strncmp(line, "SET LIGHT ", 10) == 0)
                        {
                            sys_cfg.light_threshold = atoi(line + 10);
                            printf(">> OK: Поріг освітленості = %d\n", sys_cfg.light_threshold);
                        }
                        else if (strcmp(line, "RELAY ON") == 0)
                        {
                            sys_cfg.manual_override = true;
                            sys_cfg.manual_relay_state = true;
                            printf(">> OK: Реле увімкнено вручну (MODE: MANUAL)\n");
                        }
                        else if (strcmp(line, "RELAY OFF") == 0)
                        {
                            sys_cfg.manual_override = true;
                            sys_cfg.manual_relay_state = false;
                            printf(">> OK: Реле вимкнено вручну (MODE: MANUAL)\n");
                        }
                        else if (strncmp(line, "PWM ", 4) == 0)
                        {
                            sys_cfg.manual_override = true;
                            sys_cfg.manual_pwm_percent = atoi(line + 4);
                            printf(">> OK: ШІМ = %d%% (MODE: MANUAL)\n", sys_cfg.manual_pwm_percent);
                        }
                        else if (strcmp(line, "MODE AUTO") == 0)
                        {
                            sys_cfg.manual_override = false;
                            printf(">> OK: Увімкнено автоматичний режим\n");
                        }
                        else
                        {
                            printf(">> ERR: Невідома команда '%s'\n", line);
                        }
                        xSemaphoreGive(g_cfg_mutex);
                    }
                    else
                    {
                        // Timed out waiting for the mutex
                    }
                }
            }
            else if (pos < sizeof(line) - 1)
            {
                line[pos++] = (char)c;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(20)); // Запобігаємо спрацюванню Watchdog
    }
}

esp_err_t init_i2c(gpio_num_t gpio_sda, gpio_num_t gpio_scl)
{
    // Налаштування шини I2C
    i2c_master_bus_config_t bus_config = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_MASTER_NUM,
        .scl_io_num = gpio_scl,
        .sda_io_num = gpio_sda,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };

    return i2c_new_master_bus(&bus_config, &g_i2c_bus_handle);
}

void app_main(void)
{
    // 1. Вимикаємо буферизацію для миттєвого виводу printf
    setvbuf(stdout, NULL, _IONBF, 0);

    // 2. Переводимо stdin у неблокуючий режим (важливо для FreeRTOS!)
    int flags = fcntl(fileno(stdin), F_GETFL, 0);
    fcntl(fileno(stdin), F_SETFL, flags | O_NONBLOCK);

    g_cfg_mutex = xSemaphoreCreateMutex();

    if (g_cfg_mutex == NULL)
    {
        ESP_LOGE(TAG, "Error with mutex alloc!");
        return;
    }

    g_sensor_trigger_queue = xQueueCreate(5, sizeof(uint8_t));

    if (g_sensor_trigger_queue == NULL)
    {
        ESP_LOGE(TAG, "Error with g_sensor_trigger_queue!");
        return;
    }

    // i2c
    ESP_ERROR_CHECK(init_i2c(I2C_SDA_GPIO, I2C_SCL_GPIO));

    // uart1
    ESP_ERROR_CHECK(
        init_uart_8N1(UART_PORT_NUM, UART_BAUD_RATE, UART_RX_PIN, UART_TX_PIN, UART_BUF_SIZE, 0, 0, NULL, 0));

    init_rtc_time();

    ESP_ERROR_CHECK(
        sg90_init(PWM_GPIO, SERVO_MODE, SERVO_TIMER, SERVO_DUTY_RES, SERVO_FREQ_HZ, LEDC_AUTO_CLK, SERVO_CHANNEL));

    relay_init(RELAY_GPIO, 0);

    init_sensors();

    // Створення паралельних задач
    xTaskCreate(sensor_task, "sensor_task", 4096, NULL, 5, NULL);
    xTaskCreate(console_task, "console_task", 4096, NULL, 4, NULL);

    // Налаштування апаратного таймера на 2 секунди (2 000 000 мкс)
    const esp_timer_create_args_t timer_args = {.callback = &periodic_timer_callback, .name = "sensor_poll_timer"};
    esp_timer_handle_t periodic_timer;
    esp_timer_create(&timer_args, &periodic_timer);
    esp_timer_start_periodic(periodic_timer, 2000000);
}
