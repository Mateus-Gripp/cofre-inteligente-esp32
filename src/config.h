#pragma once

#include <stddef.h>
#include <stdint.h>

// =============================================================================
//  Wi-Fi
// =============================================================================
#define WIFI_SSID   "Wokwi-GUEST"
#define WIFI_PASS   ""

// =============================================================================
//  Backend HTTP
// =============================================================================
#define BACKEND_URL  "http://host.wokwi.internal:3000/event"
#define API_TOKEN    "troque-este-token"
#define DEVICE_ID    "cofre-esp32-c3"

// =============================================================================
//  Senha e regras de acesso
// =============================================================================
#define CORRECT_PASSWORD     "1234"
#define PASSWORD_MAX_LENGTH  16
#define MAX_ATTEMPTS         3
#define BLOCK_TIME_MS        20000
#define OPEN_TIME_MS         8000

// =============================================================================
//  Tempos diversos
// =============================================================================
#define DEBOUNCE_MS                150
#define HTTP_TIMEOUT_MS            3000

// =============================================================================
//  Sensor de luz ambiente (LDR via ADC1)
// =============================================================================
#define LIGHT_SENSOR_CHANNEL       0       // ADC1_CH0 = GPIO 0
#define LIGHT_DARK_THRESHOLD       1000    // 0..4095 - abaixo = escuro
#define LIGHT_SAMPLE_INTERVAL_MS   500

// =============================================================================
//  Pinos GPIO (ESP32-C3)
//
//  Notas sobre escolhas sensíveis da pinagem do C3 (15 GPIOs uteis: 0-10 e
//  18-21; pinos 11-17 sao reservados para o flash SPI interno):
//
//   - GPIO 0       : ADC1_CH0, escolhido para o LDR (unico canal ADC do C3
//                    com pull-up interno desabilitado por default — leitura
//                    de divisor de tensao estavel).
//   - GPIO 2, 8, 9 : strap pins (sao amostrados no boot). GPIO 2 e usado
//                    como keypad row, mas o scanning so comeca em app_main()
//                    apos o boot — sem interferencia. GPIO 8 e 9 servem o
//                    barramento I2C do LCD; permanecem em HIGH idle por
//                    causa do pull-up I2C interno (i2c_master_bus enable_
//                    internal_pullup=true), o que e compativel com o nivel
//                    esperado durante boot normal.
//   - GPIO 18, 19  : sao USB D-/D+ do C3. So podem ser GPIO se desabilitarmos
//                    o console USB-Serial-JTAG, o que e feito pelo flag
//                    CONFIG_ESP_CONSOLE_SECONDARY_NONE=y em sdkconfig.defaults.
//                    Apos isso ficam livres para os LEDs.
//   - GPIO 20, 21  : U0RXD e U0TXD (RX/TX da console UART). Reservados pelo
//                    boot ROM/console; nao usados pela aplicacao. Tentativas
//                    de reaproveitar GPIO 20 como GPIO de aplicacao no Wokwi
//                    falharam de forma persistente (o simulador parece manter
//                    o claim da UART mesmo apos gpio_reset_pin + gpio_config).
//                    Para evitar o conflito, o buzzer foi REMOVIDO do projeto
//                    (so era usado pra feedback sonoro - sistema continua
//                    funcional com LCD + LEDs + servo + LDR).
//   - GPIO 7       : KEYPAD COL_3 (input com pull-up). Era buzzer; reaproveitado
//                    apos remocao do feedback sonoro. Pino limpo, sem periferico
//                    default - GPIO funciona normalmente.
// =============================================================================
#define KEYPAD_ROW_1_PIN     1
#define KEYPAD_ROW_2_PIN     2
#define KEYPAD_ROW_3_PIN     3
#define KEYPAD_ROW_4_PIN     4
#define KEYPAD_COL_1_PIN     5
#define KEYPAD_COL_2_PIN     6
#define KEYPAD_COL_3_PIN     7     // era buzzer; buzzer removido para liberar este pino limpo
#define I2C_SDA_PIN          8
#define I2C_SCL_PIN          9
#define SERVO_PIN            10
#define GREEN_LED_PIN        18
#define RED_LED_PIN          19
// BUZZER removido - nao tinhamos pino disponivel sem conflitar com UART0 do C3

// =============================================================================
//  Keypad 4x3
// =============================================================================
#define KEYPAD_ROWS          4
#define KEYPAD_COLS          3
#define KEYPAD_POLL_PERIOD_MS  20

// =============================================================================
//  FreeRTOS - dimensionamento de tasks
// =============================================================================
#define TASK_STACK_KEYPAD_BYTES        2048
#define TASK_STACK_LIGHT_BYTES         2048
#define TASK_STACK_CONTROLLER_BYTES    4096
#define TASK_STACK_NETWORK_BYTES       8192

#define TASK_PRIORITY_KEYPAD           2
#define TASK_PRIORITY_LIGHT            1
#define TASK_PRIORITY_CONTROLLER       3
#define TASK_PRIORITY_NETWORK          1

#define SAFE_EVENT_QUEUE_DEPTH         16
#define OUTBOUND_EVENT_QUEUE_DEPTH     8
