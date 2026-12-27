#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <stdio.h>

static const char *TAG = "PID_LIGHT";

// ========== Конфігурація пінів ==========
#define LED_GPIO GPIO_NUM_4
#define ADC_UNIT ADC_UNIT_1
#define ADC_CHANNEL ADC_CHANNEL_7 // GPIO8

// ========== Параметри ШІМ ==========
#define LEDC_TIMER LEDC_TIMER_0
#define LEDC_MODE LEDC_LOW_SPEED_MODE
#define LEDC_CHANNEL LEDC_CHANNEL_0
#define LEDC_DUTY_RES LEDC_TIMER_12_BIT
#define LEDC_FREQ_HZ 5000
#define PWM_MAX 4095

// ========== Параметри PID (заповніть після налаштування Z-N) ==========
#define KP 0.2f
#define KI 0.001f
#define KD 0.0005f
#define SETPOINT 2000.0f // Цільове значення ADC (0–4095)
#define CONTROL_TS_MS 20 // Період керування 20 мс (50 Гц)
#define CONTROL_TS_S 0.02f

static adc_oneshot_unit_handle_t adc_handle;

// ---------- Ініціалізація LEDC ----------
static void ledc_init(void)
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
        .gpio_num = LED_GPIO,
        .speed_mode = LEDC_MODE,
        .channel = LEDC_CHANNEL,
        .timer_sel = LEDC_TIMER,
        .intr_type = LEDC_INTR_DISABLE,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ch_cfg));
}

static void led_set_duty(int duty)
{
    if (duty < 0)
        duty = 0;
    if (duty > PWM_MAX)
        duty = PWM_MAX;
    ledc_set_duty(LEDC_MODE, LEDC_CHANNEL, duty);
    ledc_update_duty(LEDC_MODE, LEDC_CHANNEL);
}

// ---------- Ініціалізація ADC ----------
static void adc_init(void)
{
    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = ADC_UNIT,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit_cfg, &adc_handle));

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc_handle, ADC_CHANNEL, &chan_cfg));
}

static int adc_read_raw(void)
{
    int raw = 0;
    adc_oneshot_read(adc_handle, ADC_CHANNEL, &raw);
    return raw;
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

static void pid_init(pid_t *pid, float kp, float ki, float kd, float sp)
{
    pid->kp = kp;
    pid->ki = ki;
    pid->kd = kd;
    pid->setpoint = sp;
    pid->integral = 0.0f;
    pid->prev_error = 0.0f;
    pid->output = 0.0f;
}

static float pid_update(pid_t *pid, float measurement, float dt)
{
    float error = pid->setpoint - measurement;

    // P
    float p_term = pid->kp * error;

    // I (з anti-windup)
    pid->integral += error * dt;
    if (pid->integral > 2000.0f)
        pid->integral = 2000.0f;
    if (pid->integral < -2000.0f)
        pid->integral = -2000.0f;

    float i_term = pid->ki * pid->integral;

    // D
    float derivative = (error - pid->prev_error) / dt;
    float d_term = pid->kd * derivative;
    pid->prev_error = error;

    pid->output = p_term + i_term + d_term;

    return pid->output;
}

void app_main(void)
{
    ledc_init();
    adc_init();

    pid_t pid;
    pid_init(&pid, KP, KI, KD, SETPOINT);

    ESP_LOGI(TAG, "PID Light Controller: Kp=%.2f Ki=%.2f Kd=%.4f SP=%.0f", KP, KI, KD, SETPOINT);

    int tick = 0;

    while (1)
    {
        vTaskDelay(pdMS_TO_TICKS(CONTROL_TS_MS));

        int raw = adc_read_raw();
        float measurement = (float)raw;

        float output = pid_update(&pid, measurement, CONTROL_TS_S);

        int duty = (int)output;
        led_set_duty(duty);

        if (tick % 5 == 0)
        { // кожні 100 мс
            float error = pid.setpoint - measurement;
            printf(">setpoint:%.0f\r\n", pid.setpoint);
            printf(">light:%d:%d|xy\r\n", tick * CONTROL_TS_MS, raw);
            printf(">error:%.0f\r\n", error);
            printf(">duty:%d:%d|xy\r\n", tick * CONTROL_TS_MS, duty); 
        }
        tick++;
    }
}
