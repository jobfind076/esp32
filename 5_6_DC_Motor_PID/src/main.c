#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/pulse_cnt.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <stdio.h>

static const char *TAG = "PID_P_ONLY";

// ========== Конфігурація пінів ==========
#define MOTOR_PWM_GPIO GPIO_NUM_4
#define ENCODER_A_GPIO GPIO_NUM_5
#define ENCODER_B_GPIO GPIO_NUM_6

// ========== Параметри ШІМ ==========
#define LEDC_TIMER LEDC_TIMER_0
#define LEDC_MODE LEDC_LOW_SPEED_MODE
#define LEDC_CHANNEL LEDC_CHANNEL_0
#define LEDC_DUTY_RES LEDC_TIMER_10_BIT
#define LEDC_FREQ_HZ 20000
#define PWM_MAX 1023

// ========== Параметри PCNT ==========
#define PCNT_HIGH_LIMIT 30000
#define PCNT_LOW_LIMIT -30000
#define PULSES_PER_REV 20.0f // KY-040: 20 фіксацій/оберт, 4X = 80 лічильників/оберт

// ========== Параметри PID ==========
#define CONTROL_TS_MS 50 // Період циклу керування 50 мс
#define CONTROL_TS_S 0.05f
#define KP 8.0f                // Тільки P
#define KI 0.0f                // Вимкнено
#define KD 0.0f                // Вимкнено
#define SETPOINT_RPM 60.0f     // Цільова швидкість 60 об/хв
#define RPM_MIN_THRESHOLD 5.0f // Мертва зона: нижче цього значення двигун зупиняється

static pcnt_unit_handle_t pcnt_unit = NULL;

// ---------- Ініціалізація ШІМ ----------
static void motor_pwm_init(void)
{
    ledc_timer_config_t timer_cfg = {
        .speed_mode = LEDC_MODE,
        .timer_num = LEDC_TIMER,
        .duty_resolution = LEDC_DUTY_RES,
        .freq_hz = LEDC_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer_cfg));

    ledc_channel_config_t ch_cfg = {
        .gpio_num = MOTOR_PWM_GPIO,
        .speed_mode = LEDC_MODE,
        .channel = LEDC_CHANNEL,
        .timer_sel = LEDC_TIMER,
        .intr_type = LEDC_INTR_DISABLE,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ch_cfg));
}

static void motor_set_duty(int duty)
{
    if (duty < 0)
        duty = 0;
    if (duty > PWM_MAX)
        duty = PWM_MAX;
    ledc_set_duty(LEDC_MODE, LEDC_CHANNEL, duty);
    ledc_update_duty(LEDC_MODE, LEDC_CHANNEL);
}

// ---------- Ініціалізація PCNT ----------
static void encoder_pcnt_init(void)
{
    pcnt_unit_config_t unit_cfg = {
        .high_limit = PCNT_HIGH_LIMIT,
        .low_limit = PCNT_LOW_LIMIT,
    };
    ESP_ERROR_CHECK(pcnt_new_unit(&unit_cfg, &pcnt_unit));

    pcnt_chan_config_t chan_a_cfg = {
        .edge_gpio_num = ENCODER_A_GPIO,
        .level_gpio_num = ENCODER_B_GPIO,
    };
    pcnt_channel_handle_t chan_a = NULL;
    ESP_ERROR_CHECK(pcnt_new_channel(pcnt_unit, &chan_a_cfg, &chan_a));

    pcnt_chan_config_t chan_b_cfg = {
        .edge_gpio_num = ENCODER_B_GPIO,
        .level_gpio_num = ENCODER_A_GPIO,
    };
    pcnt_channel_handle_t chan_b = NULL;
    ESP_ERROR_CHECK(pcnt_new_channel(pcnt_unit, &chan_b_cfg, &chan_b));

    ESP_ERROR_CHECK(
        pcnt_channel_set_edge_action(chan_a, PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_DECREASE));
    ESP_ERROR_CHECK(
        pcnt_channel_set_level_action(chan_a, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE));

    ESP_ERROR_CHECK(
        pcnt_channel_set_edge_action(chan_b, PCNT_CHANNEL_EDGE_ACTION_DECREASE, PCNT_CHANNEL_EDGE_ACTION_INCREASE));
    ESP_ERROR_CHECK(
        pcnt_channel_set_level_action(chan_b, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE));

    ESP_ERROR_CHECK(pcnt_unit_add_watch_point(pcnt_unit, PCNT_HIGH_LIMIT));
    ESP_ERROR_CHECK(pcnt_unit_add_watch_point(pcnt_unit, PCNT_LOW_LIMIT));
    ESP_ERROR_CHECK(pcnt_unit_enable(pcnt_unit));
    ESP_ERROR_CHECK(pcnt_unit_clear_count(pcnt_unit));
    ESP_ERROR_CHECK(pcnt_unit_start(pcnt_unit));
}

static int encoder_get_count(void)
{
    int count = 0;
    pcnt_unit_get_count(pcnt_unit, &count);
    return count;
}

// ---------- Структура PID ----------
typedef struct
{
    float kp, ki, kd;
    float setpoint;
    float integral;
    float prev_error;
    float output;
} pid_t;

static void pid_init(pid_t *pid, float kp, float ki, float kd, float setpoint)
{
    pid->kp = kp;
    pid->ki = ki;
    pid->kd = kd;
    pid->setpoint = setpoint;
    pid->integral = 0.0f;
    pid->prev_error = 0.0f;
    pid->output = 0.0f;
}

// Базовий PID-цикл: error / integral / derivative
static float pid_update(pid_t *pid, float measurement, float dt)
{
    float error = pid->setpoint - measurement;

    // P
    float p_term = pid->kp * error;

    // I (інтегрування)
    pid->integral += error * dt;
    float i_term = pid->ki * pid->integral;

    // D (диференціювання)
    float derivative = (error - pid->prev_error) / dt;
    float d_term = pid->kd * derivative;
    pid->prev_error = error;

    // Сумарний вихід
    pid->output = p_term + i_term + d_term;
    return pid->output;
}

void app_main(void)
{
    motor_pwm_init();
    encoder_pcnt_init();

    pid_t pid;
    pid_init(&pid, KP, KI, KD, SETPOINT_RPM);

    ESP_LOGI(TAG, "P-only PID test: Kp=%.1f, Ki=%.1f, Kd=%.1f, Setpoint=%.1f RPM", KP, KI, KD, SETPOINT_RPM);
    ESP_LOGI(TAG, "Time(s) | Setpoint | Measured | Error | Duty");

    int last_count = encoder_get_count();
    int tick = 0;

    while (1)
    {
        vTaskDelay(pdMS_TO_TICKS(CONTROL_TS_MS));

        // Вимірювання швидкості
        int current_count = encoder_get_count();
        int delta = current_count - last_count;
        last_count = current_count;

        // Перетворення лічильника в об/хв
        float revs = (float)delta / (PULSES_PER_REV * 4.0f);
        float rpm = revs * (60.0f / CONTROL_TS_S);

        // Мертва зона
        if (fabsf(rpm) < RPM_MIN_THRESHOLD)
        {
            rpm = 0.0f;
        }

        // PID-цикл
        float output = pid_update(&pid, rpm, CONTROL_TS_S);

        // Перетворення виходу PID у шпаруватість
        int duty = (int)output;
        if (duty < 0)
            duty = 0;
        if (duty > PWM_MAX)
            duty = PWM_MAX;
        motor_set_duty(duty);

        // Вивід
        float error = pid.setpoint - rpm;
        if (tick % 4 == 0)
        { // кожні 200 мс
            ESP_LOGI(TAG, "%.2f | %.1f | %.1f | %.1f | %d", tick * CONTROL_TS_S, pid.setpoint, rpm, error, duty);
        }
        tick++;
    }
}