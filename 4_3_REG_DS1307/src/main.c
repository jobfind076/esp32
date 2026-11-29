#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdbool.h>
#include <stdio.h>

static const char *TAG = "DS1307_RTC";

// Налаштування I2C для ESP32-S3 (можна змінити на будь-які вільні GPIO)
#define I2C_MASTER_SCL_IO 9
#define I2C_MASTER_SDA_IO 8
#define I2C_MASTER_FREQ_HZ 100000 // DS1307 підтримує максимум 100 кГц (Standard Mode)
#define DS1307_I2C_ADDR 0x68

// Регістри DS1307
#define DS1307_REG_SECONDS 0x00
#define DS1307_REG_RAM_ALARM 0x08 // Використаємо перший байт NVRAM для збереження будильника

typedef struct
{
    uint8_t seconds;
    uint8_t minutes;
    uint8_t hours;
    uint8_t day;
    uint8_t date;
    uint8_t month;
    uint8_t year;
} ds1307_time_t;

typedef struct
{
    uint8_t hours;
    uint8_t minutes;
    bool enabled;
    bool triggered;
} soft_alarm_t;

static i2c_master_dev_handle_t ds1307_handle;

// Допоміжні функції конвертації BCD <-> DEC
static uint8_t dec_to_bcd(uint8_t val)
{
    return ((val / 10) << 4) | (val % 10);
}

static uint8_t bcd_to_dec(uint8_t val)
{
    return ((val >> 4) * 10) + (val & 0x0F);
}

// Запис часу в регістри 0x00..0x06
esp_err_t ds1307_set_time(const ds1307_time_t *time)
{
    uint8_t write_buf[8];
    write_buf[0] = DS1307_REG_SECONDS;               // Початковий регістр
    write_buf[1] = dec_to_bcd(time->seconds) & 0x7F; // Біт 7 (CH) = 0, щоб запустити генератор
    write_buf[2] = dec_to_bcd(time->minutes);
    write_buf[3] = dec_to_bcd(time->hours) & 0x3F; // 24-годинний формат (біт 6 = 0)
    write_buf[4] = dec_to_bcd(time->day);
    write_buf[5] = dec_to_bcd(time->date);
    write_buf[6] = dec_to_bcd(time->month);
    write_buf[7] = dec_to_bcd(time->year);

    return i2c_master_transmit(ds1307_handle, write_buf, sizeof(write_buf), pdMS_TO_TICKS(100));
}

// Читання часу з регістрів 0x00..0x06
esp_err_t ds1307_get_time(ds1307_time_t *time)
{
    uint8_t reg = DS1307_REG_SECONDS;
    uint8_t data[7];

    esp_err_t err = i2c_master_transmit_receive(ds1307_handle, &reg, 1, data, sizeof(data), pdMS_TO_TICKS(100));
    if (err != ESP_OK)
        return err;

    time->seconds = bcd_to_dec(data[0] & 0x7F); // Маскуємо біт CH
    time->minutes = bcd_to_dec(data[1] & 0x7F);
    time->hours = bcd_to_dec(data[2] & 0x3F); // Для 24-годинного режиму
    time->day = bcd_to_dec(data[3] & 0x07);
    time->date = bcd_to_dec(data[4] & 0x3F);
    time->month = bcd_to_dec(data[5] & 0x1F);
    time->year = bcd_to_dec(data[6]);

    return ESP_OK;
}

// Збереження налаштувань будильника в NVRAM мікросхеми (регістри 0x08..0x0A)
esp_err_t ds1307_save_alarm_to_nvram(const soft_alarm_t *alarm)
{
    uint8_t buf[4] = {DS1307_REG_RAM_ALARM, alarm->hours, alarm->minutes, alarm->enabled ? 1 : 0};
    return i2c_master_transmit(ds1307_handle, buf, sizeof(buf), pdMS_TO_TICKS(100));
}

// Зчитування будильника з NVRAM після перезавантаження
esp_err_t ds1307_load_alarm_from_nvram(soft_alarm_t *alarm)
{
    uint8_t reg = DS1307_REG_RAM_ALARM;
    uint8_t data[3];
    esp_err_t err = i2c_master_transmit_receive(ds1307_handle, &reg, 1, data, sizeof(data), pdMS_TO_TICKS(100));
    if (err == ESP_OK)
    {
        alarm->hours = data[0];
        alarm->minutes = data[1];
        alarm->enabled = (data[2] == 1);
        alarm->triggered = false;
    }
    return err;
}

void app_main(void)
{
    // 1. Ініціалізація шини I2C
    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = I2C_MASTER_SCL_IO,
        .sda_io_num = I2C_MASTER_SDA_IO,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true, // Бажано також мати зовнішні резистори 4.7 кОм
    };
    i2c_master_bus_handle_t bus_handle;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus_handle));

    // 2. Додавання пристрою DS1307 на шину
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DS1307_I2C_ADDR,
        .scl_speed_hz = I2C_MASTER_FREQ_HZ,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus_handle, &dev_cfg, &ds1307_handle));

    // 3. Початкове встановлення часу (закоментуйте після першого прошивання, якщо підключена батарейка CR2032)
    ds1307_time_t init_time = {
        .seconds = 50,
        .minutes = 57,
        .hours = 17,
        .day = 3, // Середа
        .date = 25,
        .month = 11,
        .year = 26 // 2026 рік
    };
    ESP_ERROR_CHECK(ds1307_set_time(&init_time));

    // 4. Встановлення будильника на 14:30 та запис його в NVRAM DS1307
    soft_alarm_t alarm = {.hours = 17, .minutes = 58, .enabled = true, .triggered = false};
    ds1307_save_alarm_to_nvram(&alarm);

    ds1307_time_t current_time;

    while (1)
    {
        if (ds1307_get_time(&current_time) == ESP_OK)
        {
            ESP_LOGI(TAG, "Дата: 20%02d-%02d-%02d | Час: %02d:%02d:%02d", current_time.year, current_time.month,
                     current_time.date, current_time.hours, current_time.minutes, current_time.seconds);

            // Перевірка програмного будильника
            if (alarm.enabled && current_time.hours == alarm.hours && current_time.minutes == alarm.minutes &&
                current_time.seconds == 0 && !alarm.triggered)
            {

                alarm.triggered = true;
                ESP_LOGW(TAG, ">>> БУДИЛЬНИК СПРАЦЮВАВ! (%02d:%02d) <<<", alarm.hours, alarm.minutes);
                // Тут можна увімкнути зумер, реле або сповіщення
            }

            // Скидання прапорця спрацювання на наступній хвилині
            if (current_time.minutes != alarm.minutes)
            {
                alarm.triggered = false;
            }
        }
        else
        {
            ESP_LOGE(TAG, "Помилка читання DS1307. Перевірте підключення I2C та живлення 5В.");
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
