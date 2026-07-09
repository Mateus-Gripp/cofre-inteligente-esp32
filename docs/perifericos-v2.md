# Periféricos do Cofre — detalhamento por driver (C/ESP-IDF)

**Versão:** 2.0 (C/ESP-IDF, sem Arduino)
**Companion:** [`arquitetura-cofre-v2.md`](arquitetura-cofre-v2.md)

Este documento detalha cada periférico: pinagem, protocolo, código C real, justificativa técnica e referência ao arquivo-fonte. Útil para a defesa R3 ("Detalhes de Implementação" e "Justificativas Técnicas").

---

## Mapa rápido dos periféricos

| Periférico | GPIO | Protocolo | Driver ESP-IDF | Código |
|------------|------|-----------|----------------|--------|
| LEDs verde/vermelho | 18, 19 | Digital out | `driver/gpio.h` | [`periph.c:15-59`](../src/hardware/periph.c) |
| Servo | 10 | PWM (LEDC Timer 0, 50 Hz) | `driver/ledc.h` | [`periph.c:82-110`](../src/hardware/periph.c) |
| Keypad 4×3 | 1–7 | Varredura matricial manual | `driver/gpio.h` | [`keypad.c`](../src/hardware/keypad.c) (todo arquivo) |
| LCD 16×2 HD44780 | 8 (SDA), 9 (SCL) | I²C 100 kHz → PCF8574 → HD44780 (4-bit) | `driver/i2c_master.h` | [`lcd_hd44780.c`](../src/hardware/lcd_hd44780.c) (todo arquivo) |
| LDR | 0 (ADC1_CH0) | ADC oneshot 12-bit, atenuação 12 dB | `esp_adc/adc_oneshot.h` | [`periph.c:113-134`](../src/hardware/periph.c) |

---

# 1. LEDs (verde e vermelho)

**Código:** [`src/hardware/periph.c:15-59`](../src/hardware/periph.c) (init + funções de uso). API exposta em [`hardware.h`](../src/hardware/hardware.h) (`led_green`, `led_red`, `led_green_pulse`, `led_red_blink`, `led_green_blink`).

## 1.1 Conexão física

```
  ESP32-C3 GPIO 18 ───────┐
                          │
                          ▼
                       ┌──┴──┐       ┌──────┐
                       │ LED │───────│ 220Ω │────► GND
                       │verde│       └──────┘
                       └─────┘

  ESP32-C3 GPIO 19 ───────┐
                          │
                          ▼
                       ┌──┴──┐       ┌──────┐
                       │ LED │───────│ 220Ω │────► GND
                       │verm.│       └──────┘
                       └─────┘
```

## 1.2 Driver

```c
static void leds_init(void) {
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

void led_green(bool on) { gpio_set_level(GREEN_LED_PIN, on ? 1 : 0); }
void led_red(bool on)   { gpio_set_level(RED_LED_PIN,   on ? 1 : 0); }
```

## 1.3 Por que `gpio_reset_pin` antes do `gpio_config`

GPIO 18 e 19 são USB D−/D+ do C3. Embora o flag `CONFIG_ESP_CONSOLE_SECONDARY_NONE=y` em `sdkconfig.defaults` desabilite o USB-Serial-JTAG (liberando os pinos), o estado inicial dos pinos pode estar com função peripheral ou pull-up. `gpio_reset_pin` retorna ao estado default (GPIO function, sem pull, sem direção).

## 1.4 Funções de UX em cima do driver básico

`led_green_pulse`, `led_red_blink(times, on_ms, off_ms)` e `led_green_blink` usam `vTaskDelay` (em vez de busy-wait) para liberar o scheduler durante os blinks. Importante porque essas funções são chamadas de dentro da `task_safe_controller`, e queremos que outras tasks (light_monitor, event_sender) continuem rodando.

---

# 2. Buzzer — REMOVIDO do projeto

O buzzer foi planejado originalmente para feedback sonoro (tons em pressionamento de tecla, sucesso, erro, bloqueio e intrusão). Durante o bring-up no Wokwi descobrimos que o ESP32-C3 não tinha um pino disponível para o buzzer sem conflitar com a console UART0 (que reivindica GPIO 20 e 21 desde o boot ROM). Múltiplas tentativas de fix falharam de forma persistente.

**Tentativas realizadas (todas malsucedidas):**

1. Buzzer no GPIO 20 com `gpio_reset_pin(20)` antes do `ledc_channel_config` — buzzer mudo
2. Swap: buzzer no GPIO 7, keypad col 3 no GPIO 20 — buzzer funcionou, mas teclas 3, 6, 9 e # (toda a col 3) ficaram inacessíveis
3. Desconectar U0RXD do GPIO matrix via `esp_rom_gpio_connect_in_signal` — sem efeito suficiente
4. Desabilitar UART0 RX via `CONFIG_ESP_CONSOLE_UART_RX_GPIO=-1` no sdkconfig — ainda houve instabilidade no Wokwi

**Decisão:** remover o buzzer do projeto. Detalhes completos em [`arquitetura-cofre-v2.md` §9.7](arquitetura-cofre-v2.md). O sistema mantém feedback rico ao usuário via LCD, LEDs e servo.

**Arquivos afetados pela remoção:**
- `src/hardware/periph.c` — todo o bloco `buzzer_*` removido
- `src/hardware/hardware.h` — declarações `buzzer_*` removidas
- `src/core/safe_controller.c` — 7 chamadas a `buzzer_*` removidas
- `diagram.json` — componente `wokwi-buzzer` removido

---

# 3. Servomotor (LEDC Timer 0, 50 Hz)

**Código:** [`src/hardware/periph.c:62-110`](../src/hardware/periph.c) (init + `servo_lock`/`servo_unlock`). API em [`hardware.h`](../src/hardware/hardware.h).

## 3.1 Conexão física

```
  ESP32-C3 GPIO 10 ───────► [Servo SG90 PWM]
  ESP32-C3 5V      ───────► [Servo SG90 V+]
  ESP32-C3 GND     ───────► [Servo SG90 GND]
```

O Wokwi simula o SG90 com alimentação a 5 V (servos hobby precisam de mais corrente que os 3.3 V do GPIO podem fornecer; 5 V do VBUS é o padrão).

## 3.2 Driver — init

```c
#define SERVO_LEDC_TIMER      LEDC_TIMER_0
#define SERVO_LEDC_CHANNEL    LEDC_CHANNEL_0
#define SERVO_LEDC_MODE       LEDC_LOW_SPEED_MODE
#define SERVO_DUTY_0_DEG      205   // ~0.5 ms de pulso
#define SERVO_DUTY_90_DEG     614   // ~1.5 ms de pulso

void servo_init(void) {
    ledc_timer_config_t timer_cfg = {
        .speed_mode      = SERVO_LEDC_MODE,
        .timer_num       = SERVO_LEDC_TIMER,
        .duty_resolution = LEDC_TIMER_13_BIT,
        .freq_hz         = 50,            // padrão servos hobby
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

## 3.3 Cálculo do duty cycle

Para um servo SG90 controlado por PWM:
- Período = 20 ms (50 Hz)
- Pulso de 0.5 ms → 0°
- Pulso de 1.5 ms → 90°
- Pulso de 2.5 ms → 180°

Com resolução 13-bit (8192 contagens em 20 ms):
- `duty = (pulso_ms / 20.0) * 8192`
- Pulso 0.5 ms → duty = 0.5/20 × 8192 = **205**
- Pulso 1.5 ms → duty = 1.5/20 × 8192 = **614**

## 3.4 Por que 13-bit de resolução

8192 níveis sobre 20 ms = precisão de **2.4 µs por degrau**. Bem abaixo dos ~10 µs/grau do SG90 (que tem precisão mecânica de ~1°). Resolução fina o suficiente para qualquer posicionamento angular, com folga para ajustes futuros.

## 3.5 Sobre o uso do Timer 0 (somente servo)

O servo usa LEDC Timer 0 dedicado. Originalmente o projeto também tinha buzzer no Timer 1, justamente para isolar do servo (a frequência variável do buzzer não podia alterar os 50 Hz fixos do servo). Com a remoção do buzzer (§2), o Timer 1 ficou livre, mas mantemos o servo no Timer 0 por inércia da arquitetura.

---

# 4. Keypad 4×3 (varredura manual)

**Código:** [`src/hardware/keypad.c`](../src/hardware/keypad.c) (arquivo inteiro, ~95 linhas).
- `keypad_init` em [`keypad.c:25-59`](../src/hardware/keypad.c) — configura pinos
- `keypad_scan` em [`keypad.c:61-94`](../src/hardware/keypad.c) — algoritmo de varredura + debounce
- Chamado a cada 20 ms por [`task_keypad_poller`](../src/tasks/tasks.c) em `tasks.c:39-49`

## 4.1 Conexão física

```
                    ┌─────────────────────┐
                    │  Membrane Keypad    │
                    │  ┌───┬───┬───┐      │
                    │  │ 1 │ 2 │ 3 │      │   R1 ─────► ESP32-C3 GPIO 1
                    │  ├───┼───┼───┤      │
                    │  │ 4 │ 5 │ 6 │      │   R2 ─────► ESP32-C3 GPIO 2
                    │  ├───┼───┼───┤      │
                    │  │ 7 │ 8 │ 9 │      │   R3 ─────► ESP32-C3 GPIO 3
                    │  ├───┼───┼───┤      │
                    │  │ * │ 0 │ # │      │   R4 ─────► ESP32-C3 GPIO 4
                    │  └───┴───┴───┘      │
                    │     │   │   │       │
                    │     ▼   ▼   ▼       │
                    │   GPIO5 6 GPIO7     │
                    └─────────────────────┘
```

**Nota sobre o teclado físico:** o teclado no Wokwi é 4×4 (com coluna A/B/C/D); a 4ª coluna fica **desconectada**, eliminando essas teclas. O scan manual ignora a posição inexistente naturalmente.

**Histórico de pinagem:** durante o bring-up tentamos colocar a col 3 no GPIO 20 (que é U0RXD da console UART) para liberar o GPIO 7 ao buzzer. Não funcionou — as 4 teclas da col 3 ficaram inacessíveis por causa do claim residual do UART RX. Optamos por remover o buzzer e usar GPIO 7 (limpo, sem periférico default) para a col 3. Detalhes em [`arquitetura-cofre-v2.md` §9.7](arquitetura-cofre-v2.md).

## 4.2 Driver — init

```c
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

void keypad_init(void) {
    // Rows: output, default HIGH (idle do scanning).
    uint64_t row_mask = 0;
    for (int i = 0; i < KEYPAD_ROWS; i++) row_mask |= (1ULL << row_pins[i]);

    gpio_config_t row_cfg = {
        .pin_bit_mask = row_mask,
        .mode         = GPIO_MODE_OUTPUT,
        ...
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
        ...
    };
    gpio_config(&col_cfg);
}
```

## 4.3 Driver — algoritmo de scan

```c
char keypad_scan(void) {
    char detected = 0;
    for (int r = 0; r < KEYPAD_ROWS && detected == 0; r++) {
        gpio_set_level(row_pins[r], 0);    // ativa esta row (LOW)
        esp_rom_delay_us(5);                // settling time
        for (int c = 0; c < KEYPAD_COLS; c++) {
            if (gpio_get_level(col_pins[c]) == 0) {
                detected = layout[r][c];
                break;
            }
        }
        gpio_set_level(row_pins[r], 1);    // desativa
    }

    if (detected == 0) {
        s_last_key = 0;
        return 0;
    }

    // Debounce + supressão de auto-repeat
    int64_t now = esp_timer_get_time();
    if (detected != s_last_key ||
        (now - s_last_press_us) > ((int64_t)DEBOUNCE_MS * 1000)) {
        s_last_key      = detected;
        s_last_press_us = now;
        return detected;
    }
    return 0;
}
```

## 4.4 Como funciona a varredura matricial

1. **Estado idle:** todas as 4 rows em HIGH (output). As 3 cols em INPUT com pull-up — também em HIGH.
2. **Para cada row r (1 a 4):**
   - Drive a row r para LOW (output 0)
   - Aguarda 5 µs (settling para capacitância parasita)
   - Lê as 3 cols
   - Se alguma col está em LOW, há tecla pressionada na intersecção (r, c)
   - Devolve a row r para HIGH
3. **Sem tecla:** todas as cols ficam em HIGH (pull-up domina), retorna 0
4. **Com tecla:** retorna o caractere correspondente uma vez (debounce impede auto-repeat dentro de 150 ms)

## 4.5 Por que 5 µs de settling

Quando mudamos o nível de uma row, a capacitância parasita (entre traços do PCB, jumpers, etc.) precisa carregar/descarregar antes de ler as cols. 5 µs é tempo mais que suficiente para o C3 e protoboard (cap ~50 pF, RC ~3 ns), com margem para placas piores.

## 4.6 Por que pull-up interno (não externo)

ESP32-C3 tem pull-ups internos configuráveis via `GPIO_PULLUP_ENABLE`. Evita componentes adicionais (resistores externos), simplifica o circuito. Tipicamente ~45 kΩ, que é suficiente para um keypad de membrana.

## 4.7 Por que polling (e não interrupção por col)

Alternativa seria configurar cada col como `GPIO_INTR_NEGEDGE` (interrupção na borda de descida). Em teoria reage mais rápido e poupa CPU. Trade-offs reais:

- **Polling @ 20 ms** é absolutamente imperceptível para humano (humano reage em >100 ms)
- **Polling** simplifica o ghost handling em pressionamentos simultâneos (a varredura row-by-row resolve ambiguidades naturalmente)
- **Interrupção** exige debounce em ISR (complexo), sincronização da varredura ainda assim, e atendimento de N interrupções simultâneas

Polling a 20 ms é a escolha pragmática.

---

# 5. LCD 16×2 HD44780 via PCF8574 (I²C)

**Código:**
- Driver de baixo nível: [`src/hardware/lcd_hd44780.c`](../src/hardware/lcd_hd44780.c) e [`lcd_hd44780.h`](../src/hardware/lcd_hd44780.h)
- Helpers de UX (`lcd_show`, `lcd_show_locked_screen`, `lcd_show_password_mask`): [`src/hardware/periph.c:144-167`](../src/hardware/periph.c)

## 5.1 Conexão física

```
  ESP32-C3 GPIO 8 (SDA) ───────► [PCF8574 SDA]
  ESP32-C3 GPIO 9 (SCL) ───────► [PCF8574 SCL]
  ESP32-C3 3.3V         ───────► [PCF8574 VCC]
  ESP32-C3 GND          ───────► [PCF8574 GND]

                          PCF8574 (0x27)
                                │
                                ▼ (8 bits paralelos)
                          HD44780 (LCD 16×2)
```

O PCF8574 é um **expansor I²C de 8 bits**: converte os 2 fios I²C em 8 saídas paralelas, usadas para acionar o HD44780 em modo 4-bit + sinais de controle.

## 5.2 Mapeamento dos bits do PCF8574 → HD44780

| Bit PCF8574 | Função no HD44780 |
|-------------|-------------------|
| 0 (LSB) | RS (Register Select): 0 = comando, 1 = dado |
| 1 | R/W: sempre 0 (só escrita) |
| 2 | EN (Enable): pulso HIGH→LOW latcheia |
| 3 | Backlight: HIGH = ligado |
| 4 | DB4 (dado/comando bit 4) |
| 5 | DB5 |
| 6 | DB6 |
| 7 | DB7 (MSB) |

## 5.3 Driver — init

```c
#define LCD_I2C_ADDR    0x27
#define LCD_I2C_FREQ_HZ 100000

static i2c_master_dev_handle_t s_lcd_dev = NULL;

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

    // 2) Device handle (LCD no endereço 0x27)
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

    lcd_send_command(0x28);  // function set: 4-bit, 2 lines, 5x8 font
    lcd_send_command(0x0C);  // display on, cursor off
    lcd_send_command(0x01);  // clear
    esp_rom_delay_us(2000);
    lcd_send_command(0x06);  // entry mode: increment, no shift
}
```

## 5.4 Driver — envio de byte

Cada byte para o HD44780 vira **dois envios I²C ao PCF8574** (porque o HD44780 está em modo 4-bit):

```c
static void lcd_send_nibble(uint8_t nibble, uint8_t rs_bit) {
    // Nibble nos bits 7-4; RS no bit 0; backlight sempre on.
    uint8_t data = (nibble & 0xF0) | LCD_BIT_BL | rs_bit;
    lcd_send_raw(data | LCD_BIT_EN);    // pulso EN HIGH
    esp_rom_delay_us(1);
    lcd_send_raw(data);                  // pulso EN LOW (latching)
    esp_rom_delay_us(50);
}

static void lcd_send_byte(uint8_t byte, uint8_t rs_bit) {
    lcd_send_nibble(byte & 0xF0, rs_bit);                 // nibble alto
    lcd_send_nibble((byte << 4) & 0xF0, rs_bit);          // nibble baixo
}

static void lcd_send_command(uint8_t cmd) { lcd_send_byte(cmd, 0); }
static void lcd_send_data(uint8_t data)   { lcd_send_byte(data, LCD_BIT_RS); }
```

O **pulso EN** (HIGH→LOW) é o que faz o HD44780 latchear os bits de dado. Os tempos exigidos pelo datasheet são:
- EN HIGH: mínimo 230 ns (cumprido com `esp_rom_delay_us(1)` = 1 µs)
- EN LOW: mínimo 500 ns (idem)
- Tempo de comando: 37 µs típico, 1.52 ms para clear (cumprido com 50 µs de gap entre envios + 2 ms após clear)

## 5.5 API pública

```c
void lcd_init(void);                              // chamado uma vez por hardware_init
void lcd_clear(void);                             // limpa tela
void lcd_set_cursor(uint8_t row, uint8_t col);    // posiciona cursor (0,0) a (1,15)
void lcd_print(const char *str);                  // imprime string ASCII
```

E em cima desses, helpers de UX do cofre em `periph.c`:

```c
void lcd_show(const char *line1, const char *line2);   // limpa + imprime 2 linhas
void lcd_show_locked_screen(void);                     // mostra "COFRE TRAVADO / Senha:"
void lcd_show_password_mask(size_t typed_length);      // mostra "Senha: ****  "
```

## 5.6 Por que driver próprio (não biblioteca)

R3 proíbe `LiquidCrystal_I2C.h`. Implicações:
- Controle total do timing (importante para HD44780 com sequência sensível)
- Sem dependência externa (binário menor, mais previsível)
- **Demonstra domínio do protocolo I²C e do hardware do HD44780** — exatamente o que R3 pede ("Detalhes de Implementação")

---

# 6. LDR (sensor de luz via ADC oneshot)

**Código:**
- `ldr_init` e `ldr_read_brightness` em [`src/hardware/periph.c:113-134`](../src/hardware/periph.c)
- Polling a 500 ms: [`task_light_monitor`](../src/tasks/tasks.c) em `tasks.c:51-83`

## 6.1 Conexão física

```
  ESP32-C3 3.3V ───────┬────────┐
                       │        │
                  [LDR (resistência variável com luz)]
                       │        │
                       │        ▼
                       │   ESP32-C3 GPIO 0 (ADC1_CH0)
                       │
                  [Resistor série interno do módulo Wokwi]
                       │
                  GND ─┘
```

No módulo `wokwi-photoresistor-sensor`, o pino AO é a saída de um divisor de tensão LDR–R fixo:
- **Lux alto** → LDR baixa resistência → AO baixa tensão → ADC ~30 (raw)
- **Lux baixo** → LDR alta resistência → AO alta tensão → ADC ~4060 (raw)

A função `ldr_read_brightness()` inverte essa polaridade (`4095 - raw`) para que a lógica upstream trabalhe com a intuição "alto = claro".

## 6.2 Driver

```c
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

## 6.3 Por que `esp_adc/adc_oneshot.h` (não `driver/adc.h`)

A API `driver/adc.h` está **deprecated no ESP-IDF v5+**. A API nova (`esp_adc/adc_oneshot.h`) tem:
- Handle-based (suporta múltiplas instâncias/unidades)
- Melhor isolamento entre canais
- Recomendada pela Espressif para código novo

## 6.4 Por que atenuação 12 dB

O ESP32-C3 ADC mede internamente até ~750 mV. As atenuações ajustam a faixa de entrada:

| Atenuação | Faixa de entrada |
|-----------|------------------|
| 0 dB | 0 – 750 mV |
| 2.5 dB | 0 – 1.05 V |
| 6 dB | 0 – 1.3 V |
| 12 dB | 0 – ~3.3 V |

Como o divisor LDR contra 3.3 V varia toda a faixa, precisamos de **12 dB** para não saturar. Trade-off: linearidade do ADC fica pior nos extremos (típico para C3), mas para detecção de threshold (claro/escuro) isso não importa.

## 6.5 Por que 12-bit (não 9 ou 11)

12-bit (0–4095) é o máximo do C3 ADC. Para detecção de threshold (claro/escuro), 9-bit seria suficiente, mas:
- A penalidade de tempo é desprezível
- A inversão `4095 - raw` fica simétrica em 12-bit
- Mantém compatibilidade direta com o threshold `LIGHT_DARK_THRESHOLD = 1000` (definido em config.h)

## 6.6 Taxa de amostragem

`task_light_monitor` lê o LDR a cada **500 ms** (`LIGHT_SAMPLE_INTERVAL_MS = 500`).

| Frequência | Latência típica | Custo CPU |
|------------|-----------------|------------|
| 10 Hz (100 ms) | Sub-segundo | Maior |
| **2 Hz (500 ms)** | ~250 ms média | Mínimo |
| 1 Hz (1000 ms) | ~500 ms média | Mínimo |

Para detectar uma tentativa de obstrução (o invasor leva 1+ segundos para cobrir o sensor com algo), 2 Hz tem latência aceitável e overhead negligível.

## 6.7 Edge-trigger

`task_light_monitor` só publica `EVT_AMBIENT_LIGHT_DROPPED` na **transição CLARO → ESCURO**. Detalhes da decisão em `arquitetura-cofre-v2.md` §9.7.

---

# 7. Resumo de timings críticos

| Componente | Operação | Timing |
|------------|----------|--------|
| Keypad | Settling após drive de row | 5 µs (`esp_rom_delay_us(5)`) |
| Keypad | Debounce entre teclas | 150 ms (`DEBOUNCE_MS`) |
| Keypad | Período de scan | 20 ms (`KEYPAD_POLL_PERIOD_MS`) |
| LCD | Pulso EN do HD44780 | 1 µs HIGH + 50 µs gap |
| LCD | Wait após clear/return-home | 2 ms |
| LCD | Wait após init nibble 0x30 (1ª vez) | 4500 µs |
| Servo | Período PWM | 20 ms (50 Hz) |
| Servo | Pulso 0° / 90° | 0.5 ms / 1.5 ms |
| LDR | Período de amostragem | 500 ms (2 Hz) |
| Auth window | Duração | 8 000 ms (`OPEN_TIME_MS`) |
| Bloqueio | Duração | 20 000 ms (`BLOCK_TIME_MS`) |

---

# 8. Referências cruzadas

- Visão arquitetural geral → [`arquitetura-cofre-v2.md`](arquitetura-cofre-v2.md)
- Q&A para defesa → [`mapa-mental-defesa-v2.md`](mapa-mental-defesa-v2.md)
- Spec técnico da reescrita → [`superpowers/specs/2026-05-20-reescrita-c-espidf-design.md`](superpowers/specs/2026-05-20-reescrita-c-espidf-design.md)
- Código real:
  - `src/hardware/periph.c` — LEDs, servo, LDR, LCD helpers
  - `src/hardware/lcd_hd44780.{h,c}` — driver LCD
  - `src/hardware/keypad.c` — varredura manual
  - `src/hardware/hardware.h` — API HAL agregada
