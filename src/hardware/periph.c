#include "hardware.h"
#include "config.h"
#include "lcd_hd44780.h"
#include <string.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_adc/adc_oneshot.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// =============================================================================
//  LEDs
// =============================================================================
// Configura os 2 LEDs (verde e vermelho) como saidas digitais, ambos
// iniciando apagados. Chamada uma vez por hardware_init().
static void leds_init(void) {
    // Reset explicito dos pinos: GPIO 18/19 sao USB D-/D+ no C3; embora o
    // sdkconfig desabilite USB-Serial-JTAG (CONFIG_ESP_CONSOLE_SECONDARY_NONE),
    // gpio_reset_pin garante que comecemos do estado default antes do gpio_config.
    gpio_reset_pin(GREEN_LED_PIN);
    gpio_reset_pin(RED_LED_PIN);

    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << GREEN_LED_PIN) | (1ULL << RED_LED_PIN),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
    gpio_set_level(GREEN_LED_PIN, 0);
    gpio_set_level(RED_LED_PIN,   0);
}

// Liga/desliga o LED verde (sem bloqueio).
void led_green(bool on) { gpio_set_level(GREEN_LED_PIN, on ? 1 : 0); }
// Liga/desliga o LED vermelho (sem bloqueio).
void led_red(bool on)   { gpio_set_level(RED_LED_PIN,   on ? 1 : 0); }

// Acende o LED verde por `duration_ms` e apaga (feedback visual de tecla).
// Bloqueia a task chamadora pelo tempo do pulso (usa vTaskDelay para
// nao prender o scheduler).
void led_green_pulse(uint32_t duration_ms) {
    gpio_set_level(GREEN_LED_PIN, 1);
    vTaskDelay(pdMS_TO_TICKS(duration_ms));
    gpio_set_level(GREEN_LED_PIN, 0);
}

// Pisca o LED vermelho `times` vezes com tempos `on_ms` ligado e `off_ms`
// apagado entre piscadas. Feedback visual de erro de senha.
void led_red_blink(uint8_t times, uint32_t on_ms, uint32_t off_ms) {
    for (uint8_t i = 0; i < times; i++) {
        gpio_set_level(RED_LED_PIN, 1);
        vTaskDelay(pdMS_TO_TICKS(on_ms));
        gpio_set_level(RED_LED_PIN, 0);
        if (i + 1 < times) vTaskDelay(pdMS_TO_TICKS(off_ms));
    }
}

// Pisca o LED verde `times` vezes (ex.: confirmar limpeza da senha).
void led_green_blink(uint8_t times, uint32_t on_ms, uint32_t off_ms) {
    for (uint8_t i = 0; i < times; i++) {
        gpio_set_level(GREEN_LED_PIN, 1);
        vTaskDelay(pdMS_TO_TICKS(on_ms));
        gpio_set_level(GREEN_LED_PIN, 0);
        if (i + 1 < times) vTaskDelay(pdMS_TO_TICKS(off_ms));
    }
}


// =============================================================================
//  Servo - LEDC timer 0 @ 50 Hz, resolução 13 bits
//
//  Período = 20 ms (50 Hz). Duty = (pulso_us / 20000) * 8192.
//  Wokwi simula SG90 com convenção 0.5 ms = 0°, 2.5 ms = 180°.
//    Pulso 0.5 ms (servo 0°)   -> duty = 205   (lock = totalmente fechado)
//    Pulso 1.5 ms (servo 90°)  -> duty = 614   (unlock = aberto a 90°)
//
//  Resolução 13 bits: 8192 níveis sobre os 20 ms de período dão precisão de
//  ~2.4 µs por degrau — bem abaixo dos ~10 µs/grau do SG90 (resolução fina o
//  suficiente para qualquer posição angular). Mantemos no Timer 0 dedicado
//  por convenção de projeto (Timer 1 era do buzzer, que foi removido — ver
//  comentário em config.h sobre GPIO 20/21 reservados pela UART do C3).
// =============================================================================
#define SERVO_LEDC_TIMER      LEDC_TIMER_0
#define SERVO_LEDC_CHANNEL    LEDC_CHANNEL_0
#define SERVO_LEDC_MODE       LEDC_LOW_SPEED_MODE
#define SERVO_DUTY_0_DEG      205
#define SERVO_DUTY_90_DEG     614

// Inicializa o periferico LEDC para gerar PWM de 50 Hz no SERVO_PIN.
// Comeca posicionado em 0° (trancado). Chamada uma vez por hardware_init().
void servo_init(void) {
    ledc_timer_config_t timer_cfg = {
        .speed_mode      = SERVO_LEDC_MODE,
        .timer_num       = SERVO_LEDC_TIMER,
        .duty_resolution = LEDC_TIMER_13_BIT,
        .freq_hz         = 50,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&timer_cfg);

    ledc_channel_config_t ch_cfg = {
        .gpio_num   = SERVO_PIN,
        .speed_mode = SERVO_LEDC_MODE,
        .channel    = SERVO_LEDC_CHANNEL,
        .timer_sel  = SERVO_LEDC_TIMER,
        .duty       = SERVO_DUTY_0_DEG,
        .hpoint     = 0,
    };
    ledc_channel_config(&ch_cfg);
}

// Move o servo para 0° (fechadura travada). Operacao instantanea do
// ponto de vista de software - o LEDC ajusta o duty no proximo ciclo PWM.
void servo_lock(void) {
    ledc_set_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL, SERVO_DUTY_0_DEG);
    ledc_update_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL);
}

// Move o servo para 90° (fechadura aberta).
void servo_unlock(void) {
    ledc_set_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL, SERVO_DUTY_90_DEG);
    ledc_update_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL);
}

// =============================================================================
//  LDR - ADC oneshot, atenuação 12dB (0-3.3V), 12 bits (0-4095)
// =============================================================================
static adc_oneshot_unit_handle_t s_adc1 = NULL;

// Inicializa o ADC1 oneshot no canal do LDR (GPIO 0). 12 bits de
// resolucao, atenuacao 12 dB (cobre 0-3.3 V). Chamada uma vez por
// hardware_init().
void ldr_init(void) {
    adc_oneshot_unit_init_cfg_t init_cfg = {
        .unit_id = ADC_UNIT_1,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_cfg, &s_adc1));

    adc_oneshot_chan_cfg_t chan_cfg = {
        .bitwidth = ADC_BITWIDTH_12,
        .atten    = ADC_ATTEN_DB_12,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc1, LIGHT_SENSOR_CHANNEL, &chan_cfg));
}

// Le o LDR e retorna o brilho (0 = escuro total, 4095 = claro maximo).
// Inverte a polaridade do modulo wokwi-photoresistor (que tem AO
// inversamente proporcional a lux) para que a logica upstream use
// "valor alto = ambiente claro" intuitivamente.
int ldr_read_brightness(void) {
    int raw = 0;
    adc_oneshot_read(s_adc1, LIGHT_SENSOR_CHANNEL, &raw);
    return 4095 - raw;
}

// =============================================================================
//  LCD helpers (em cima do driver lcd_hd44780)
// =============================================================================
// Limpa o LCD e escreve duas linhas. NULL em qualquer parametro deixa a
// linha correspondente em branco. Helper de UX em cima do driver bruto.
void lcd_show(const char *line1, const char *line2) {
    lcd_clear();
    lcd_set_cursor(0, 0);
    if (line1) lcd_print(line1);
    lcd_set_cursor(1, 0);
    if (line2) lcd_print(line2);
}

// Mostra a tela padrao de cofre travado, aguardando senha.
void lcd_show_locked_screen(void) {
    lcd_show("COFRE TRAVADO", "Senha:");
}

// Atualiza a 2a linha do LCD mostrando "Senha: ****" com a quantidade
// de asteriscos igual ao numero de digitos ja digitados (oculta o valor).
void lcd_show_password_mask(size_t typed_length) {
    lcd_set_cursor(1, 0);
    lcd_print("Senha:          ");   // 16 chars para limpar a linha
    lcd_set_cursor(1, 7);
    for (size_t i = 0; i < typed_length; i++) {
        lcd_print("*");
    }
}

// =============================================================================
//  Pipeline de init agregado
// =============================================================================
// Inicializa todos os perifericos do cofre em ordem segura.
// Chamada uma vez por app_main().
void hardware_init(void) {
    leds_init();
    lcd_init();
    keypad_init();
    servo_init();
    ldr_init();
}
