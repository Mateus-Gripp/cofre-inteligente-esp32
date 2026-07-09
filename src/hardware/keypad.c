#include "hardware.h"
#include "config.h"

#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"

static const int row_pins[KEYPAD_ROWS] = {
    KEYPAD_ROW_1_PIN, KEYPAD_ROW_2_PIN, KEYPAD_ROW_3_PIN, KEYPAD_ROW_4_PIN
};
static const int col_pins[KEYPAD_COLS] = {
    KEYPAD_COL_1_PIN, KEYPAD_COL_2_PIN, KEYPAD_COL_3_PIN
};

static const char layout[KEYPAD_ROWS][KEYPAD_COLS] = {
    {'1', '2', '3'},
    {'4', '5', '6'},
    {'7', '8', '9'},
    {'*', '0', '#'}
};

static int64_t s_last_press_us = 0;
static char    s_last_key = 0;

// Configura os 7 pinos do keypad 4x3 para a varredura matricial: rows (4)
// como saidas digitais default HIGH, cols (3) como entradas com pull-up
// interno. Chamada uma vez por hardware_init().
void keypad_init(void) {
    // Reset explicito de cada pino antes do config - garante que o IO MUX
    // esteja na funcao GPIO normal e sem qualquer estado residual de outra
    // configuracao previa, antes de aplicarmos a direcao OUTPUT (rows) /
    // INPUT pull-up (cols).
    for (int i = 0; i < KEYPAD_ROWS; i++) gpio_reset_pin(row_pins[i]);
    for (int i = 0; i < KEYPAD_COLS; i++) gpio_reset_pin(col_pins[i]);

    // Rows: output, default HIGH (idle do scanning).
    uint64_t row_mask = 0;
    for (int i = 0; i < KEYPAD_ROWS; i++) row_mask |= (1ULL << row_pins[i]);

    gpio_config_t row_cfg = {
        .pin_bit_mask = row_mask,
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&row_cfg);
    for (int i = 0; i < KEYPAD_ROWS; i++) gpio_set_level(row_pins[i], 1);

    // Cols: input com pull-up interno (idle = HIGH; pressed = LOW).
    uint64_t col_mask = 0;
    for (int i = 0; i < KEYPAD_COLS; i++) col_mask |= (1ULL << col_pins[i]);

    gpio_config_t col_cfg = {
        .pin_bit_mask = col_mask,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&col_cfg);
}

// Faz uma varredura completa da matriz do keypad e retorna o caractere
// da tecla pressionada ('0'-'9', '*' ou '#') ou 0 se nenhuma esta sendo
// pressionada. Inclui debounce + supressao de auto-repeat (>150 ms).
// Chamada periodicamente pela task_keypad_poller a cada 20 ms.
char keypad_scan(void) {
    // Algoritmo: para cada row, baixa esta row (LOW), aguarda settling,
    // le as cols. Se alguma col esta LOW, tecla pressionada na intersecção.
    char detected = 0;
    for (int r = 0; r < KEYPAD_ROWS && detected == 0; r++) {
        gpio_set_level(row_pins[r], 0);
        esp_rom_delay_us(50);             // settling time para cargas
                                          // capacitivas do PCB/protoboard
        for (int c = 0; c < KEYPAD_COLS; c++) {
            if (gpio_get_level(col_pins[c]) == 0) {
                detected = layout[r][c];
                break;
            }
        }
        gpio_set_level(row_pins[r], 1);
    }

    if (detected == 0) {
        // Nenhuma tecla pressionada: limpa estado de "ultima tecla" para
        // permitir nova detecção quando o usuario soltar e apertar de novo.
        s_last_key = 0;
        return 0;
    }

    // Debounce + supressão de repeat enquanto segura: so retorna tecla nova
    // se for diferente da anterior OU se passou > DEBOUNCE_MS desde a ultima.
    int64_t now = esp_timer_get_time();
    if (detected != s_last_key || (now - s_last_press_us) > ((int64_t)DEBOUNCE_MS * 1000)) {
        s_last_key      = detected;
        s_last_press_us = now;
        return detected;
    }
    return 0;
}
