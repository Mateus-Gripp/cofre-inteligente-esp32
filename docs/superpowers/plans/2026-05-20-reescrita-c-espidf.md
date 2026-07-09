# Reescrita do Cofre em C/ESP-IDF — Plano de Implementação

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Reescrever todo o firmware do Cofre Inteligente em C99 puro sobre ESP-IDF para ESP32-C3-DevKitM-1, sem nenhuma biblioteca/IDE Arduino, preservando 100% da funcionalidade atual.

**Architecture:** 8 arquivos `.c/.h` organizados em 4 módulos (hardware, network, core, tasks). Drivers customizados para LCD HD44780 (via I2C/PCF8574) e keypad matricial 4×3. Servo e buzzer via `driver/ledc.h`. ADC via `esp_adc/adc_oneshot.h`. Wi-Fi via `esp_wifi.h`, HTTP via `esp_http_client.h`, JSON via `snprintf`. State machine e timers preservam a lógica atual via `esp_timer.h`. 5 tasks FreeRTOS single-core comunicando por filas.

**Tech Stack:** PlatformIO + framework `espidf` + componentes oficiais ESP-IDF (`driver/gpio`, `driver/ledc`, `driver/i2c_master`, `esp_adc`, `esp_timer`, `esp_wifi`, `esp_event`, `esp_netif`, `nvs_flash`, `esp_http_client`, FreeRTOS, `esp_log`).

**Spec de referência:** `docs/superpowers/specs/2026-05-20-reescrita-c-espidf-design.md`

**Nota sobre git:** O diretório não é repositório git inicializado. Comandos `git add/commit` são opcionais; se preferir versionar, rode `git init` antes. Caso contrário, ignore as linhas de commit.

**Nota sobre TDD em embedded:** este projeto não tem framework de testes unitários (nem precisa para R3). A verificação de cada task é via `pio run` (build clean) + checks de `grep` para garantir que código proibido não foi reintroduzido. O teste runtime acontece no Wokwi na última task.

---

## Task 0: Backup e limpeza de src/

**Files:**
- Delete: todos os arquivos em `src/` (8 arquivos `.cpp/.h`)
- Backup opcional: `src.arduino-backup/` se quiser preservar histórico fora de git

- [ ] **Step 1: Backup do src atual (opcional, recomendado se não usa git)**

```bash
cd /home/mateus/Development/projects/faculdade/cofre
cp -r src src.arduino-backup
ls src.arduino-backup/    # confirma cópia
```

- [ ] **Step 2: Apagar conteúdo de src/**

```bash
rm -rf src/*
ls src/    # deve estar vazio
```

- [ ] **Step 3: Apagar diretório de build PlatformIO (cache do env antigo)**

```bash
rm -rf .pio/build/esp32dev
```

- [ ] **Step 4: Commit (opcional)**

```bash
git add -A && git commit -m "chore: clean src for ESP-IDF rewrite"
```

---

## Task 1: Bootstrap do projeto ESP-IDF

**Files:**
- Modify: `platformio.ini` (substituição completa)
- Create: `sdkconfig.defaults`
- Create: `src/CMakeLists.txt`
- Create: `src/main.c` (esqueleto)

- [ ] **Step 1: Reescrever `platformio.ini`**

Substituir o conteúdo inteiro de `/home/mateus/Development/projects/faculdade/cofre/platformio.ini` por:
```ini
[env:cofre-c3]
platform = espressif32
board = esp32-c3-devkitm-1
framework = espidf
monitor_speed = 115200
```

- [ ] **Step 2: Criar `sdkconfig.defaults`**

Criar `/home/mateus/Development/projects/faculdade/cofre/sdkconfig.defaults` com:
```
CONFIG_ESP_CONSOLE_UART_DEFAULT=y
CONFIG_ESP_CONSOLE_SECONDARY_NONE=y
CONFIG_FREERTOS_HZ=1000
CONFIG_ESP_TASK_WDT_INIT=y
CONFIG_LWIP_LOCAL_HOSTNAME="cofre-c3"
CONFIG_COMPILER_WARN_WRITE_STRINGS=y
CONFIG_COMPILER_OPTIMIZATION_DEFAULT=y
```

- [ ] **Step 3: Criar `src/CMakeLists.txt` (declaração de componente IDF)**

Criar `/home/mateus/Development/projects/faculdade/cofre/src/CMakeLists.txt` com:
```cmake
idf_component_register(
    SRCS
        "main.c"
    INCLUDE_DIRS
        "."
    REQUIRES
        esp_driver_gpio
        esp_driver_ledc
        esp_driver_i2c
        esp_adc
        esp_event
        esp_http_client
        esp_netif
        esp_timer
        esp_wifi
        nvs_flash
        log
        freertos
)
```

Note: vamos adicionar mais SRCs e INCLUDE_DIRS a cada task que criar arquivo novo.

- [ ] **Step 4: Criar `src/main.c` esqueleto**

Criar `/home/mateus/Development/projects/faculdade/cofre/src/main.c` com:
```c
#include "esp_log.h"

static const char *TAG = "MAIN";

void app_main(void) {
    ESP_LOGI(TAG, "=== COFRE INTELIGENTE C3 - bootstrap ===");
}
```

- [ ] **Step 5: Build verification**

```bash
cd /home/mateus/Development/projects/faculdade/cofre
pio run
```

Esperado: primeira execução baixa o toolchain RISC-V (~2-5 min na primeira vez), compila e gera `.pio/build/cofre-c3/firmware.bin`. Tem que terminar em `[SUCCESS]`.

Se falhar com `idf_component_register not found`, é problema de versão do PlatformIO core — atualizar com `pip install -U platformio` e rerodar.

- [ ] **Step 6: Commit (opcional)**

```bash
git add -A && git commit -m "build: bootstrap ESP-IDF project skeleton"
```

---

## Task 2: `src/config.h`

**Files:**
- Create: `src/config.h`

- [ ] **Step 1: Criar `src/config.h`**

```c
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
#define WIFI_CHECK_INTERVAL_MS     30000
#define WIFI_CONNECT_TIMEOUT_MS    10000
#define HTTP_TIMEOUT_MS            3000

// =============================================================================
//  Sensor de luz ambiente (LDR via ADC1)
// =============================================================================
#define LIGHT_SENSOR_CHANNEL       0       // ADC1_CH0 = GPIO 0
#define LIGHT_DARK_THRESHOLD       1000    // 0..4095 - abaixo = escuro
#define LIGHT_SAMPLE_INTERVAL_MS   500

// =============================================================================
//  Pinos GPIO (ESP32-C3)
// =============================================================================
#define KEYPAD_ROW_1_PIN     1
#define KEYPAD_ROW_2_PIN     2
#define KEYPAD_ROW_3_PIN     3
#define KEYPAD_ROW_4_PIN     4
#define KEYPAD_COL_1_PIN     5
#define KEYPAD_COL_2_PIN     6
#define KEYPAD_COL_3_PIN     7
#define I2C_SDA_PIN          8
#define I2C_SCL_PIN          9
#define SERVO_PIN            10
#define GREEN_LED_PIN        18
#define RED_LED_PIN          19
#define BUZZER_PIN           20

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
#define TASK_STACK_WIFI_BYTES          4096

#define TASK_PRIORITY_KEYPAD           2
#define TASK_PRIORITY_LIGHT            1
#define TASK_PRIORITY_CONTROLLER       3
#define TASK_PRIORITY_NETWORK          1
#define TASK_PRIORITY_WIFI             1

#define SAFE_EVENT_QUEUE_DEPTH         16
#define OUTBOUND_EVENT_QUEUE_DEPTH     8
```

- [ ] **Step 2: Build verification (config.h não é referenciado ainda, só checa que parses)**

```bash
pio run
```
Esperado: SUCCESS. config.h compila sozinho mesmo sem ser incluído.

- [ ] **Step 3: Commit (opcional)**

```bash
git add src/config.h && git commit -m "config: constantes do firmware C/ESP-IDF"
```

---

## Task 3: Hardware — LEDs (parte inicial de `periph.c`)

**Files:**
- Create: `src/hardware/hardware.h` (parcial - LED API)
- Create: `src/hardware/periph.c` (parcial - LED functions)
- Modify: `src/CMakeLists.txt`

- [ ] **Step 1: Criar `src/hardware/hardware.h`**

```c
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

// =============================================================================
//  Hardware Abstraction Layer (HAL) - Cofre C3
//
//  Agrupa drivers de LEDs, LCD HD44780 (via PCF8574 I2C), keypad 4x3 (varredura
//  manual), servo (LEDC 50Hz), buzzer (LEDC freq variavel) e LDR (ADC oneshot).
// =============================================================================

// -----------------------------------------------------------------------------
//  LEDs de status
// -----------------------------------------------------------------------------
void led_green(bool on);
void led_red(bool on);
void led_green_pulse(uint32_t duration_ms);
void led_red_blink(uint8_t times, uint32_t on_ms, uint32_t off_ms);
void led_green_blink(uint8_t times, uint32_t on_ms, uint32_t off_ms);
```

- [ ] **Step 2: Criar `src/hardware/periph.c`**

```c
#include "hardware.h"
#include "config.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// =============================================================================
//  LEDs
// =============================================================================
static void leds_init(void) {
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

void led_green(bool on) { gpio_set_level(GREEN_LED_PIN, on ? 1 : 0); }
void led_red(bool on)   { gpio_set_level(RED_LED_PIN,   on ? 1 : 0); }

void led_green_pulse(uint32_t duration_ms) {
    gpio_set_level(GREEN_LED_PIN, 1);
    vTaskDelay(pdMS_TO_TICKS(duration_ms));
    gpio_set_level(GREEN_LED_PIN, 0);
}

void led_red_blink(uint8_t times, uint32_t on_ms, uint32_t off_ms) {
    for (uint8_t i = 0; i < times; i++) {
        gpio_set_level(RED_LED_PIN, 1);
        vTaskDelay(pdMS_TO_TICKS(on_ms));
        gpio_set_level(RED_LED_PIN, 0);
        if (i + 1 < times) vTaskDelay(pdMS_TO_TICKS(off_ms));
    }
}

void led_green_blink(uint8_t times, uint32_t on_ms, uint32_t off_ms) {
    for (uint8_t i = 0; i < times; i++) {
        gpio_set_level(GREEN_LED_PIN, 1);
        vTaskDelay(pdMS_TO_TICKS(on_ms));
        gpio_set_level(GREEN_LED_PIN, 0);
        if (i + 1 < times) vTaskDelay(pdMS_TO_TICKS(off_ms));
    }
}

// Init agregado (chamado por hardware_init() em outra task)
void periph_leds_init(void) { leds_init(); }
```

- [ ] **Step 3: Atualizar `src/CMakeLists.txt` para incluir `periph.c` e o include path**

Substituir o conteúdo por:
```cmake
idf_component_register(
    SRCS
        "main.c"
        "hardware/periph.c"
    INCLUDE_DIRS
        "."
        "hardware"
    REQUIRES
        esp_driver_gpio
        esp_driver_ledc
        esp_driver_i2c
        esp_adc
        esp_event
        esp_http_client
        esp_netif
        esp_timer
        esp_wifi
        nvs_flash
        log
        freertos
)
```

- [ ] **Step 4: Build verification**

```bash
pio run
```
Esperado: SUCCESS. periph.c compila e linka, mas nada chama as funções ainda (linker pode warn de unused — ignorar).

- [ ] **Step 5: Commit (opcional)**

```bash
git add -A && git commit -m "hardware: LED drivers via driver/gpio.h"
```

---

## Task 4: Hardware — Driver LCD HD44780 via PCF8574

**Files:**
- Create: `src/hardware/lcd_hd44780.h`
- Create: `src/hardware/lcd_hd44780.c`
- Modify: `src/hardware/hardware.h` (adiciona API LCD)
- Modify: `src/CMakeLists.txt`

- [ ] **Step 1: Criar `src/hardware/lcd_hd44780.h`**

```c
#pragma once

#include <stddef.h>
#include <stdint.h>

// Driver para LCD 16x2 HD44780 conectado via expansor I2C PCF8574 (endereco 0x27).
// Init em 4-bit mode, com backlight permanentemente ligado.

void lcd_init(void);
void lcd_clear(void);
void lcd_set_cursor(uint8_t row, uint8_t col);
void lcd_print(const char *str);
```

- [ ] **Step 2: Criar `src/hardware/lcd_hd44780.c`**

```c
#include "lcd_hd44780.h"
#include "config.h"

#include "driver/i2c_master.h"
#include "esp_rom_sys.h"     // esp_rom_delay_us

#define LCD_I2C_ADDR    0x27
#define LCD_I2C_FREQ_HZ 100000

// Bits do PCF8574 (mapeamento padrao do backpack generico HD44780-I2C)
#define LCD_BIT_RS   0x01
#define LCD_BIT_RW   0x02
#define LCD_BIT_EN   0x04
#define LCD_BIT_BL   0x08     // Backlight

// Comandos do HD44780
#define LCD_CMD_CLEAR        0x01
#define LCD_CMD_RETURN_HOME  0x02
#define LCD_CMD_ENTRY_MODE   0x06    // increment, no shift
#define LCD_CMD_DISPLAY_ON   0x0C    // display on, cursor off, blink off
#define LCD_CMD_FUNCTION_SET 0x28    // 4-bit, 2 lines, 5x8 font

static i2c_master_dev_handle_t s_lcd_dev = NULL;

static void lcd_send_raw(uint8_t byte) {
    // Envia 1 byte para o PCF8574 (que repassa para os pinos do LCD).
    i2c_master_transmit(s_lcd_dev, &byte, 1, pdMS_TO_TICKS(50));
}

static void lcd_send_nibble(uint8_t nibble, uint8_t rs_bit) {
    // nibble nos bits 7-4; rs_bit em bit 0 (LCD_BIT_RS) ou 0; backlight sempre on.
    uint8_t data = (nibble & 0xF0) | LCD_BIT_BL | rs_bit;
    lcd_send_raw(data | LCD_BIT_EN);    // pulso EN HIGH
    esp_rom_delay_us(1);
    lcd_send_raw(data);                  // pulso EN LOW (borda de descida latcheia)
    esp_rom_delay_us(50);                // delay entre envios
}

static void lcd_send_byte(uint8_t byte, uint8_t rs_bit) {
    // Envia byte completo em 2 nibbles: alto primeiro, baixo depois.
    lcd_send_nibble(byte & 0xF0, rs_bit);
    lcd_send_nibble((byte << 4) & 0xF0, rs_bit);
}

static void lcd_send_command(uint8_t cmd) { lcd_send_byte(cmd, 0); }
static void lcd_send_data(uint8_t data)   { lcd_send_byte(data, LCD_BIT_RS); }

void lcd_init(void) {
    // 1) Bus master I2C
    i2c_master_bus_config_t bus_cfg = {
        .clk_source                   = I2C_CLK_SRC_DEFAULT,
        .i2c_port                     = I2C_NUM_0,
        .scl_io_num                   = I2C_SCL_PIN,
        .sda_io_num                   = I2C_SDA_PIN,
        .glitch_ignore_cnt            = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));

    // 2) Device handle (LCD no endereco 0x27)
    i2c_device_config_t dev_cfg = {
        .scl_speed_hz   = LCD_I2C_FREQ_HZ,
        .device_address = LCD_I2C_ADDR,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &dev_cfg, &s_lcd_dev));

    // 3) Sequencia de init do HD44780 em modo 4-bit (datasheet pag 46)
    esp_rom_delay_us(50000);              // 50 ms apos power-on

    lcd_send_nibble(0x30, 0); esp_rom_delay_us(4500);
    lcd_send_nibble(0x30, 0); esp_rom_delay_us(150);
    lcd_send_nibble(0x30, 0); esp_rom_delay_us(150);
    lcd_send_nibble(0x20, 0); esp_rom_delay_us(150);   // switch para 4-bit

    lcd_send_command(LCD_CMD_FUNCTION_SET);
    lcd_send_command(LCD_CMD_DISPLAY_ON);
    lcd_send_command(LCD_CMD_CLEAR); esp_rom_delay_us(2000);
    lcd_send_command(LCD_CMD_ENTRY_MODE);
}

void lcd_clear(void) {
    lcd_send_command(LCD_CMD_CLEAR);
    esp_rom_delay_us(2000);
}

void lcd_set_cursor(uint8_t row, uint8_t col) {
    // Linha 0 comeca em 0x00, linha 1 em 0x40 (offset interno do HD44780).
    uint8_t addr = (row == 0 ? 0x00 : 0x40) + col;
    lcd_send_command(0x80 | addr);
}

void lcd_print(const char *str) {
    while (*str) {
        lcd_send_data((uint8_t)*str++);
    }
}
```

- [ ] **Step 3: Adicionar helpers em `src/hardware/hardware.h`**

Adicionar ao fim de `hardware.h`:
```c
// -----------------------------------------------------------------------------
//  LCD - helpers de UX do cofre (wrappers do driver lcd_hd44780)
// -----------------------------------------------------------------------------
void lcd_show(const char *line1, const char *line2);
void lcd_show_locked_screen(void);
void lcd_show_password_mask(size_t typed_length);
```

- [ ] **Step 4: Implementar helpers no fim de `src/hardware/periph.c`**

Adicionar no topo de `periph.c` (após `#include "config.h"`):
```c
#include "lcd_hd44780.h"
#include <string.h>
```

Adicionar ao fim de `periph.c`:
```c
// =============================================================================
//  LCD helpers (em cima do driver lcd_hd44780)
// =============================================================================
void lcd_show(const char *line1, const char *line2) {
    lcd_clear();
    lcd_set_cursor(0, 0);
    if (line1) lcd_print(line1);
    lcd_set_cursor(1, 0);
    if (line2) lcd_print(line2);
}

void lcd_show_locked_screen(void) {
    lcd_show("COFRE TRAVADO", "Senha:");
}

void lcd_show_password_mask(size_t typed_length) {
    lcd_set_cursor(1, 0);
    lcd_print("Senha:          ");   // 16 chars para limpar a linha
    lcd_set_cursor(1, 7);
    for (size_t i = 0; i < typed_length; i++) {
        lcd_print("*");
    }
}
```

- [ ] **Step 5: Atualizar `src/CMakeLists.txt`**

Adicionar `"hardware/lcd_hd44780.c"` na lista SRCS:
```cmake
idf_component_register(
    SRCS
        "main.c"
        "hardware/periph.c"
        "hardware/lcd_hd44780.c"
    INCLUDE_DIRS
        "."
        "hardware"
    REQUIRES
        esp_driver_gpio
        esp_driver_ledc
        esp_driver_i2c
        esp_adc
        esp_event
        esp_http_client
        esp_netif
        esp_timer
        esp_wifi
        nvs_flash
        log
        freertos
)
```

- [ ] **Step 6: Build verification**

```bash
pio run
```
Esperado: SUCCESS.

- [ ] **Step 7: Commit (opcional)**

```bash
git add -A && git commit -m "hardware: LCD HD44780 driver via I2C/PCF8574"
```

---

## Task 5: Hardware — Keypad 4×3 (varredura manual)

**Files:**
- Create: `src/hardware/keypad.c`
- Modify: `src/hardware/hardware.h` (adiciona API)
- Modify: `src/CMakeLists.txt`

- [ ] **Step 1: Adicionar API em `src/hardware/hardware.h`**

Adicionar ao fim de `hardware.h`:
```c
// -----------------------------------------------------------------------------
//  Keypad 4x3 (varredura manual de GPIOs)
//  Retorna 0 se nenhuma tecla pressionada, ou o char correspondente
//  ('0'-'9', '*', '#'). Faz debounce interno (50 ms entre detecções).
// -----------------------------------------------------------------------------
void keypad_init(void);
char keypad_scan(void);
```

- [ ] **Step 2: Criar `src/hardware/keypad.c`**

```c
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

void keypad_init(void) {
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

char keypad_scan(void) {
    // Algoritmo: para cada row, baixa esta row (LOW), aguarda settling,
    // le as cols. Se alguma col esta LOW, tecla pressionada na intersecção.
    char detected = 0;
    for (int r = 0; r < KEYPAD_ROWS && detected == 0; r++) {
        gpio_set_level(row_pins[r], 0);
        esp_rom_delay_us(5);              // settling time
        for (int c = 0; c < KEYPAD_COLS; c++) {
            if (gpio_get_level(col_pins[c]) == 0) {
                detected = layout[r][c];
                break;
            }
        }
        gpio_set_level(row_pins[r], 1);
    }

    if (detected == 0) {
        // Nenhuma tecla pressionada: limpa estado de \"ultima tecla\" para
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
```

- [ ] **Step 3: Atualizar `src/CMakeLists.txt`**

Adicionar `"hardware/keypad.c"` na lista SRCS:
```cmake
    SRCS
        "main.c"
        "hardware/periph.c"
        "hardware/lcd_hd44780.c"
        "hardware/keypad.c"
```

- [ ] **Step 4: Build verification**

```bash
pio run
```
Esperado: SUCCESS.

- [ ] **Step 5: Commit (opcional)**

```bash
git add -A && git commit -m "hardware: keypad 4x3 manual scan"
```

---

## Task 6: Hardware — Servo via LEDC

**Files:**
- Modify: `src/hardware/periph.c` (adiciona servo)
- Modify: `src/hardware/hardware.h` (adiciona API)

- [ ] **Step 1: Adicionar API em `src/hardware/hardware.h`**

Adicionar ao fim:
```c
// -----------------------------------------------------------------------------
//  Servo da fechadura (LEDC timer 0, 50 Hz)
//  servo_lock = 0° (trava), servo_unlock = ~90° (abre)
// -----------------------------------------------------------------------------
void servo_init(void);
void servo_lock(void);
void servo_unlock(void);
```

- [ ] **Step 2: Adicionar implementação em `src/hardware/periph.c`**

Adicionar no topo (após includes existentes):
```c
#include "driver/ledc.h"
```

Adicionar no corpo (antes da seção de LCD helpers):
```c
// =============================================================================
//  Servo - LEDC timer 0 @ 50 Hz, resolução 13 bits
//
//  Período = 20 ms (50 Hz). Duty = (pulso_ms / 20.0) * 8192.
//    Pulso 1.0 ms (servo 0°)   -> duty = 410
//    Pulso 1.5 ms (servo 90°)  -> duty = 614
// =============================================================================
#define SERVO_LEDC_TIMER      LEDC_TIMER_0
#define SERVO_LEDC_CHANNEL    LEDC_CHANNEL_0
#define SERVO_LEDC_MODE       LEDC_LOW_SPEED_MODE
#define SERVO_DUTY_0_DEG      410
#define SERVO_DUTY_90_DEG     614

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

void servo_lock(void) {
    ledc_set_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL, SERVO_DUTY_0_DEG);
    ledc_update_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL);
}

void servo_unlock(void) {
    ledc_set_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL, SERVO_DUTY_90_DEG);
    ledc_update_duty(SERVO_LEDC_MODE, SERVO_LEDC_CHANNEL);
}
```

- [ ] **Step 3: Build verification**

```bash
pio run
```
Esperado: SUCCESS.

- [ ] **Step 4: Commit (opcional)**

```bash
git add -A && git commit -m "hardware: servo via driver/ledc.h"
```

---

## Task 7: Hardware — Buzzer via LEDC

**Files:**
- Modify: `src/hardware/periph.c` (adiciona buzzer)
- Modify: `src/hardware/hardware.h` (adiciona API)

- [ ] **Step 1: Adicionar API em `src/hardware/hardware.h`**

Adicionar ao fim:
```c
// -----------------------------------------------------------------------------
//  Buzzer (LEDC timer 1, frequencia variavel)
// -----------------------------------------------------------------------------
void buzzer_init(void);
void buzzer_key(void);
void buzzer_success(void);
void buzzer_error(void);
void buzzer_blocked(void);
void buzzer_intrusion(void);
```

- [ ] **Step 2: Adicionar implementação em `src/hardware/periph.c`**

Adicionar no corpo (após a seção do servo):
```c
// =============================================================================
//  Buzzer - LEDC timer 1, freq variavel, duty 50% (onda quadrada audivel)
// =============================================================================
#define BUZZER_LEDC_TIMER     LEDC_TIMER_1
#define BUZZER_LEDC_CHANNEL   LEDC_CHANNEL_1
#define BUZZER_LEDC_MODE      LEDC_LOW_SPEED_MODE

void buzzer_init(void) {
    ledc_timer_config_t timer_cfg = {
        .speed_mode      = BUZZER_LEDC_MODE,
        .timer_num       = BUZZER_LEDC_TIMER,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .freq_hz         = 1000,           // valor inicial qualquer
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&timer_cfg);

    ledc_channel_config_t ch_cfg = {
        .gpio_num   = BUZZER_PIN,
        .speed_mode = BUZZER_LEDC_MODE,
        .channel    = BUZZER_LEDC_CHANNEL,
        .timer_sel  = BUZZER_LEDC_TIMER,
        .duty       = 0,                   // comeca mudo
        .hpoint     = 0,
    };
    ledc_channel_config(&ch_cfg);
}

static void buzzer_tone(int freq_hz, int duration_ms) {
    ledc_set_freq(BUZZER_LEDC_MODE, BUZZER_LEDC_TIMER, freq_hz);
    ledc_set_duty(BUZZER_LEDC_MODE, BUZZER_LEDC_CHANNEL, 128);   // 50%
    ledc_update_duty(BUZZER_LEDC_MODE, BUZZER_LEDC_CHANNEL);
    vTaskDelay(pdMS_TO_TICKS(duration_ms));
    ledc_set_duty(BUZZER_LEDC_MODE, BUZZER_LEDC_CHANNEL, 0);
    ledc_update_duty(BUZZER_LEDC_MODE, BUZZER_LEDC_CHANNEL);
}

void buzzer_key(void) { buzzer_tone(1500, 25); }

void buzzer_success(void) {
    buzzer_tone(1200, 120);
    vTaskDelay(pdMS_TO_TICKS(40));
    buzzer_tone(1800, 220);
}

void buzzer_error(void) {
    buzzer_tone(300, 180);
    vTaskDelay(pdMS_TO_TICKS(60));
    buzzer_tone(220, 320);
}

void buzzer_blocked(void) {
    for (int i = 0; i < 3; i++) {
        buzzer_tone(2800, 150);
        if (i < 2) vTaskDelay(pdMS_TO_TICKS(80));
    }
}

void buzzer_intrusion(void) {
    for (int i = 0; i < 4; i++) {
        buzzer_tone(2500, 140);
        vTaskDelay(pdMS_TO_TICKS(40));
        buzzer_tone(900, 140);
        if (i < 3) vTaskDelay(pdMS_TO_TICKS(40));
    }
}
```

- [ ] **Step 3: Build verification**

```bash
pio run
```
Esperado: SUCCESS.

- [ ] **Step 4: Commit (opcional)**

```bash
git add -A && git commit -m "hardware: buzzer via LEDC timer 1"
```

---

## Task 8: Hardware — LDR via ADC oneshot

**Files:**
- Modify: `src/hardware/periph.c` (adiciona LDR)
- Modify: `src/hardware/hardware.h` (adiciona API)

- [ ] **Step 1: Adicionar API em `src/hardware/hardware.h`**

Adicionar ao fim:
```c
// -----------------------------------------------------------------------------
//  LDR (ADC oneshot, ADC1_CH0 = GPIO 0)
//  Retorna brilho 0..4095 (0 = escuro, 4095 = claro maximo).
//  Aplica inversão interna porque o modulo wokwi-photoresistor tem AO
//  inversamente proporcional a lux.
// -----------------------------------------------------------------------------
void ldr_init(void);
int  ldr_read_brightness(void);
```

- [ ] **Step 2: Adicionar implementação em `src/hardware/periph.c`**

Adicionar no topo (após `#include "driver/ledc.h"`):
```c
#include "esp_adc/adc_oneshot.h"
```

Adicionar no corpo (após a seção do buzzer):
```c
// =============================================================================
//  LDR - ADC oneshot, atenuação 12dB (0-3.3V), 12 bits (0-4095)
// =============================================================================
static adc_oneshot_unit_handle_t s_adc1 = NULL;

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

int ldr_read_brightness(void) {
    int raw = 0;
    adc_oneshot_read(s_adc1, LIGHT_SENSOR_CHANNEL, &raw);
    return 4095 - raw;
}
```

- [ ] **Step 3: Build verification**

```bash
pio run
```
Esperado: SUCCESS.

- [ ] **Step 4: Commit (opcional)**

```bash
git add -A && git commit -m "hardware: LDR via esp_adc/adc_oneshot"
```

---

## Task 9: Hardware — pipeline `hardware_init()`

**Files:**
- Modify: `src/hardware/hardware.h` (adiciona hardware_init)
- Modify: `src/hardware/periph.c` (implementa hardware_init)

- [ ] **Step 1: Adicionar declaração em `src/hardware/hardware.h`**

Adicionar perto do início (depois do bloco-comentário inicial):
```c
// -----------------------------------------------------------------------------
//  Inicialização agregada de todo o hardware (chamada uma vez por app_main).
// -----------------------------------------------------------------------------
void hardware_init(void);
```

- [ ] **Step 2: Adicionar `hardware_init()` no fim de `src/hardware/periph.c`**

```c
// =============================================================================
//  Pipeline de init agregado
// =============================================================================
void hardware_init(void) {
    periph_leds_init();
    lcd_init();
    keypad_init();
    servo_init();
    buzzer_init();
    ldr_init();
}
```

- [ ] **Step 3: Chamar `hardware_init()` em `src/main.c`**

Substituir `src/main.c` por:
```c
#include "esp_log.h"
#include "hardware.h"

static const char *TAG = "MAIN";

void app_main(void) {
    ESP_LOGI(TAG, "=== COFRE INTELIGENTE C3 - bootstrap ===");
    hardware_init();
    ESP_LOGI(TAG, "Hardware inicializado");
}
```

- [ ] **Step 4: Build verification**

```bash
pio run
```
Esperado: SUCCESS. Binário tem todo o hardware mas ainda nenhuma task de aplicação.

- [ ] **Step 5: Commit (opcional)**

```bash
git add -A && git commit -m "hardware: pipeline de init agregado + call em app_main"
```

---

## Task 10: Network — Wi-Fi manager

**Files:**
- Create: `src/network/network.h`
- Create: `src/network/wifi_manager.c`
- Modify: `src/CMakeLists.txt`

- [ ] **Step 1: Criar `src/network/network.h`**

```c
#pragma once

#include <stdbool.h>

// =============================================================================
//  Camada de comunicação
//
//  Inicialização do stack Wi-Fi e envio assincrono de eventos via HTTP POST.
// =============================================================================

// -----------------------------------------------------------------------------
//  Wi-Fi - inicializa NVS + esp_netif + esp_wifi + dispara conexão.
// -----------------------------------------------------------------------------
void wifi_manager_init(void);
bool wifi_is_connected(void);

// -----------------------------------------------------------------------------
//  Event sender - enfileira evento para envio HTTP assincrono.
// -----------------------------------------------------------------------------
void event_sender_init(void);
bool event_sender_enqueue(const char *event_type, int attempts);
```

- [ ] **Step 2: Criar `src/network/wifi_manager.c`**

```c
#include "network.h"
#include "config.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

static const char *TAG = "WIFI";
static volatile bool s_connected = false;

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "STA start, conectando...");
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_connected = false;
        ESP_LOGW(TAG, "Wi-Fi desconectado, tentando reconectar...");
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_connected = true;
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "IP obtido: " IPSTR, IP2STR(&event->ip_info.ip));
    }
}

void wifi_manager_init(void) {
    // NVS - exigido por esp_wifi para guardar credenciais e PMK.
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    wifi_config_t wifi_cfg = {0};
    strncpy((char *)wifi_cfg.sta.ssid,     WIFI_SSID, sizeof(wifi_cfg.sta.ssid) - 1);
    strncpy((char *)wifi_cfg.sta.password, WIFI_PASS, sizeof(wifi_cfg.sta.password) - 1);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
}

bool wifi_is_connected(void) {
    return s_connected;
}
```

- [ ] **Step 3: Atualizar `src/CMakeLists.txt`**

Adicionar fontes e include path:
```cmake
    SRCS
        "main.c"
        "hardware/periph.c"
        "hardware/lcd_hd44780.c"
        "hardware/keypad.c"
        "network/wifi_manager.c"
    INCLUDE_DIRS
        "."
        "hardware"
        "network"
```

- [ ] **Step 4: Build verification**

```bash
pio run
```
Esperado: SUCCESS.

- [ ] **Step 5: Commit (opcional)**

```bash
git add -A && git commit -m "network: wifi_manager (esp_wifi state machine)"
```

---

## Task 11: Network — Event sender (HTTP POST)

**Files:**
- Create: `src/network/event_sender.c`
- Modify: `src/CMakeLists.txt`

- [ ] **Step 1: Criar `src/network/event_sender.c`**

```c
#include "network.h"
#include "config.h"

#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include <string.h>
#include <inttypes.h>

static const char *TAG = "EVTSND";

#define EVENT_TYPE_MAX_LENGTH 31

typedef struct {
    char     event_type[EVENT_TYPE_MAX_LENGTH + 1];
    int      attempts;
    uint64_t uptime_ms;
} outbound_event_t;

static QueueHandle_t s_outbound_queue = NULL;

bool event_sender_enqueue(const char *event_type, int attempts) {
    if (s_outbound_queue == NULL) return false;

    outbound_event_t ev = {0};
    strncpy(ev.event_type, event_type, EVENT_TYPE_MAX_LENGTH);
    ev.event_type[EVENT_TYPE_MAX_LENGTH] = '\0';
    ev.attempts  = attempts;
    ev.uptime_ms = esp_timer_get_time() / 1000;

    if (xQueueSend(s_outbound_queue, &ev, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Fila cheia, evento descartado: %s", event_type);
        return false;
    }
    return true;
}

static void post_event_blocking(const outbound_event_t *ev) {
    if (!wifi_is_connected()) {
        ESP_LOGW(TAG, "Sem Wi-Fi, descartando: %s", ev->event_type);
        return;
    }

    // Monta JSON via snprintf (sem cJSON).
    char body[256];
    int n = snprintf(body, sizeof(body),
        "{\"eventType\":\"%s\",\"deviceId\":\"%s\","
        "\"attempts\":%d,\"uptimeMs\":%" PRIu64 "}",
        ev->event_type, DEVICE_ID, ev->attempts, ev->uptime_ms);
    if (n < 0 || n >= (int)sizeof(body)) {
        ESP_LOGE(TAG, "Body JSON estourou o buffer (n=%d)", n);
        return;
    }

    esp_http_client_config_t cfg = {
        .url                   = BACKEND_URL,
        .method                = HTTP_METHOD_POST,
        .timeout_ms            = HTTP_TIMEOUT_MS,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        ESP_LOGE(TAG, "esp_http_client_init falhou");
        return;
    }

    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Authorization", "Bearer " API_TOKEN);
    esp_http_client_set_post_field(client, body, strlen(body));

    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        int status = esp_http_client_get_status_code(client);
        ESP_LOGI(TAG, "POST %s status=%d", ev->event_type, status);
    } else {
        ESP_LOGW(TAG, "POST %s falhou: %s", ev->event_type, esp_err_to_name(err));
    }
    esp_http_client_cleanup(client);
}

static void event_sender_task(void *arg) {
    outbound_event_t ev;
    for (;;) {
        if (xQueueReceive(s_outbound_queue, &ev, portMAX_DELAY) == pdTRUE) {
            post_event_blocking(&ev);
        }
    }
}

void event_sender_init(void) {
    s_outbound_queue = xQueueCreate(OUTBOUND_EVENT_QUEUE_DEPTH, sizeof(outbound_event_t));
    configASSERT(s_outbound_queue != NULL);

    xTaskCreate(event_sender_task, "evtSender", TASK_STACK_NETWORK_BYTES,
                NULL, TASK_PRIORITY_NETWORK, NULL);
}
```

- [ ] **Step 2: Atualizar `src/CMakeLists.txt`**

Adicionar `"network/event_sender.c"`:
```cmake
    SRCS
        "main.c"
        "hardware/periph.c"
        "hardware/lcd_hd44780.c"
        "hardware/keypad.c"
        "network/wifi_manager.c"
        "network/event_sender.c"
```

- [ ] **Step 3: Build verification**

```bash
pio run
```
Esperado: SUCCESS.

- [ ] **Step 4: Commit (opcional)**

```bash
git add -A && git commit -m "network: event_sender via esp_http_client + snprintf JSON"
```

---

## Task 12: Core — SafeController (máquina de estados)

**Files:**
- Create: `src/core/safe_controller.h`
- Create: `src/core/safe_controller.c`
- Modify: `src/CMakeLists.txt`

- [ ] **Step 1: Criar `src/core/safe_controller.h`**

```c
#pragma once

#include <stdbool.h>

// =============================================================================
//  Máquina de estados do cofre
//
//  Estados: TRAVADO -> DESTRAVADO (durante OPEN_TIME_MS) -> TRAVADO de novo.
//  Estado paralelo: BLOQUEADO por excesso de tentativas (BLOCK_TIME_MS).
//  Buffer de senha em memória estática, validação em tempo constante.
// =============================================================================

void safe_controller_init(void);

void safe_handle_key_pressed(char key);
void safe_handle_ambient_light_dropped(int raw_level);
void safe_handle_authorized_window_expired(void);
void safe_handle_blocked_period_ended(void);
```

- [ ] **Step 2: Criar `src/core/safe_controller.c`**

```c
#include "safe_controller.h"
#include "config.h"
#include "hardware.h"
#include "network.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>

static const char *TAG = "CTRL";

// =============================================================================
//  Estado interno (single-consumer = sem mutex)
// =============================================================================
static char     s_typed_password[PASSWORD_MAX_LENGTH + 1] = {0};
static size_t   s_typed_length = 0;
static bool     s_is_locked = true;
static bool     s_is_blocked = false;
static bool     s_is_authorized_window = false;
static bool     s_intrusion_already_reported = false;
static int      s_failed_attempts = 0;
static uint64_t s_authorized_window_started_at_us = 0;
static uint64_t s_blocked_period_started_at_us = 0;

static esp_timer_handle_t s_authorized_window_timer = NULL;
static esp_timer_handle_t s_blocked_period_timer    = NULL;

// =============================================================================
//  Helpers
// =============================================================================
static void secure_zero(void *p, size_t n) {
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n--) *v++ = 0;
}

static void clear_typed_password(void) {
    secure_zero(s_typed_password, sizeof(s_typed_password));
    s_typed_length = 0;
}

static bool password_equal_ct(const char *typed, size_t len, const char *expected) {
    size_t exp_len = strlen(expected);
    if (len != exp_len) return false;
    volatile int diff = 0;
    for (size_t i = 0; i < len; i++) diff |= typed[i] ^ expected[i];
    return diff == 0;
}

// Forward declarations das callbacks (definidas mais abaixo) e do enqueue.
// Como a fila vive em tasks.c, declaramos o prototípo aqui para evitar
// inclusão circular de headers.
bool safe_event_enqueue_authorized_window_expired(void);
bool safe_event_enqueue_blocked_period_ended(void);

static void on_authorized_window_expired(void *arg) {
    (void)arg;
    safe_event_enqueue_authorized_window_expired();
}

static void on_blocked_period_expired(void *arg) {
    (void)arg;
    safe_event_enqueue_blocked_period_ended();
}

static void start_authorized_window_timer(void) {
    esp_timer_stop(s_authorized_window_timer);
    esp_timer_start_once(s_authorized_window_timer, (uint64_t)OPEN_TIME_MS * 1000);
}

static void start_blocked_period_timer(void) {
    esp_timer_stop(s_blocked_period_timer);
    esp_timer_start_once(s_blocked_period_timer, (uint64_t)BLOCK_TIME_MS * 1000);
}

static uint64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// =============================================================================
//  Transições de estado
// =============================================================================
static void apply_locked_state(bool locked) {
    s_is_locked = locked;
    if (locked) {
        servo_lock();
        led_green(false);
        ESP_LOGI(TAG, "TRAVADO");
        lcd_show_locked_screen();
    } else {
        servo_unlock();
        led_green(true);
        ESP_LOGI(TAG, "DESTRAVADO");
        lcd_show("ACESSO LIBERADO", "* para trancar");
    }
}

static void enter_blocked_mode(void) {
    s_is_blocked = true;
    clear_typed_password();
    s_blocked_period_started_at_us = esp_timer_get_time();
    start_blocked_period_timer();

    ESP_LOGI(TAG, "BLOQUEADO por excesso de tentativas");
    lcd_show("BLOQUEADO!", "Aguarde 20s");
    led_red(true);
    event_sender_enqueue("TOO_MANY_ATTEMPTS", s_failed_attempts);
    buzzer_blocked();
}

static void unlock_safe(void) {
    s_failed_attempts = 0;
    s_is_authorized_window = true;
    s_intrusion_already_reported = false;
    s_authorized_window_started_at_us = esp_timer_get_time();
    start_authorized_window_timer();

    led_red(false);
    apply_locked_state(false);

    int initial_brightness = ldr_read_brightness();
    bool is_initially_dark = initial_brightness < LIGHT_DARK_THRESHOLD;
    if (is_initially_dark) {
        safe_handle_ambient_light_dropped(initial_brightness);
    } else {
        event_sender_enqueue("SAFE_OPENED", 0);
    }
    buzzer_success();
}

static void deny_access(void) {
    s_failed_attempts++;
    ESP_LOGI(TAG, "Senha incorreta %d/%d", s_failed_attempts, MAX_ATTEMPTS);

    char line2[17];
    snprintf(line2, sizeof(line2), "Tentativa %d/%d", s_failed_attempts, MAX_ATTEMPTS);
    lcd_show("SENHA INCORRETA", line2);

    if (s_failed_attempts >= MAX_ATTEMPTS) {
        enter_blocked_mode();
        return;
    }

    led_red_blink(3, 180, 100);
    buzzer_error();
    vTaskDelay(pdMS_TO_TICKS(800));
    lcd_show_locked_screen();
}

static void evaluate_typed_password(void) {
    if (password_equal_ct(s_typed_password, s_typed_length, CORRECT_PASSWORD)) {
        unlock_safe();
    } else {
        deny_access();
    }
    clear_typed_password();
}

// =============================================================================
//  API publica
// =============================================================================
void safe_controller_init(void) {
    const esp_timer_create_args_t auth_args = {
        .callback        = &on_authorized_window_expired,
        .arg             = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name            = "auth_window",
        .skip_unhandled_events = false,
    };
    ESP_ERROR_CHECK(esp_timer_create(&auth_args, &s_authorized_window_timer));

    const esp_timer_create_args_t blocked_args = {
        .callback        = &on_blocked_period_expired,
        .arg             = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name            = "blocked",
        .skip_unhandled_events = false,
    };
    ESP_ERROR_CHECK(esp_timer_create(&blocked_args, &s_blocked_period_timer));

    apply_locked_state(true);
    ESP_LOGI(TAG, "Pronto. Digite a senha e pressione #");
    ESP_LOGI(TAG, "Use * para limpar e # para confirmar");
}

void safe_handle_key_pressed(char key) {
    if (s_is_blocked) {
        ESP_LOGI(TAG, "Tecla ignorada: bloqueado");
        return;
    }

    if (!s_is_locked) {
        if (key == '*') {
            clear_typed_password();
            buzzer_key();
            s_is_authorized_window = false;
            esp_timer_stop(s_authorized_window_timer);
            apply_locked_state(true);
        }
        return;
    }

    if (key == '*') {
        clear_typed_password();
        buzzer_key();
        lcd_show_password_mask(0);
        led_green_blink(2, 80, 60);
        return;
    }

    if (key == '#') {
        if (s_typed_length == 0) return;
        lcd_show("VALIDANDO...", "");
        led_green_pulse(120);
        evaluate_typed_password();
        return;
    }

    const size_t soft_limit = strlen(CORRECT_PASSWORD);
    if (key >= '0' && key <= '9' &&
        s_typed_length < soft_limit && s_typed_length < PASSWORD_MAX_LENGTH) {
        s_typed_password[s_typed_length++] = key;
        s_typed_password[s_typed_length] = '\0';
        buzzer_key();
        lcd_show_password_mask(s_typed_length);
        led_green_pulse(60);
    }
}

void safe_handle_ambient_light_dropped(int raw_level) {
    if (!s_is_authorized_window) return;
    if (s_intrusion_already_reported) return;

    s_intrusion_already_reported = true;
    led_red(true);
    buzzer_intrusion();
    ESP_LOGI(TAG, "LUZ BAIXA detectada (brilho=%d) com cofre aberto", raw_level);
    lcd_show("ALERTA!", "AMBIENTE ESCURO");
    event_sender_enqueue("LIGHT_DROP_INTRUSION", raw_level);
}

void safe_handle_authorized_window_expired(void) {
    if (!s_is_authorized_window) return;
    s_is_authorized_window = false;

    s_intrusion_already_reported = false;
    led_red(false);
    apply_locked_state(true);

    uint64_t elapsed_ms = now_ms() - (s_authorized_window_started_at_us / 1000);
    ESP_LOGI(TAG, "Janela autorizada encerrada - duracao real: %llu ms", elapsed_ms);
}

void safe_handle_blocked_period_ended(void) {
    if (!s_is_blocked) return;
    s_is_blocked = false;
    s_failed_attempts = 0;
    led_red(false);

    uint64_t elapsed_ms = now_ms() - (s_blocked_period_started_at_us / 1000);
    ESP_LOGI(TAG, "Bloqueio encerrado - duracao real: %llu ms", elapsed_ms);
    lcd_show_locked_screen();
}
```

- [ ] **Step 2: Atualizar `src/CMakeLists.txt`**

Adicionar `"core/safe_controller.c"` e include path:
```cmake
    SRCS
        "main.c"
        "hardware/periph.c"
        "hardware/lcd_hd44780.c"
        "hardware/keypad.c"
        "network/wifi_manager.c"
        "network/event_sender.c"
        "core/safe_controller.c"
    INCLUDE_DIRS
        "."
        "hardware"
        "network"
        "core"
```

- [ ] **Step 3: Build verification**

```bash
pio run
```
Esperado: warning `safe_event_enqueue_authorized_window_expired` / `safe_event_enqueue_blocked_period_ended` declarado mas não definido (linker error). Isso é esperado — vamos definir essas funções em Task 13 (tasks.c). Se o erro de linker bloquear o build, prossiga para Task 13 e rode `pio run` no fim dela.

Se quiser confirmar isolado, comente temporariamente as 2 chamadas a `safe_event_enqueue_*` em `on_*_expired` (deixa só `(void)arg;`), roda `pio run`, depois descomenta. Esse "stub temporário" não é obrigatório se planeja seguir direto pra Task 13.

- [ ] **Step 4: Commit (opcional)**

```bash
git add -A && git commit -m "core: safe_controller em C puro (state machine + esp_timer)"
```

---

## Task 13: Tasks — orquestração FreeRTOS

**Files:**
- Create: `src/tasks/tasks.h`
- Create: `src/tasks/tasks.c`
- Modify: `src/CMakeLists.txt`

- [ ] **Step 1: Criar `src/tasks/tasks.h`**

```c
#pragma once

#include <stdbool.h>
#include <stdint.h>

// =============================================================================
//  Orquestração FreeRTOS
//
//  Centraliza filas e criação de tasks. Produtores (keypad, light_monitor,
//  esp_timer callbacks) enfileiram safe_event_t. Consumidor (safe_controller
//  task) bloqueia em xQueueReceive e despacha para handler.
// =============================================================================

typedef enum {
    EVT_KEY_PRESSED,
    EVT_AMBIENT_LIGHT_DROPPED,
    EVT_AUTHORIZED_WINDOW_EXPIRED,
    EVT_BLOCKED_PERIOD_ENDED,
} safe_event_kind_t;

typedef struct {
    safe_event_kind_t kind;
    union {
        char key_char;
        int  light_level;
    } payload;
} safe_event_t;

bool enqueue_safe_event(const safe_event_t *event);
void tasks_init(void);
```

- [ ] **Step 2: Criar `src/tasks/tasks.c`**

```c
#include "tasks.h"
#include "config.h"
#include "hardware.h"
#include "network.h"
#include "safe_controller.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "TASKS";

static QueueHandle_t s_safe_event_queue = NULL;

bool enqueue_safe_event(const safe_event_t *event) {
    if (s_safe_event_queue == NULL) return false;
    if (xQueueSend(s_safe_event_queue, event, 0) == pdTRUE) return true;
    ESP_LOGW(TAG, "safe_event_queue cheia, evento kind=%u descartado",
             (unsigned)event->kind);
    return false;
}

// Helpers chamados pelos callbacks dos esp_timer em safe_controller.c.
// Os names são exóticos pra deixar claro que pertencem ao protocolo entre
// safe_controller (declara forward) e tasks (define).
bool safe_event_enqueue_authorized_window_expired(void) {
    safe_event_t ev = { .kind = EVT_AUTHORIZED_WINDOW_EXPIRED };
    return enqueue_safe_event(&ev);
}

bool safe_event_enqueue_blocked_period_ended(void) {
    safe_event_t ev = { .kind = EVT_BLOCKED_PERIOD_ENDED };
    return enqueue_safe_event(&ev);
}

// -----------------------------------------------------------------------------
//  TASKS
// -----------------------------------------------------------------------------
static void task_keypad_poller(void *arg) {
    (void)arg;
    for (;;) {
        char k = keypad_scan();
        if (k != 0) {
            safe_event_t ev = { .kind = EVT_KEY_PRESSED, .payload.key_char = k };
            enqueue_safe_event(&ev);
        }
        vTaskDelay(pdMS_TO_TICKS(KEYPAD_POLL_PERIOD_MS));
    }
}

static void task_light_monitor(void *arg) {
    (void)arg;
    bool was_dark = false;
    for (;;) {
        int brightness = ldr_read_brightness();
        bool is_dark = brightness < LIGHT_DARK_THRESHOLD;

        if (is_dark != was_dark) {
            ESP_LOGI("LIGHT", "%s -> %s  brilho=%d/4095",
                     was_dark ? "ESCURO" : "CLARO",
                     is_dark  ? "ESCURO" : "CLARO", brightness);
        }

        // Edge-trigger: dispara só na transição CLARO -> ESCURO.
        if (is_dark && !was_dark) {
            safe_event_t ev = {
                .kind = EVT_AMBIENT_LIGHT_DROPPED,
                .payload.light_level = brightness,
            };
            enqueue_safe_event(&ev);
        }
        was_dark = is_dark;
        vTaskDelay(pdMS_TO_TICKS(LIGHT_SAMPLE_INTERVAL_MS));
    }
}

static void task_safe_controller(void *arg) {
    (void)arg;
    safe_event_t ev;
    for (;;) {
        if (xQueueReceive(s_safe_event_queue, &ev, portMAX_DELAY) != pdTRUE) continue;

        switch (ev.kind) {
            case EVT_KEY_PRESSED:
                safe_handle_key_pressed(ev.payload.key_char);
                break;
            case EVT_AMBIENT_LIGHT_DROPPED:
                safe_handle_ambient_light_dropped(ev.payload.light_level);
                break;
            case EVT_AUTHORIZED_WINDOW_EXPIRED:
                safe_handle_authorized_window_expired();
                break;
            case EVT_BLOCKED_PERIOD_ENDED:
                safe_handle_blocked_period_ended();
                break;
        }
    }
}

static void task_wifi_supervisor(void *arg) {
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(WIFI_CHECK_INTERVAL_MS));
        if (!wifi_is_connected()) {
            ESP_LOGW(TAG, "Wi-Fi caiu - handler de evento faz reconexao automatica");
        }
    }
}

// -----------------------------------------------------------------------------
//  Bootstrap
// -----------------------------------------------------------------------------
void tasks_init(void) {
    s_safe_event_queue = xQueueCreate(SAFE_EVENT_QUEUE_DEPTH, sizeof(safe_event_t));
    configASSERT(s_safe_event_queue != NULL);

    xTaskCreate(task_keypad_poller,    "keypad",    TASK_STACK_KEYPAD_BYTES,
                NULL, TASK_PRIORITY_KEYPAD,     NULL);
    xTaskCreate(task_light_monitor,    "lightMon",  TASK_STACK_LIGHT_BYTES,
                NULL, TASK_PRIORITY_LIGHT,      NULL);
    xTaskCreate(task_safe_controller,  "safeCtrl",  TASK_STACK_CONTROLLER_BYTES,
                NULL, TASK_PRIORITY_CONTROLLER, NULL);
    xTaskCreate(task_wifi_supervisor,  "wifiSup",   TASK_STACK_WIFI_BYTES,
                NULL, TASK_PRIORITY_WIFI,       NULL);
    // event_sender_task ja foi spawn em event_sender_init() (task #11).
}
```

- [ ] **Step 3: Atualizar `src/CMakeLists.txt`**

Adicionar `"tasks/tasks.c"` e include path:
```cmake
    SRCS
        "main.c"
        "hardware/periph.c"
        "hardware/lcd_hd44780.c"
        "hardware/keypad.c"
        "network/wifi_manager.c"
        "network/event_sender.c"
        "core/safe_controller.c"
        "tasks/tasks.c"
    INCLUDE_DIRS
        "."
        "hardware"
        "network"
        "core"
        "tasks"
```

- [ ] **Step 4: Build verification**

```bash
pio run
```
Esperado: SUCCESS. As funções `safe_event_enqueue_*` agora estão definidas em tasks.c, satisfazendo as forward declarations em safe_controller.c.

- [ ] **Step 5: Commit (opcional)**

```bash
git add -A && git commit -m "tasks: queue central + 4 tasks FreeRTOS (keypad/light/ctrl/wifiSup)"
```

---

## Task 14: `main.c` — wire-up final

**Files:**
- Modify: `src/main.c`

- [ ] **Step 1: Substituir `src/main.c` por versão completa**

```c
#include "esp_log.h"

#include "hardware.h"
#include "network.h"
#include "safe_controller.h"
#include "tasks.h"

static const char *TAG = "MAIN";

void app_main(void) {
    ESP_LOGI(TAG, "=================================");
    ESP_LOGI(TAG, "  COFRE INTELIGENTE ESP32-C3");
    ESP_LOGI(TAG, "=================================");

    hardware_init();
    wifi_manager_init();
    event_sender_init();
    safe_controller_init();
    tasks_init();

    ESP_LOGI(TAG, "Bootstrap completo. Scheduler segue rodando as tasks.");
}
```

- [ ] **Step 2: Build verification**

```bash
pio run
```
Esperado: SUCCESS. Binário completo gerado em `.pio/build/cofre-c3/firmware.bin`.

Verificar tamanho com:
```bash
ls -lh .pio/build/cofre-c3/firmware.bin
```
Esperado: ~700 KB - 1.2 MB (cabe na partição app default de 1 MB OU partição estendida do board; PlatformIO ajusta automaticamente se necessário).

- [ ] **Step 3: Commit (opcional)**

```bash
git add -A && git commit -m "main: pipeline completo em app_main()"
```

---

## Task 15: Wokwi — `wokwi.toml` + `diagram.json`

**Files:**
- Modify: `wokwi.toml`
- Modify: `diagram.json` (substituição completa)

- [ ] **Step 1: Atualizar `wokwi.toml`**

Substituir conteúdo de `/home/mateus/Development/projects/faculdade/cofre/wokwi.toml` por:
```toml
[wokwi]
version = 1
firmware = ".pio/build/cofre-c3/firmware.bin"
elf = ".pio/build/cofre-c3/firmware.elf"
rfc2217ServerPort = 4000
```

- [ ] **Step 2: Substituir `diagram.json` por inteiro**

Substituir conteúdo de `/home/mateus/Development/projects/faculdade/cofre/diagram.json` por:
```json
{
  "version": 1,
  "author": "Mateus",
  "editor": "wokwi",
  "parts": [
    {
      "type": "wokwi-esp32-c3-devkitm-1",
      "id": "esp",
      "top": 0,
      "left": 0,
      "attrs": {}
    },
    {
      "type": "wokwi-membrane-keypad",
      "id": "keypad1",
      "top": -240,
      "left": -320,
      "attrs": {}
    },
    {
      "type": "wokwi-lcd1602",
      "id": "lcd1",
      "top": -210,
      "left": 120,
      "attrs": { "pins": "i2c" }
    },
    {
      "type": "wokwi-servo",
      "id": "servo1",
      "top": 210,
      "left": -260,
      "attrs": {}
    },
    {
      "type": "wokwi-led",
      "id": "led1",
      "top": -80,
      "left": 310,
      "attrs": { "color": "green" }
    },
    {
      "type": "wokwi-resistor",
      "id": "r1",
      "top": -30,
      "left": 300,
      "attrs": { "value": "220" }
    },
    {
      "type": "wokwi-led",
      "id": "led2",
      "top": 10,
      "left": 310,
      "attrs": { "color": "red" }
    },
    {
      "type": "wokwi-resistor",
      "id": "r2",
      "top": 60,
      "left": 300,
      "attrs": { "value": "220" }
    },
    {
      "type": "wokwi-buzzer",
      "id": "bz1",
      "top": 110,
      "left": 310,
      "attrs": { "volume": "0.1" }
    },
    {
      "type": "wokwi-photoresistor-sensor",
      "id": "ldr1",
      "top": 280,
      "left": -130,
      "attrs": {}
    }
  ],
  "connections": [
    [ "esp:TX",  "$serialMonitor:RX", "", [] ],

    [ "esp:1", "keypad1:R1", "green", [ "h0" ] ],
    [ "esp:2", "keypad1:R2", "green", [ "h0" ] ],
    [ "esp:3", "keypad1:R3", "green", [ "h0" ] ],
    [ "esp:4", "keypad1:R4", "green", [ "h0" ] ],
    [ "esp:5", "keypad1:C1", "blue",  [ "h0" ] ],
    [ "esp:6", "keypad1:C2", "blue",  [ "h0" ] ],
    [ "esp:7", "keypad1:C3", "blue",  [ "h0" ] ],

    [ "esp:8", "lcd1:SDA",   "green",  [ "h0" ] ],
    [ "esp:9", "lcd1:SCL",   "yellow", [ "h0" ] ],
    [ "esp:3V3", "lcd1:VCC", "red",    [ "h0" ] ],
    [ "esp:GND.1", "lcd1:GND", "black", [ "h0" ] ],

    [ "esp:10", "servo1:PWM", "orange", [ "h0" ] ],
    [ "esp:5V", "servo1:V+",  "red",    [ "h0" ] ],
    [ "esp:GND.2", "servo1:GND", "black", [ "h0" ] ],

    [ "esp:18", "led1:A", "green", [ "h0" ] ],
    [ "led1:C", "r1:1",   "green", [ "v0" ] ],
    [ "r1:2",   "esp:GND.1", "black", [ "h0" ] ],

    [ "esp:19", "led2:A", "red", [ "h0" ] ],
    [ "led2:C", "r2:1",   "red", [ "v0" ] ],
    [ "r2:2",   "esp:GND.1", "black", [ "h0" ] ],

    [ "esp:20", "bz1:1", "orange", [ "h0" ] ],
    [ "bz1:2",  "esp:GND.2", "black", [ "h0" ] ],

    [ "esp:3V3",   "ldr1:VCC", "red",    [ "h0" ] ],
    [ "esp:GND.1", "ldr1:GND", "black",  [ "h0" ] ],
    [ "esp:0",     "ldr1:AO",  "yellow", [ "h0" ] ]
  ],
  "dependencies": {},
  "serialMonitor": {
    "display": "always",
    "newline": "lf"
  }
}
```

**Notas:**
- Diagrama removeu o `wokwi-slide-switch` (sw1) e suas 2 conexões — sem sensor de porta.
- Keypad sem 4ª coluna (C4 não conectada).
- Conexão `esp:RX → $serialMonitor:TX` removida — firmware não usa RX.
- Se o Wokwi reclamar de pin names sem prefixo `IO`, troque `esp:1` por `esp:IO1` etc.

- [ ] **Step 3: Commit (opcional)**

```bash
git add wokwi.toml diagram.json
git commit -m "wokwi: diagrama ESP32-C3 com novos pinos, sem slide-switch, keypad 4x3"
```

---

## Task 16: Build verification final + auditoria de compliance

**Files:** nenhum (verificação)

- [ ] **Step 1: Build clean do zero**

```bash
cd /home/mateus/Development/projects/faculdade/cofre
rm -rf .pio/build/cofre-c3
pio run
```
Esperado: SUCCESS. `.pio/build/cofre-c3/firmware.bin` gerado.

- [ ] **Step 2: Auditoria de compliance R3 (greps obrigatórios)**

Cada grep abaixo DEVE retornar vazio:
```bash
# Sem Arduino headers
grep -rn "Arduino\.h\|Keypad\.h\|LiquidCrystal_I2C\|HTTPClient\|ESP32Servo\|ArduinoJson\|WiFi\.h\|Wire\.h" src/

# Sem API Arduino C++
grep -rn "\bString\b\|\bsetup()\|\bloop()\|\bpinMode\b\|\bdigitalWrite\b\|\bdigitalRead\b\|\banalogRead\b\|delayMicroseconds\b" src/

# Sem .cpp em src/
find src/ -name "*.cpp"
```

Todos vazios = ✅ compliance R3 confirmado.

- [ ] **Step 3: Verificar tamanho do binário**

```bash
ls -lh .pio/build/cofre-c3/firmware.bin
```
Critério: < 1.5 MB (cabe na partition default).

- [ ] **Step 4: Commit final (opcional)**

```bash
git add -A && git commit -m "verify: build limpo + compliance R3 auditada"
```

---

## Task 17: Smoke test no Wokwi (manual)

**Files:** nenhum (validação runtime)

- [ ] **Step 1: Iniciar Wokwi**

No VS Code, abrir paleta de comandos e rodar `Wokwi: Start Simulator`. Ou via wokwi-cli se preferir. O simulador carrega `diagram.json` + binário em `.pio/build/cofre-c3/firmware.bin`.

- [ ] **Step 2: Subir o backend (para validar HTTP)**

```bash
cd /home/mateus/Development/projects/faculdade/cofre
docker-compose up -d backend
docker-compose logs -f backend
```
(Deixar o `logs -f` rodando numa segunda janela durante os testes.)

- [ ] **Step 3: Checklist de smoke test (cenários da spec §10)**

Para cada item, observar monitor serial Wokwi + LCD + Wokwi visual + logs do backend. Marcar conforme passa.

**5.1 Drivers (visual no Wokwi):**

- [ ] Boot: logs `=== COFRE INTELIGENTE ESP32-C3 ===` → `[CTRL] TRAVADO` → `[CTRL] Pronto. Digite a senha e pressione #`
- [ ] LCD mostra `COFRE TRAVADO` / `Senha:` na partida
- [ ] Servo posicionado em 0° (visualmente travado)
- [ ] LEDs apagados, buzzer mudo

**5.2 State machine:**

- [ ] Digitar `1234#` → servo gira para ~90°, LED verde acende, LCD `ACESSO LIBERADO`, log `[CTRL] DESTRAVADO`
- [ ] Backend recebe POST `SAFE_OPENED` (visível no `docker-compose logs backend`)
- [ ] Aguardar 8 s sem mexer → servo volta a 0°, LCD `COFRE TRAVADO`, log `Janela autorizada encerrada - duracao real: ~8000 ms` (tolerância ±50 ms)
- [ ] Destravar de novo, apertar `*` → trava imediatamente, sem segundo log de "Janela autorizada encerrada"
- [ ] Digitar `9999#` → LED vermelho pisca 3×, buzzer "error", LCD `SENHA INCORRETA Tentativa 1/3`
- [ ] Errar 3× → bloqueio: LCD `BLOQUEADO! Aguarde 20s`, LED vermelho sólido, evento `TOO_MANY_ATTEMPTS` chega no backend
- [ ] Tentar tecla durante bloqueio → log `Tecla ignorada: bloqueado`
- [ ] Aguardar 20 s → bloqueio limpa, log `Bloqueio encerrado - duracao real: ~20000 ms`

**5.3 Sensores e edge cases:**

- [ ] Destravar com senha correta, durante a janela arrastar slider do LDR no Wokwi para escuro → LCD `ALERTA! AMBIENTE ESCURO`, LED vermelho aceso, buzzer "intrusion", evento `LIGHT_DROP_INTRUSION` no backend
- [ ] Arrastar LDR para escuro ANTES de digitar senha; digitar `1234#` → dispara `LIGHT_DROP_INTRUSION` em vez de `SAFE_OPENED` (deduplicação)
- [ ] Manter LDR escuro vários segundos → apenas 1 evento na borda (sem flood)

**5.4 Robustez de entrada:**

- [ ] Sequência `*#**####*` → cada `#` com buffer vazio é ignorado; sem crash
- [ ] Digitar `12345#` (5 dígitos) → buffer trunca em 4 (`PASSWORD_MAX_LENGTH` soft limit = `strlen(CORRECT_PASSWORD)` = 4); o 5º dígito é ignorado e `#` valida o que tem

- [ ] **Step 4: Diagnóstico de falhas (se houver)**

Se algum item falhar, anote:
- Qual passo
- Esperado vs observado
- Logs serial relevantes (últimas linhas)

Casos comuns:
- LCD em branco → erro no init I2C (endereço errado? confira `LCD_I2C_ADDR=0x27`)
- Keypad não responde → verifique fiação no diagrama (rows/cols corretos)
- Wi-Fi não conecta → confira SSID `Wokwi-GUEST` (no Wokwi, sem senha)
- Eventos não chegam no backend → confira `host.wokwi.internal:3000` acessível, backend up

- [ ] **Step 5: Commit final (opcional)**

```bash
git add -A && git commit -m "verify: smoke test ESP32-C3 OK no Wokwi"
```

---

## Verificação de cobertura contra o spec

- ✅ `platformio.ini` framework=espidf, board=esp32-c3-devkitm-1 (Task 1)
- ✅ `sdkconfig.defaults` com overrides (Task 1)
- ✅ `config.h` com todas as constantes (Task 2)
- ✅ `main.c` com `app_main()` (Tasks 1, 9, 14)
- ✅ LED driver em C (Task 3)
- ✅ LCD HD44780 driver próprio (Task 4)
- ✅ Keypad varredura manual 4×3 (Task 5)
- ✅ Servo via LEDC timer 0 (Task 6)
- ✅ Buzzer via LEDC timer 1 (Task 7)
- ✅ LDR via esp_adc/adc_oneshot (Task 8)
- ✅ Wi-Fi via esp_wifi (Task 10)
- ✅ HTTP via esp_http_client + snprintf JSON (Task 11)
- ✅ SafeController state machine em C (Task 12)
- ✅ Tasks FreeRTOS single-core (Task 13)
- ✅ Diagrama Wokwi atualizado (Task 15)
- ✅ Build clean + compliance R3 (Task 16)
- ✅ Smoke test runtime (Task 17)

**Sem placeholders, sem TBD, sem referências a símbolos não definidos.** Cada task é auto-contida e tem código completo.
