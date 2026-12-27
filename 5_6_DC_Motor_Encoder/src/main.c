#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/pulse_cnt.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>

static const char *TAG = "DC_ENC_PWM";

// Налаштування пінів (змініть під вашу схему)
#define ENCODER_PIN_A 4
#define ENCODER_PIN_B 5
#define PWM_OUTPUT_PIN 2

// Налаштування PWM (LEDC)
#define LEDC_TIMER LEDC_TIMER_0
#define LEDC_MODE LEDC_LOW_SPEED_MODE
#define LEDC_CHANNEL LEDC_CHANNEL_0
#define LEDC_DUTY_RES LEDC_TIMER_10_BIT // Роздільна здатність: 0 - 1023
#define LEDC_FREQUENCY 1000             // Частота 1 кГц

// Межі лічильника енкодера
#define PCNT_HIGH_LIMIT 1000
#define PCNT_LOW_LIMIT -1

// Ініціалізація PWM (LEDC)
static void pwm_init(void)
{
    ledc_timer_config_t ledc_timer = {.speed_mode = LEDC_MODE,
                                      .duty_resolution = LEDC_DUTY_RES,
                                      .timer_num = LEDC_TIMER,
                                      .freq_hz = LEDC_FREQUENCY,
                                      .clk_cfg = LEDC_AUTO_CLK};
    ESP_ERROR_CHECK(ledc_timer_config(&ledc_timer));

    ledc_channel_config_t ledc_channel = {.speed_mode = LEDC_MODE,
                                          .channel = LEDC_CHANNEL,
                                          .timer_sel = LEDC_TIMER,
                                          .intr_type = LEDC_INTR_DISABLE,
                                          .gpio_num = PWM_OUTPUT_PIN,
                                          .duty = 0, // Початкове заповнення 0%
                                          .hpoint = 0};
    ESP_ERROR_CHECK(ledc_channel_config(&ledc_channel));
}

// Ініціалізація апаратного лічильника для енкодера (PCNT)
static pcnt_unit_handle_t encoder_init(void)
{
    pcnt_unit_config_t unit_config = {
        .high_limit = PCNT_HIGH_LIMIT,
        .low_limit = PCNT_LOW_LIMIT,
    };
    pcnt_unit_handle_t pcnt_unit = NULL;
    ESP_ERROR_CHECK(pcnt_new_unit(&unit_config, &pcnt_unit));

    // Апаратний фільтр брязкоту контактів (ігнорує імпульси коротші за 1 мкс)
    pcnt_glitch_filter_config_t filter_config = {
        .max_glitch_ns = 1000,
    };
    ESP_ERROR_CHECK(pcnt_unit_set_glitch_filter(pcnt_unit, &filter_config));

    // Канал A
    pcnt_chan_config_t chan_a_config = {
        .edge_gpio_num = ENCODER_PIN_A,
        .level_gpio_num = ENCODER_PIN_B,
    };
    pcnt_channel_handle_t pcnt_chan_a = NULL;
    ESP_ERROR_CHECK(pcnt_new_channel(pcnt_unit, &chan_a_config, &pcnt_chan_a));

    // Канал B (для повного квадратурного декодування x4)
    pcnt_chan_config_t chan_b_config = {
        .edge_gpio_num = ENCODER_PIN_B,
        .level_gpio_num = ENCODER_PIN_A,
    };
    pcnt_channel_handle_t pcnt_chan_b = NULL;
    ESP_ERROR_CHECK(pcnt_new_channel(pcnt_unit, &chan_b_config, &pcnt_chan_b));

    // Налаштування реакції на фронти сигналів
    ESP_ERROR_CHECK(pcnt_channel_set_edge_action(pcnt_chan_a, PCNT_CHANNEL_EDGE_ACTION_DECREASE,
                                                 PCNT_CHANNEL_EDGE_ACTION_INCREASE));
    ESP_ERROR_CHECK(
        pcnt_channel_set_level_action(pcnt_chan_a, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE));

    ESP_ERROR_CHECK(pcnt_channel_set_edge_action(pcnt_chan_b, PCNT_CHANNEL_EDGE_ACTION_INCREASE,
                                                 PCNT_CHANNEL_EDGE_ACTION_DECREASE));
    ESP_ERROR_CHECK(
        pcnt_channel_set_level_action(pcnt_chan_b, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE));

    // Запуск лічильника
    ESP_ERROR_CHECK(pcnt_unit_enable(pcnt_unit));
    ESP_ERROR_CHECK(pcnt_unit_clear_count(pcnt_unit));
    ESP_ERROR_CHECK(pcnt_unit_start(pcnt_unit));

    return pcnt_unit;
}

void app_main(void)
{
    pwm_init();
    pcnt_unit_handle_t encoder = encoder_init();

    int pulse_count = 0;
    int last_count = 0;
    int pwm_duty = 0;
    const int max_duty = (1 << LEDC_DUTY_RES) - 1; // 1023 для 10 біт

    ESP_LOGI(TAG, "Старт системи. Обертайте енкодер...");

    while (1)
    {
        // Отримуємо поточне значення з апаратного лічильника
        ESP_ERROR_CHECK(pcnt_unit_get_count(encoder, &pulse_count));

        if (pulse_count != last_count)
        {
            int diff = pulse_count - last_count;
            last_count = pulse_count;

            // Крок зміни PWM (множник 10 для швидшого регулювання)
            pwm_duty += diff * 10;

            // Обмеження значень в межах [0 ... 1023]
            if (pwm_duty > max_duty)
                pwm_duty = max_duty;
            if (pwm_duty < 0)
                pwm_duty = 0;

            // Застосування нового значення ШІМ
            ESP_ERROR_CHECK(ledc_set_duty(LEDC_MODE, LEDC_CHANNEL, pwm_duty));
            ESP_ERROR_CHECK(ledc_update_duty(LEDC_MODE, LEDC_CHANNEL));

            ESP_LOGI(TAG, "Енкодер: %d | PWM Duty: %d / %d", pulse_count, pwm_duty, max_duty);
        }

        vTaskDelay(pdMS_TO_TICKS(20)); // Опитування кожні 20 мс
    }
}
