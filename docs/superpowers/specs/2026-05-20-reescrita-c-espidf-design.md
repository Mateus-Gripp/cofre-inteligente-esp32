# Reescrita do Cofre Inteligente em C/ESP-IDF para ESP32-C3

**Data:** 2026-05-20
**Projeto:** Cofre Inteligente (EEL 7035 / UFSC) — Entregas R2 e R3
**Status:** ✅ IMPLEMENTADO (com 1 alteração pós-spec — ver nota)

> **Nota pós-implementação:** durante o bring-up, descobrimos um conflito persistente entre o buzzer no GPIO 20 e o claim do console UART0. Múltiplas tentativas de fix falharam (gpio_reset_pin, GPIO matrix disconnect, sdkconfig RX=-1, swap com keypad). **Decisão final: buzzer removido do projeto.** Documentos `docs/arquitetura-cofre-v2.md` §9.7, `docs/perifericos-v2.md` §2 e `docs/mapa-mental-defesa-v2.md` têm a história completa. Este spec mantém a especificação original do buzzer apenas como referência histórica do design original.

## 1. Motivação e contexto

O firmware atual está em C++ com framework Arduino e quatro bibliotecas do ecossistema Arduino (`Keypad`, `LiquidCrystal_I2C`, `ESP32Servo`, `ArduinoJson`), rodando em ESP32 DevKit V1. As restrições oficiais da R2 e R3 invalidam essa stack:

- **R2:** placa obrigatória ESP32-C3 Super Mini ou ESP32-C3-DevKitM-1 (RISC-V); linguagem C estrita; sem IDE/bibliotecas Arduino.
- **R3 (reiteração):** bibliotecas Arduino proibidas explicitamente (cita `Keypad.h`, `LiquidCrystal_I2C.h`, `DHT.h`); keypad deve ser implementado via varredura manual de GPIOs; PWM via `driver/ledc.h`; timing via `esp_timer.h` ou `driver/gptimer.h`.

A solução é **reescrita completa do firmware em C puro sobre ESP-IDF**, preservando 100% das funcionalidades observáveis (senha, janela autorizada de 8 s, bloqueio de 20 s após 3 erros, alerta de luz baixa, envio HTTP de eventos para backend Node).

## 2. Decisões de arquitetura aprovadas

### 2.1 Cortes do hardware atual (carregados da brainstorming anterior)

O ESP32-C3 expõe apenas 15 GPIOs (0–10, 18–21). Reservando GPIO 21 para `UART0_TX` (console), restam 14 pinos de aplicação. O projeto original consome 16, então:

- **Remover slide-switch (sensor de porta)**: libera 1 pino e elimina ISR + semáforo + task watcher associados. O LDR continua sendo sinal de intrusão.
- **Keypad 4×4 → 4×3**: libera 1 pino. Mantém dígitos 0–9, `*` (limpar), `#` (submeter). Perde teclas A/B/C/D, incluindo `C` (que era backspace).
- **UART0 TX-only**: libera GPIO 20 (era `U0RXD`) para uso de aplicação.

### 2.2 Pin map definitivo

| GPIO | Função | Driver ESP-IDF |
|---|---|---|
| 0 | `LIGHT_SENSOR_PIN` (LDR) | `driver/adc.h` (ADC1_CH0, oneshot, atenuação 12 dB) |
| 1 | `KEYPAD_ROW_1` | `driver/gpio.h` (output) |
| 2 | `KEYPAD_ROW_2` | `driver/gpio.h` (output) |
| 3 | `KEYPAD_ROW_3` | `driver/gpio.h` (output) |
| 4 | `KEYPAD_ROW_4` | `driver/gpio.h` (output) |
| 5 | `KEYPAD_COL_1` | `driver/gpio.h` (input, pull-up interno) |
| 6 | `KEYPAD_COL_2` | `driver/gpio.h` (input, pull-up interno) |
| 7 | `KEYPAD_COL_3` | `driver/gpio.h` (input, pull-up interno) |
| 8 | `I2C_SDA` (LCD) | `driver/i2c_master.h` |
| 9 | `I2C_SCL` (LCD) | `driver/i2c_master.h` |
| 10 | `SERVO_PIN` | `driver/ledc.h` timer 0 @ 50 Hz |
| 18 | `GREEN_LED_PIN` | `driver/gpio.h` (output) — USB-Serial-JTAG desabilitado |
| 19 | `RED_LED_PIN` | `driver/gpio.h` (output) |
| 20 | `BUZZER_PIN` | `driver/ledc.h` timer 1 @ freq variável |
| 21 | UART0 TX (console) | `esp_log.h` / `printf` |

### 2.3 Framework e linguagem

- `platformio.ini`: `framework = espidf`, `board = esp32-c3-devkitm-1`
- Apenas C99/C11 (nenhum `.cpp`)
- Sem `Arduino.h`, sem `String`, sem `setup()/loop()`
- Entry point: `void app_main(void)` em `src/main.c`

## 3. Estrutura de arquivos

```
src/
├── main.c                    # app_main() — pipeline de init
├── config.h                  # constantes (pinos, timing, senha)
├── hardware/
│   ├── hardware.h            # API pública agregada
│   ├── lcd_hd44780.c         # driver LCD 16x2 via PCF8574 (do zero, ~180L)
│   ├── keypad.c              # varredura manual 4×3 (~80L)
│   └── periph.c              # LEDs, servo (LEDC), buzzer (LEDC), LDR (ADC)
├── network/
│   ├── network.h
│   ├── wifi_manager.c        # esp_wifi state machine + reconexão automática
│   └── event_sender.c        # esp_http_client + JSON via snprintf
├── core/
│   ├── safe_controller.h
│   └── safe_controller.c     # máquina de estados em C (mesma lógica do atual)
└── tasks/
    ├── tasks.h
    └── tasks.c               # filas FreeRTOS + xTaskCreate das 5 tasks
```

Outros arquivos no projeto:
- `platformio.ini` — env `cofre-c3`
- `sdkconfig.defaults` — overrides do menuconfig
- `wokwi.toml` — path do binário em `.pio/build/cofre-c3/firmware.bin`
- `diagram.json` — circuito Wokwi com `wokwi-esp32-c3-devkitm-1`

## 4. Drivers de periféricos — especificações detalhadas

### 4.1 LCD HD44780 via PCF8574 — `hardware/lcd_hd44780.c`

**Inicialização I2C:**
```c
i2c_master_bus_config_t bus_cfg = {
    .clk_source = I2C_CLK_SRC_DEFAULT,
    .i2c_port   = I2C_NUM_0,
    .scl_io_num = I2C_SCL_PIN,    // 9
    .sda_io_num = I2C_SDA_PIN,    // 8
    .glitch_ignore_cnt = 7,
    .flags.enable_internal_pullup = true,
};
i2c_master_bus_handle_t bus;
i2c_new_master_bus(&bus_cfg, &bus);

i2c_device_config_t dev_cfg = {
    .scl_speed_hz = 100000,        // 100 kHz padrão HD44780
    .device_address = 0x27,        // endereço típico do PCF8574 backpack
};
i2c_master_dev_handle_t dev;
i2c_master_bus_add_device(bus, &dev_cfg, &dev);
```

**Sequência de init 4-bit do HD44780** (rígida quanto a timing):
1. `esp_rom_delay_us(50000)` — aguarda 50 ms para LCD estabilizar pós-power
2. Envia 0x30 três vezes com delays 4.1 ms / 100 µs / 100 µs
3. Envia 0x20 (switch to 4-bit mode)
4. Function set (0x28: 4-bit, 2 lines, 5x8 font)
5. Display ON (0x0C)
6. Clear (0x01) + `esp_rom_delay_us(2000)`
7. Entry mode (0x06)

**Envio de byte:** cada byte vira 2 nibbles. Cada nibble vira uma palavra de 8 bits para o PCF8574:
- Bits 7-4: nibble de dados
- Bit 3: backlight (sempre HIGH em uso normal)
- Bit 2: EN (Enable — pulsado 1→0)
- Bit 1: R/W (sempre LOW — só escrita)
- Bit 0: RS (HIGH = data, LOW = command)

Cada envio I2C escreve 3 bytes consecutivos: dado+EN=HIGH, dado+EN=LOW (pulso de borda de descida), aguardar 50 µs.

**API pública:**
```c
void lcd_init(void);
void lcd_clear(void);
void lcd_set_cursor(uint8_t row, uint8_t col);
void lcd_print(const char *str);
void lcd_show_locked_screen(void);
void lcd_show_password_mask(size_t typed_length);
```

**Justificativa técnica:** timing rígido do HD44780 exige delays microsegundo-precisos (`esp_rom_delay_us`), não `vTaskDelay` (que tem resolução de ms). O endereço 0x27 é convenção do PCF8574 com pinos de endereço todos em GND (placa backpack genérica usada no Wokwi).

### 4.2 Keypad 4×3 — `hardware/keypad.c`

**Init:**
- 4 rows: `gpio_set_direction(ROW_N, GPIO_MODE_OUTPUT)`, nível inicial HIGH
- 3 cols: `gpio_set_direction(COL_N, GPIO_MODE_INPUT)` + `gpio_set_pull_mode(COL_N, GPIO_PULLUP_ONLY)`

**Algoritmo de scan:**
```c
char keypad_scan(void) {
    static const char layout[4][3] = {
        {'1','2','3'},
        {'4','5','6'},
        {'7','8','9'},
        {'*','0','#'}
    };
    for (int r = 0; r < 4; r++) {
        gpio_set_level(row_pins[r], 0);            // ativa esta row (LOW)
        esp_rom_delay_us(5);                        // settling time
        for (int c = 0; c < 3; c++) {
            if (gpio_get_level(col_pins[c]) == 0) { // col LOW = pressionado
                gpio_set_level(row_pins[r], 1);
                return layout[r][c];
            }
        }
        gpio_set_level(row_pins[r], 1);            // desativa
    }
    return 0;
}
```

**Debounce:** mantido na task (`task_keypad_poller`) — ignora retornos consecutivos da mesma tecla com intervalo < 50 ms.

**Justificativa técnica:** varredura matricial é a topologia clássica para keypad — para N rows e M cols, lê NM teclas com apenas N+M pinos. O settling de 5 µs (`esp_rom_delay_us`) garante que a corrente estabilize após mudar o nível da row antes de ler as cols (capacitância parasita do PCB).

### 4.3 Servo via LEDC — `hardware/periph.c`

```c
ledc_timer_config_t servo_timer = {
    .speed_mode      = LEDC_LOW_SPEED_MODE,
    .timer_num       = LEDC_TIMER_0,
    .duty_resolution = LEDC_TIMER_13_BIT,    // 8192 níveis
    .freq_hz         = 50,                    // 50 Hz padrão SG90/MG90
    .clk_cfg         = LEDC_AUTO_CLK,
};
ledc_timer_config(&servo_timer);

ledc_channel_config_t servo_ch = {
    .gpio_num   = SERVO_PIN,                  // 10
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .channel    = LEDC_CHANNEL_0,
    .timer_sel  = LEDC_TIMER_0,
    .duty       = 0,
    .hpoint     = 0,
};
ledc_channel_config(&servo_ch);
```

**Cálculo de duty cycle:**
- Período total = 20 ms (50 Hz). Resolução 13-bit → 8192 contagens em 20 ms.
- Pulso 1.0 ms (0°) → duty = `8192 * (1.0/20.0)` = 410
- Pulso 1.5 ms (90°) → duty = 614
- `servo_lock()` chama `ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 410)` + `ledc_update_duty(...)`
- `servo_unlock()` usa 614

**Justificativa técnica:** servos hobby usam PWM 50 Hz com pulso de 1-2 ms codificando o ângulo. Resolução 13-bit dá precisão sub-grau (8192/180 ≈ 46 níveis por grau), bem além da precisão mecânica do SG90 (~1°). LEDC é o periférico oficial para PWM no ESP32-C3 (R3 cita explicitamente).

### 4.4 Buzzer via LEDC — `hardware/periph.c`

Usa timer LEDC separado (timer 1) com frequência variável.

```c
static void buzzer_tone(int freq_hz, int duration_ms) {
    ledc_timer_config_t t = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .timer_num       = LEDC_TIMER_1,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .freq_hz         = freq_hz,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&t);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 128);  // 50% (onda quadrada)
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
    vTaskDelay(pdMS_TO_TICKS(duration_ms));
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
}
```

Sequências (`buzzer_key`, `buzzer_success`, `buzzer_error`, `buzzer_blocked`, `buzzer_intrusion`) chamam `buzzer_tone` com freq/duração específicas, intercaladas com `vTaskDelay` para gaps.

**Justificativa técnica:** R3 manda usar `driver/ledc.h` para PWM — vale tanto para servo quanto buzzer. Timer separado do servo (LEDC_TIMER_1) para mudar a frequência do buzzer sem alterar os 50 Hz do servo. Duty 50% gera onda quadrada audível (ideal para buzzer passivo).

### 4.5 LDR via ADC — `hardware/periph.c`

```c
adc_oneshot_unit_init_cfg_t init = { .unit_id = ADC_UNIT_1 };
adc_oneshot_new_unit(&init, &adc1);

adc_oneshot_chan_cfg_t cfg = {
    .bitwidth = ADC_BITWIDTH_12,      // 0-4095
    .atten    = ADC_ATTEN_DB_12,      // mede até ~3.3 V
};
adc_oneshot_config_channel(adc1, ADC_CHANNEL_0, &cfg);
```

**Leitura:**
```c
int light_sensor_read_brightness(void) {
    int raw;
    adc_oneshot_read(adc1, ADC_CHANNEL_0, &raw);
    return 4095 - raw;     // wokwi photoresistor: AO baixo = lux alto, inverte
}
```

**Taxa de amostragem:** task `light_monitor` a 2 Hz (500 ms). Suficiente para detectar tentativa de obstrução com latência aceitável; baixo custo de ciclos.

**Justificativa técnica:** atenuação 12 dB (`ADC_ATTEN_DB_12`) cobre 0–3.3 V que é a faixa do divisor de tensão do LDR contra a referência de 3.3 V do C3. 12 bits dão 4096 níveis — overkill para um sinal de luz, mas é o padrão do periférico. A inversão `4095 - raw` é por causa da topologia do módulo `wokwi-photoresistor-sensor` (AO inversamente proporcional a lux); facilita a lógica upstream usar "brilho" diretamente (alto = claro).

### 4.6 LEDs — `hardware/periph.c`

Mais simples: cada LED é um `gpio_set_direction(PIN, GPIO_MODE_OUTPUT)`. As funções `led_green(bool)`, `led_red(bool)`, `led_green_pulse(uint32_t)`, `led_red_blink(uint8_t, uint32_t, uint32_t)` etc. são equivalentes diretas das atuais usando `gpio_set_level` + `vTaskDelay`.

## 5. Wi-Fi + envio HTTP de eventos

### 5.1 `network/wifi_manager.c`

**Pipeline de init (chamado uma vez do `app_main`):**
1. `nvs_flash_init()` — pré-requisito do esp_wifi
2. `esp_netif_init()`
3. `esp_event_loop_create_default()`
4. `esp_netif_create_default_wifi_sta()`
5. `esp_wifi_init(&cfg)` (cfg default)
6. Registra handlers: `WIFI_EVENT` → `wifi_event_handler`, `IP_EVENT_STA_GOT_IP` → `ip_event_handler`
7. `esp_wifi_set_mode(WIFI_MODE_STA)` + `esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg)` (SSID/PASS de `config.h`)
8. `esp_wifi_start()`

**Reconexão:**
- Handler de `WIFI_EVENT_STA_DISCONNECTED` chama `esp_wifi_connect()` imediatamente
- Variável `static bool s_connected` atualizada por handlers de `STA_GOT_IP` (true) e `STA_DISCONNECTED` (false)

**API:**
```c
void wifi_manager_init(void);
bool wifi_is_connected(void);
```

### 5.2 `network/event_sender.c`

**Estruturas:**
```c
typedef struct {
    char     event_type[32];
    int      attempts;
    uint64_t uptime_ms;
} outbound_event_t;

static QueueHandle_t s_outbound_queue;   // depth 8
```

**API:**
```c
void event_sender_init(void);                              // cria queue + spawn task
bool event_sender_enqueue(const char *type, int attempts); // não bloqueia
```

**Task `event_sender_task`:**
1. Bloqueia em `xQueueReceive(s_outbound_queue, &ev, portMAX_DELAY)`
2. Se `!wifi_is_connected()`, loga e descarta
3. Monta JSON com `snprintf`:
   ```c
   char body[256];
   snprintf(body, sizeof(body),
       "{\"eventType\":\"%s\",\"deviceId\":\"%s\","
       "\"attempts\":%d,\"uptimeMs\":%llu}",
       ev.event_type, DEVICE_ID, ev.attempts, ev.uptime_ms);
   ```
4. Configura `esp_http_client_config_t`:
   ```c
   esp_http_client_config_t cfg = {
       .url             = BACKEND_URL,    // "http://host.wokwi.internal:3000/event"
       .method          = HTTP_METHOD_POST,
       .timeout_ms      = 3000,
       .disable_auto_redirect = true,
   };
   ```
5. `esp_http_client_init(&cfg)` + `set_header("Content-Type", "application/json")` + `set_header("Authorization", "Bearer <token>")` + `set_post_field(body, strlen(body))`
6. `esp_http_client_perform(client)` + `get_status_code(client)` + log + `cleanup(client)`

**Decisão de não usar cJSON:** payload é pequeno e fixo (4 campos). `snprintf` mostra manipulação de strings em C que a R3 valoriza, sem adicionar dependência.

## 6. Máquina de estados — `core/safe_controller.c`

Lógica **idêntica** ao código atual, reescrita em C99:

- 5 flags de estado (`s_is_locked`, `s_is_blocked`, `s_is_authorized_window`, `s_intrusion_already_reported`) + contador `s_failed_attempts` + buffer `s_typed_password[PASSWORD_MAX_LENGTH+1]`
- Dois `esp_timer_handle_t` one-shot: `s_authorized_window_timer` (OPEN_TIME_MS = 8000) e `s_blocked_period_timer` (BLOCK_TIME_MS = 20000)
- Callback de cada timer enfileira evento (`EVT_AUTHORIZED_WINDOW_EXPIRED` ou `EVT_BLOCKED_PERIOD_ENDED`) na safe_event_queue — garante que toda mutação de estado fica na controller task (sem race)
- Comparação constant-time de senha (preserva mitigação de timing attack)
- `secure_zero` para limpar buffer após validação

**Handlers públicos:**
```c
void safe_controller_init(void);
void safe_handle_key_pressed(char key);
void safe_handle_ambient_light_dropped(int raw_level);
void safe_handle_authorized_window_expired(void);
void safe_handle_blocked_period_ended(void);
```

Eventos de saída para rede via `event_sender_enqueue("SAFE_OPENED" | "TOO_MANY_ATTEMPTS" | "LIGHT_DROP_INTRUSION", attempts)`.

## 7. Orquestração FreeRTOS — `tasks/tasks.c`

**Fila central de eventos:**
```c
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

static QueueHandle_t s_safe_event_queue;   // 16 slots
```

**5 tasks (C3 é single-core, sem `xTaskCreatePinnedToCore`):**

| Task | Trigger | Stack | Prio | Função |
|---|---|---|---|---|
| `task_keypad_poller` | `vTaskDelay(20 ms)` loop | 2048 B | 2 | varre matriz; enfileira `EVT_KEY_PRESSED` se tecla |
| `task_light_monitor` | `vTaskDelay(500 ms)` loop | 2048 B | 1 | lê ADC; edge-trigger CLARO→ESCURO enfileira `EVT_AMBIENT_LIGHT_DROPPED` |
| `task_safe_controller` | bloqueia em `xQueueReceive(s_safe_event_queue)` | 4096 B | 3 (alta) | despacha cada evento para handler do `safe_controller` |
| `task_event_sender` | bloqueia em queue HTTP | 8192 B | 1 | envia eventos via HTTP POST |
| `task_wifi_supervisor` | `vTaskDelay(30 s)` loop | 4096 B | 1 | checa Wi-Fi, dispara reconexão se necessário |

**Bootstrap em `tasks_init()`:**
```c
s_safe_event_queue = xQueueCreate(16, sizeof(safe_event_t));
xTaskCreate(task_keypad_poller,    "keypad",    2048, NULL, 2, NULL);
xTaskCreate(task_light_monitor,    "lightMon",  2048, NULL, 1, NULL);
xTaskCreate(task_safe_controller,  "safeCtrl",  4096, NULL, 3, NULL);
xTaskCreate(task_event_sender,     "evtSender", 8192, NULL, 1, NULL);
xTaskCreate(task_wifi_supervisor,  "wifiSup",   4096, NULL, 1, NULL);
```

## 8. `main.c` e sequência de boot

```c
void app_main(void) {
    ESP_LOGI("MAIN", "=== COFRE INTELIGENTE C3 ===");
    hardware_init();            // GPIOs, I2C, LCD, LEDC, ADC
    wifi_manager_init();        // NVS + esp_netif + esp_wifi
    event_sender_init();        // queue HTTP + task worker
    safe_controller_init();     // esp_timers + estado inicial (travado)
    tasks_init();               // spawn das 5 tasks
    // app_main retorna; scheduler continua rodando as tasks
}
```

## 9. `sdkconfig.defaults`

Overrides essenciais (vão em `sdkconfig.defaults` na raiz do projeto):

```
CONFIG_ESP_CONSOLE_UART_DEFAULT=y
CONFIG_ESP_CONSOLE_SECONDARY_NONE=y
CONFIG_FREERTOS_HZ=1000
CONFIG_ESP_TASK_WDT_INIT=y
CONFIG_LWIP_LOCAL_HOSTNAME="cofre-c3"
CONFIG_COMPILER_WARN_WRITE_STRINGS=y
CONFIG_COMPILER_OPTIMIZATION_DEFAULT=y
```

Justificativas:
- `ESP_CONSOLE_UART_DEFAULT=y` envia logs para UART0 TX (GPIO 21), capturado pelo Wokwi serial monitor
- `ESP_CONSOLE_SECONDARY_NONE=y` desabilita o segundo canal de console (USB-Serial-JTAG por padrão), liberando GPIO 18/19 para LEDs
- `FREERTOS_HZ=1000` dá resolução de 1 ms ao `vTaskDelay`/`pdMS_TO_TICKS`
- `LOCAL_HOSTNAME` facilita identificação na rede

## 10. Plano de testes (R2)

### 10.1 Testes de driver (bring-up)

Cada driver testado isoladamente antes de integrar:

| Driver | Procedimento | Aceite |
|---|---|---|
| LEDs | Toggle 1 Hz | Piscam visivelmente, ambos |
| LCD | `lcd_print` linha 0 e linha 1 | Texto exato, sem lixo (init OK) |
| Keypad | Log da tecla a cada `keypad_scan` | 12 teclas mapeiam para `1-9, *, 0, #` |
| Servo | `servo_lock()` ↔ `servo_unlock()` 1 Hz | Braço alterna 0°↔90°, sem tremor |
| Buzzer | Duas tones 1 kHz e 2 kHz | Duas freqs distintas audíveis |
| LDR | Log raw + brightness 1 Hz | Slider Wokwi escuro → ~0; claro → ~4095 |

### 10.2 Testes funcionais da máquina de estados

| Cenário | Sequência | Aceite |
|---|---|---|
| Senha correta | `1234#` | Servo 0→90°, LED verde, LCD `ACESSO LIBERADO`, evento HTTP `SAFE_OPENED` 200 |
| Auto-lock 8 s | aguardar após destrancar | Servo volta 0°, LCD `COFRE TRAVADO`, duração real 7950-8050 ms |
| Travamento manual | `*` durante janela autorizada | Servo trava, timer cancela |
| Erro 1× / 2× | `9999#` | LED vermelho pisca 3×, buzzer "error", contador incrementa |
| Bloqueio 3× | errar 3 vezes | LCD `BLOQUEADO!`, LED vermelho sólido, evento `TOO_MANY_ATTEMPTS` |
| Saída bloqueio 20 s | aguardar | Limpa em 19950-20050 ms |
| Tecla bloqueado | qualquer tecla durante bloqueio | Ignorada, log `Tecla ignorada` |
| Buffer overflow | digitar 20 dígitos sem `#` | Para de aceitar no 5º (PASSWORD soft limit) |

### 10.3 Sensores e edge cases

| Cenário | Procedimento | Aceite |
|---|---|---|
| Intrusão por luz | destrancar, depois cobrir LDR | Alerta + evento `LIGHT_DROP_INTRUSION` |
| LDR já escuro no destranque | escuro antes da senha | Dispara `LIGHT_DROP_INTRUSION` em vez de `SAFE_OPENED` (deduplica) |
| Edge-trigger | escuro contínuo | 1 evento na borda; sem inundação da fila |
| Wi-Fi cai | desconectar host Wokwi | Eventos descartados com log; sistema offline funcional |
| Backend offline | `docker-compose down backend` | `esp_http_client_perform` erro; sistema continua |

### 10.4 Robustez de entrada (R2 cita expressamente)

| Cenário | Aceite |
|---|---|
| Duas teclas simultâneas | Scan detecta no máximo 1 por ciclo |
| `*#**####*` aleatório | `#` com buffer vazio é ignorado; sem crash |
| `#` sem dígitos | Ignorado silenciosamente |
| Tecla durante `VALIDANDO...` | Enfileira; processa após retorno |

### 10.5 Critérios globais de "feito" (R3)

- ✅ `pio run -e cofre-c3` compila com `-Wall` sem warnings
- ✅ Binário < 1.5 MB
- ✅ `grep -r "Arduino.h\|Keypad.h\|LiquidCrystal_I2C\|HTTPClient\|ESP32Servo\|ArduinoJson" src/` retorna vazio
- ✅ `find src/ -name "*.cpp"` retorna vazio
- ✅ `grep -rn "String\|setup()\|loop()\|pinMode\|digitalWrite\|analogRead\|delayMicroseconds" src/` retorna vazio
- ✅ Todos cenários 10.1–10.4 passam no Wokwi
- ✅ Backend recebe POSTs (visível em `docker-compose logs backend`)

## 11. Riscos e pontos de atenção

- **Strap pins (GPIO 2, 8, 9):** GPIO 2 é amostrado no boot, mas keypad só começa scan depois de `app_main`. GPIO 8/9 (I2C) ficam HIGH naturalmente pelos pull-ups internos do `i2c_master` — OK no boot.
- **UART0 RX vs buzzer no GPIO 20:** ESP-IDF inicializa UART0 com TX=21 e RX=20 por default. O periférico LEDC roteia pelo GPIO Matrix — ao chamar `ledc_channel_config()` com `gpio_num=20`, o LEDC sobrescreve o mux daquele pino, "tomando" o controle do UART RX. Como o firmware nunca chama `Serial.read`/`fread(stdin)`, perder a função RX não tem efeito. Para ser explícito no init, podemos chamar `gpio_reset_pin(GPIO_NUM_20)` antes da configuração LEDC.
- **LEDC timer compartilhado:** servo (timer 0) e buzzer (timer 1) usam timers separados — mudar freq do buzzer não afeta os 50 Hz do servo.
- **Wokwi e USB-CDC:** com `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=n`, console vai por UART0 — capturado pelo Wokwi monitor via TX0/RX0 pin.
- **Memória heap:** Wi-Fi consome ~50 KB de heap em runtime. C3 tem 400 KB de SRAM, então sobra muito. Tasks somam 20 KB de stack — folgado.
- **NVS na primeira inicialização:** se a partition NVS estiver corrompida, `nvs_flash_init` pode retornar erro. Tratamento: `if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }`.
- **Defesa acadêmica:** atende a todas as restrições R2 e R3 explicitamente — ESP32-C3 RISC-V, C estrita, sem ecossistema Arduino, keypad por varredura manual, PWM via LEDC, timing via `esp_timer`.

## 12. Resumo do que muda vs estado atual

| Item | Atual | Reescrita |
|---|---|---|
| Linguagem | C++ | C99 |
| Framework | Arduino | ESP-IDF |
| Placa | ESP32 DevKit V1 | ESP32-C3-DevKitM-1 |
| Cores | Dual (Xtensa LX6) | Single (RISC-V) |
| Keypad | Lib `chris--a/Keypad` | Varredura manual em `keypad.c` |
| LCD | Lib `LiquidCrystal_I2C` | Driver próprio em `lcd_hd44780.c` |
| Servo | Lib `ESP32Servo` | `driver/ledc.h` em `periph.c` |
| Buzzer | bit-banging com `delayMicroseconds` | `driver/ledc.h` timer 1 |
| Wi-Fi | `WiFi.h` (Arduino) | `esp_wifi.h` (ESP-IDF) |
| HTTP | `HTTPClient.h` (Arduino) | `esp_http_client.h` |
| JSON | `ArduinoJson` | `snprintf` direto |
| ADC | `analogRead` (Arduino) | `driver/adc.h` (oneshot) |
| GPIO | `pinMode`/`digitalWrite` | `gpio_set_direction`/`gpio_set_level` |
| Timers | `esp_timer` (já correto) | Mantém |
| FreeRTOS | (já correto) | Mantém |
| Slide-switch (porta) | Presente | **Removido** (pin shortage) |
| Keypad colunas | 4 (A/B/C/D inclusas) | **3** (sem A/B/C/D) |

Funcionalidade observável: 100% preservada.
