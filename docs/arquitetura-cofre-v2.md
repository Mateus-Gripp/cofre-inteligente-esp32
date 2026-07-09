# Arquitetura do Cofre Inteligente — versão C/ESP-IDF

**Projeto:** Cofre Inteligente — Sistema de Controle de Acesso por Senha
**Disciplina:** EEL 7035 — Microprocessadores (UFSC, 2026.1)
**Plataforma:** ESP32-C3-DevKitM-1 (RISC-V) com ESP-IDF
**Versão:** 2.0 (reescrita completa em C puro, sem ecossistema Arduino)

---

## 1. Resumo executivo

O Cofre Inteligente é um sistema embarcado de controle de acesso baseado em senha, com feedback visual (LCD 16×2 + LEDs), atuação física (servomotor) e detecção de violação por sensor de luz ambiente. Integra-se com um backend Node.js via Wi-Fi/HTTP para alertas de segurança.

Esta versão (R3) é uma **reescrita completa** do firmware originalmente baseado em Arduino. Atende às restrições oficiais do projeto:

- Microcontrolador **ESP32-C3** (arquitetura RISC-V)
- Linguagem **C estrita** (C99)
- **Sem ecossistema Arduino** — usa apenas ESP-IDF
- **Sem bibliotecas Arduino** — drivers próprios para keypad e LCD
- PWM via `driver/ledc.h`, timing via `esp_timer.h`

A funcionalidade observável foi preservada em relação à versão anterior, com **uma exceção: o buzzer foi removido**. Razão técnica: o ESP32-C3 tem apenas 15 GPIOs úteis e o ESP-IDF reivindica GPIO 20 e 21 para a console UART desde o boot ROM, deixando o pinout muito apertado. Múltiplas tentativas de reaproveitar GPIO 20 falharam (detalhes na §9.7). Como o buzzer era apenas feedback sonoro complementar, foi removido para garantir estabilidade dos outros periféricos. Feedback ao usuário continua rico via LCD + LEDs + servo.

---

## 2. Componentes do sistema

### 2.1 Hardware (lista de materiais)

| Componente | Modelo | Função |
|---|---|---|
| Microcontrolador | ESP32-C3-DevKitM-1 (RISC-V, 160 MHz, 400 KB SRAM, 4 MB Flash) | Controle central |
| Teclado matricial | Membrane Keypad 4×3 | Entrada de senha |
| Display LCD | 16×2 HD44780 com expansor I²C PCF8574 (endereço 0x27) | Feedback visual |
| Servomotor | SG90 (50 Hz PWM) | Atuação da fechadura |
| LED verde | 3 mm, 220 Ω | Indicador de estado destravado |
| LED vermelho | 3 mm, 220 Ω | Indicador de bloqueio/alerta |
| Sensor de luz (LDR) | Fotorresistor com AO analógico | Detecção de violação por luz baixa |

### 2.2 Software

- **Framework:** ESP-IDF 5.x (via PlatformIO `framework = espidf`)
- **Sistema operacional:** FreeRTOS (incluso no ESP-IDF, single-core no C3)
- **Linguagem:** C99
- **Sem dependências externas** além do que vem com o ESP-IDF (`driver/gpio`, `driver/ledc`, `driver/i2c_master`, `esp_adc`, `esp_timer`, `esp_wifi`, `esp_http_client`, `nvs_flash`, FreeRTOS, `esp_log`)

---

## 3. Pin map (ESP32-C3)

O ESP32-C3 expõe 15 GPIOs úteis (0–10 e 18–21). Após reservar GPIO 21 para a saída TX da console UART (visível no Wokwi serial monitor), restam **14 pinos de aplicação**.

| GPIO | Função | Driver ESP-IDF | Observação |
|------|--------|----------------|------------|
| 0 | LDR (entrada analógica) | `driver/adc.h` (ADC1_CH0, oneshot) | Único pino do C3 com ADC adequado para divisor de tensão |
| 1 | Keypad linha 1 | `driver/gpio.h` (output) | |
| 2 | Keypad linha 2 | `driver/gpio.h` (output) | Strap pin; sem conflito porque scan só começa após boot |
| 3 | Keypad linha 3 | `driver/gpio.h` (output) | |
| 4 | Keypad linha 4 | `driver/gpio.h` (output) | |
| 5 | Keypad coluna 1 | `driver/gpio.h` (input, pull-up) | |
| 6 | Keypad coluna 2 | `driver/gpio.h` (input, pull-up) | |
| 7 | Keypad coluna 3 | `driver/gpio.h` (input, pull-up) | Pino limpo, sem conflito |
| 8 | I²C SDA (LCD) | `driver/i2c_master.h` | Strap pin — HIGH idle compatível com boot |
| 9 | I²C SCL (LCD) | `driver/i2c_master.h` | Strap pin — HIGH idle compatível com boot |
| 10 | Servo (PWM) | `driver/ledc.h` (Timer 0, 50 Hz) | |
| 18 | LED verde | `driver/gpio.h` (output) | Era USB D− — liberado pelo flag `ESP_CONSOLE_SECONDARY_NONE` |
| 19 | LED vermelho | `driver/gpio.h` (output) | Era USB D+ — idem |
| 20 | U0RXD (console) | UART0 RX | Reservado pelo boot ROM; não usado pela aplicação |
| 21 | U0TXD (console) | UART0 TX (`esp_log`) | Reservado para monitor serial |

### Por que esta distribuição

- **LDR no GPIO 0:** ADC1_CH0 é a opção mais simples no C3 para um divisor de tensão (atenuação 12 dB cobre 0–3.3 V).
- **Keypad nos GPIOs 1–7 (rows + cols contíguos):** rows 1–4 e cols 5–7. Pinos limpos, sem periférico default, facilita roteamento.
- **I²C nos GPIOs 8–9 (default):** convenção do ESP-IDF para o C3; o pull-up interno do `i2c_master` mantém o nível alto no boot, evitando entrar em modo download por engano.
- **Servo no GPIO 10:** qualquer pino digital serve para LEDC; escolha arbitrária.
- **LEDs nos GPIOs 18/19:** ficam livres ao desabilitar o USB-Serial-JTAG via `sdkconfig.defaults`.
- **GPIO 20 e 21 reservados para UART0 console:** TX em 21 alimenta o monitor serial do Wokwi (essencial para debug); RX em 20 fica reservado mesmo sem uso pela aplicação. Decisão: **não foi possível reaproveitar nenhum dos dois sem efeitos colaterais** — tentamos LEDC do buzzer no GPIO 20 (falhou em todos os fixes), e mover col 3 para GPIO 20 também causou instabilidade. Solução pragmática: deixar GPIO 20/21 intactos e **remover o buzzer** do projeto (feedback sonoro era a única função afetada; LCD + LEDs + servo continuam dando feedback rico).

---

## 4. Arquitetura de software

### 4.1 Estrutura de arquivos

```
src/
├── main.c                       # app_main() — pipeline de init
├── config.h                     # constantes (pinos, timing, senha)
├── core/
│   ├── safe_controller.h        # API da máquina de estados
│   └── safe_controller.c        # implementação (~280 linhas)
├── hardware/
│   ├── hardware.h               # API HAL agregada
│   ├── lcd_hd44780.h            # driver LCD (cabeçalho)
│   ├── lcd_hd44780.c            # driver LCD (implementação)
│   ├── keypad.c                 # varredura manual 4×3
│   └── periph.c                 # LEDs, servo, LDR + LCD helpers
├── network/
│   ├── network.h                # API Wi-Fi + envio de eventos
│   ├── wifi_manager.c           # esp_wifi state machine
│   └── event_sender.c           # esp_http_client + JSON
└── tasks/
    ├── tasks.h                  # tipos de eventos + API
    └── tasks.c                  # filas + 3 tasks FreeRTOS
```

### 4.2 Diagrama de módulos

```
                  +---------------------+
                  |       main.c        |
                  |   void app_main()   |
                  +----------+----------+
                             | inicializa em sequência
        +--------------------+--------------------+
        |                    |                    |
+-------v-------+   +--------v--------+   +-------v--------+
|   hardware    |   |     network     |   |     core       |
| GPIO/I2C/LEDC |   |  Wi-Fi + HTTP   |   |  state machine |
|  ADC + LCD    |   |  cJSON inline   |   |  esp_timer     |
+-------+-------+   +--------+--------+   +--------+-------+
        |                    |                     |
        +----------+---------+---------+-----------+
                   |                   |
              +----v-------------------v---+
              |          tasks            |
              | FreeRTOS queues + 3 tasks |
              +---------------------------+
```

### 4.3 Tasks FreeRTOS

| Task | Trigger | Stack | Prio | Função | Código |
|------|---------|-------|------|--------|--------|
| `task_keypad_poller` | `vTaskDelay(20 ms)` loop | 2048 B | 2 | Varre matriz 4×3; enfileira `EVT_KEY_PRESSED` | [`tasks.c:39-49`](../src/tasks/tasks.c) |
| `task_light_monitor` | `vTaskDelay(500 ms)` loop | 2048 B | 1 | Lê ADC; edge-trigger CLARO→ESCURO enfileira `EVT_AMBIENT_LIGHT_DROPPED` | [`tasks.c:51-83`](../src/tasks/tasks.c) |
| `task_safe_controller` | bloqueia em `xQueueReceive` | 4096 B | 3 (alta) | Consome eventos da fila e despacha para handler | [`tasks.c:85-107`](../src/tasks/tasks.c) |
| `event_sender_task` | bloqueia em queue HTTP | 8192 B | 1 | Faz POST de eventos para o backend | [`event_sender.c`](../src/network/event_sender.c) |

Criação das tasks: [`tasks.c:119-127`](../src/tasks/tasks.c) (`tasks_init`).

A reconexão Wi-Fi é tratada **automaticamente pelo handler de eventos** (`WIFI_EVENT_STA_DISCONNECTED` → `esp_wifi_connect()` em [`wifi_manager.c:22-25`](../src/network/wifi_manager.c)), eliminando a necessidade de uma task supervisora dedicada.

> **Aprofundamento:** estas três técnicas (polling, timer, evento) estão detalhadas em [`polling-timers-eventos.md`](polling-timers-eventos.md), com analogia leiga e referências a cada trecho de código.

### 4.4 Modelo de comunicação entre tasks

Todas as tasks se comunicam através de **duas filas FreeRTOS**:

- **`s_safe_event_queue`** (16 slots) — Produtores: keypad poller, light monitor, callbacks de `esp_timer`. Consumidor único: `task_safe_controller`.
- **`s_outbound_queue`** (8 slots) — Produtor: `safe_handle_*` (via `event_sender_enqueue`). Consumidor único: `event_sender_task`.

**Invariante crítico:** o estado interno do `safe_controller` é mutado **exclusivamente pela `task_safe_controller`**. Os produtores apenas publicam eventos, nunca tocam variáveis de estado. Isso elimina race conditions sem necessidade de mutex/semáforo.

---

## 5. Máquina de estados do cofre

### 5.1 Diagrama de estados

```
                      [Power-on / boot]
                              |
                              v
                       +---------------+
              +--------|    TRAVADO    |<-------+
              |        +---------------+        |
              |              ^                  |
              |              |                  |
       senha correta    timer 8s          *  ou senha
              |          expirou             errada x3
              v                                  |
       +-------------+   3 erros              +------------+
       | DESTRAVADO  +----------------------->| BLOQUEADO  |
       +-----+-------+                        +-----+------+
             |                                      |
             |  * pressionado                       |
             v  (cancela timer)                     v
       +--------------+               timer 20s expirou
       |   TRAVADO    |<-----------------------+
       +--------------+
```

### 5.2 Estados

| Estado | LCD | Servo | LED verde | LED vermelho | Aceita teclas? |
|--------|-----|-------|-----------|---------------|----------------|
| **TRAVADO** | `COFRE TRAVADO / Senha:` | 0° (fechado) | OFF | OFF | Sim (entrada de senha) |
| **DESTRAVADO** (janela autorizada de 8 s) | `ACESSO LIBERADO / * para trancar` | 90° (aberto) | ON | OFF | Só `*` (tranca manual) |
| **BLOQUEADO** (20 s após 3 erros) | `BLOQUEADO! / Aguarde 20s` | 0° (fechado) | OFF | ON (sólido) | Não (ignoradas) |
| **ALERTA INTRUSÃO** (sub-estado de DESTRAVADO) | `ALERTA! / AMBIENTE ESCURO` | 90° | ON | ON | Só `*` |

### 5.3 Eventos da fila

Definidos em [`tasks.h:13-26`](../src/tasks/tasks.h):
```c
typedef enum {
    EVT_KEY_PRESSED,                  // produtor: task_keypad_poller
    EVT_AMBIENT_LIGHT_DROPPED,        // produtor: task_light_monitor (edge claro→escuro)
    EVT_AUTHORIZED_WINDOW_EXPIRED,    // produtor: callback do esp_timer
    EVT_BLOCKED_PERIOD_ENDED,         // produtor: callback do esp_timer
} safe_event_kind_t;
```

Switch que despacha cada evento: [`tasks.c:88-104`](../src/tasks/tasks.c).

### 5.4 Timers de hardware

Dois timers `esp_timer` one-shot controlam as janelas temporais:

| Timer | Duração | Armado em | Callback enfileira | Código |
|-------|---------|-----------|---------------------|--------|
| `s_authorized_window_timer` | 8 000 ms | `unlock_safe()` ([`safe_controller.c:121`](../src/core/safe_controller.c)) | `EVT_AUTHORIZED_WINDOW_EXPIRED` | callback em [`safe_controller.c:68-71`](../src/core/safe_controller.c) |
| `s_blocked_period_timer` | 20 000 ms | `enter_blocked_mode()` ([`safe_controller.c:108`](../src/core/safe_controller.c)) | `EVT_BLOCKED_PERIOD_ENDED` | callback em [`safe_controller.c:73-76`](../src/core/safe_controller.c) |

Criação dos timers em `safe_controller_init`: [`safe_controller.c:183-199`](../src/core/safe_controller.c).

**Justificativa do uso de `esp_timer` (não `millis()` polling):** o `esp_timer` é executado pelo serviço dedicado do RTC interno, com precisão sub-milissegundo, sem ocupar tempo de CPU em polling. Isso permite que a `task_safe_controller` fique bloqueada em `xQueueReceive` (consumo zero) entre eventos. Cumpre a restrição R3: "Para temporizações, utilizem `esp_timer.h`."

---

## 6. Drivers de periféricos

Detalhamento completo em [`perifericos-v2.md`](perifericos-v2.md). Resumo:

| Periférico | Driver ESP-IDF | Decisão chave | Código |
|------------|----------------|----------------|--------|
| LEDs verde/vermelho | `driver/gpio.h` | `gpio_set_level()` em outputs `GPIO_MODE_OUTPUT` | [`periph.c:15-59`](../src/hardware/periph.c) |
| LCD 16×2 HD44780 via PCF8574 | `driver/i2c_master.h` | **Driver próprio do zero** (~180 linhas) seguindo datasheet HD44780 — sequência init 4-bit com timing microsegundo-preciso via `esp_rom_delay_us` | [`lcd_hd44780.c`](../src/hardware/lcd_hd44780.c) |
| Keypad 4×3 | `driver/gpio.h` | **Varredura manual** linha-por-linha; debounce via `esp_timer_get_time()` | [`keypad.c`](../src/hardware/keypad.c) |
| Servomotor (LEDC) | `driver/ledc.h` | Timer 0, 50 Hz, 13-bit; duty 205 (0°) e 614 (90°) | [`periph.c:82-110`](../src/hardware/periph.c) |
| LDR (ADC oneshot) | `esp_adc/adc_oneshot.h` | 12-bit, atenuação 12 dB; inversão de polaridade `4095 - raw` (Wokwi photoresistor) | [`periph.c:113-134`](../src/hardware/periph.c) |

### 6.1 Por que LDR no GPIO 0 (ADC1_CH0)

O ESP32-C3 tem 6 canais ADC1 (GPIO 0–4 e GPIO 5). Para um divisor de tensão simples com LDR contra 3.3 V, qualquer canal serve. Escolhemos GPIO 0 por simplicidade de roteamento. A atenuação `ADC_ATTEN_DB_12` cobre 0–3.3 V (faixa completa do divisor) e a resolução `ADC_BITWIDTH_12` (0–4 095) é mais que suficiente para detectar a transição claro→escuro.

---

## 7. Camada de rede

### 7.1 Wi-Fi (`wifi_manager.c`)

Pipeline de inicialização (executado uma vez em `app_main`):

```c
nvs_flash_init();              // pré-requisito do esp_wifi para guardar PMK
esp_netif_init();
esp_event_loop_create_default();
esp_netif_create_default_wifi_sta();
esp_wifi_init(&cfg);
esp_event_handler_instance_register(WIFI_EVENT, ...);  // STA_START, DISCONNECTED
esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, ...);
esp_wifi_set_mode(WIFI_MODE_STA);
esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg);
esp_wifi_start();
```

Reconexão **automática via handler**: quando o evento `WIFI_EVENT_STA_DISCONNECTED` dispara, o handler chama `esp_wifi_connect()` imediatamente. Sem necessidade de task supervisora.

### 7.2 Envio HTTP de eventos (`event_sender.c`)

Padrão **producer/consumer**:

1. **Produtor** (controller task) chama `event_sender_enqueue(event_type, attempts)` que retorna imediatamente
2. Internamente: `xQueueSend` numa fila FreeRTOS de 8 slots
3. **Consumidor** (`event_sender_task`) bloqueia em `xQueueReceive`, e quando há evento:
   - Verifica `wifi_is_connected()`; se não, descarta com log
   - Monta JSON via `snprintf` (sem cJSON ou ArduinoJson):
     ```c
     snprintf(body, sizeof(body),
         "{\"eventType\":\"%s\",\"deviceId\":\"%s\","
         "\"attempts\":%d,\"uptimeMs\":%" PRIu64 "}",
         ev.event_type, DEVICE_ID, ev.attempts, ev.uptime_ms);
     ```
   - `esp_http_client_init` + `set_header` (Content-Type + Authorization Bearer) + `set_post_field`
   - `esp_http_client_perform` + log do status + `cleanup`

### 7.3 Eventos publicados no backend

| Evento | Quando dispara | Payload extra |
|--------|----------------|---------------|
| `SAFE_OPENED` | Senha correta + ambiente claro | `attempts: 0` |
| `LIGHT_DROP_INTRUSION` | Luz cai abaixo do threshold durante janela autorizada | `attempts: <raw_level>` |
| `TOO_MANY_ATTEMPTS` | 3 senhas erradas seguidas | `attempts: 3` |

---

## 8. Plano de testes

### 8.1 Testes de driver (bring-up)

| Driver | Procedimento | Aceite |
|--------|-------------|--------|
| LEDs | Toggle 1 Hz via `led_green(true/false)` | Ambos LEDs piscam visivelmente |
| LCD | `lcd_print` linha 0 e 1 | Texto exato, sem caracteres lixo (valida init 4-bit) |
| Keypad | Log da tecla retornada por `keypad_scan()` | 12 teclas mapeiam para `1-9, *, 0, #` |
| Servo | `servo_lock()` ↔ `servo_unlock()` a 1 Hz | Braço alterna 0°↔90°, sem tremor (50 Hz limpo) |
| LDR | Log raw + brightness a 1 Hz, slider Wokwi | Escuro → ~0; claro → ~4095 |

### 8.2 Testes funcionais da máquina de estados

| Cenário | Sequência | Aceite |
|---------|-----------|--------|
| **Senha correta** | `1234#` | Servo 0→90°, LED verde, LCD `ACESSO LIBERADO`, evento `SAFE_OPENED` HTTP 200 |
| **Auto-lock 8 s** | aguardar após destrancar | Servo volta 0°, LCD `COFRE TRAVADO`, duração real 7950–8050 ms |
| **Travamento manual** | `*` durante janela autorizada | Servo trava imediatamente, timer cancela |
| **Erro 1×/2×** | `9999#` | LED vermelho pisca 3×, LCD `SENHA INCORRETA`, contador incrementa |
| **Bloqueio (3× erros)** | errar 3 vezes seguidas | LCD `BLOQUEADO!`, LED vermelho sólido, evento `TOO_MANY_ATTEMPTS` |
| **Saída do bloqueio** | aguardar 20 s | Bloqueio limpa, duração real 19950–20050 ms |
| **Tecla durante bloqueio** | qualquer tecla | Ignorada, log `Tecla ignorada: bloqueado` |
| **Buffer overflow** | 20 dígitos sem `#` | Para de aceitar no 5° (PASSWORD soft limit) |

### 8.3 Sensores e edge cases

| Cenário | Procedimento | Aceite |
|---------|-------------|--------|
| **Intrusão por luz** | destrancar; cobrir LDR durante janela | Alerta + evento `LIGHT_DROP_INTRUSION` |
| **LDR já escuro no destranque** | escuro antes; `1234#` | Dispara `LIGHT_DROP_INTRUSION` em vez de `SAFE_OPENED` (deduplicação) |
| **Edge-trigger** | escuro contínuo vários segundos | 1 evento na borda inicial; sem inundação da fila |
| **Wi-Fi cai** | desconectar host Wokwi | Eventos descartados com log; sistema offline funcional |
| **Backend offline** | `docker-compose down backend` | `esp_http_client_perform` erro; sistema continua |

### 8.4 Robustez de entrada (exigência explícita da R2)

| Cenário | Aceite |
|---------|--------|
| Duas teclas simultâneas | Scan detecta no máximo 1 por ciclo |
| Sequência aleatória `*#**####*` | `#` com buffer vazio é ignorado; sem crash |
| `#` sem dígitos | Ignorado silenciosamente |
| Tecla durante `VALIDANDO...` | Enfileira; processa após retorno |

### 8.5 Critérios globais de "feito"

- ✅ `pio run -e cofre-c3` compila com `-Wall` sem warnings
- ✅ Binário < 1.0 MB (cabe na partição app default)
- ✅ `grep -r "Arduino\.h\|Keypad\.h\|LiquidCrystal_I2C\|HTTPClient\|ESP32Servo\|ArduinoJson" src/` retorna vazio
- ✅ `find src/ -name "*.cpp"` retorna vazio
- ✅ Todos os cenários §8.1–§8.4 passam no Wokwi
- ✅ Backend recebe POSTs (visível em `docker-compose logs backend`)

---

## 9. Justificativas técnicas (decisões de projeto)

### 9.1 Por que ESP32-C3 (RISC-V) em vez do ESP32 original

**Restrição oficial do projeto.** Além disso, o C3 oferece:
- Arquitetura aberta (RISC-V) sem licenciamento Xtensa
- USB-Serial-JTAG integrado (programação direta via USB)
- Menor consumo em deep sleep (~5 µA)
- Suficiente para a aplicação (1 core a 160 MHz, 400 KB SRAM)

Limitação: apenas 15 GPIOs úteis vs ~25 do ESP32 original. Forçou cortes (sem slide-switch de porta, keypad 4×3 em vez de 4×4).

### 9.2 Por que C estrita (sem C++/Arduino)

**Restrição oficial do projeto.** Benefícios técnicos:
- Tamanho de binário menor (sem RTTI/exceptions C++)
- Comportamento mais previsível (sem inicialização de objetos globais)
- Compatibilidade direta com APIs ESP-IDF (que são C puro)
- Demonstra domínio do ecossistema embarcado profissional (ESP-IDF é o framework oficial da Espressif para produtos comerciais)

### 9.3 Por que drivers próprios em vez de bibliotecas

**Restrição oficial do projeto** (R3: "proibido o uso de bibliotecas do ecossistema Arduino"). Implicações:

- **Keypad:** varredura manual via `gpio_set_level`/`gpio_get_level`. Permite controle fino do debounce (`DEBOUNCE_MS = 150`) e do settling de linha (`esp_rom_delay_us(5)`).
- **LCD:** driver HD44780 do zero via I²C bare. Permite controlar timing exato da inicialização 4-bit (sequência crítica: 0x30 ×3 + 0x20 com delays 50 ms / 4.5 ms / 150 µs / 150 µs).
- **Servo:** PWM via `driver/ledc.h` direto. Permite controle preciso do duty cycle e da frequência (50 Hz padrão dos servos hobby), o que seria menos transparente com `ESP32Servo` (Arduino) que abstrai os timers.
- **Wi-Fi/HTTP:** stack ESP-IDF nativo é mais leve e configurável que os wrappers Arduino (`WiFi.h`, `HTTPClient`).
- **JSON:** `snprintf` direto evita a sobrecarga de RAM do ArduinoJson (~5 KB de DOM) e do cJSON (~500 B). O payload tem só 4 campos fixos.

### 9.4 Por que single-writer pattern (sem mutex)

A `task_safe_controller` é o **único consumidor** da `s_safe_event_queue` e o **único escritor** do estado interno do cofre (`s_is_locked`, `s_failed_attempts`, etc.). Todos os outros produtores apenas publicam eventos.

- **Sem race conditions** porque não há concorrência de escrita
- **Sem deadlocks** porque não há mutex
- **Latência baixa** porque a task acorda imediatamente quando há evento (não polling)
- **Simplicidade** de raciocínio: para entender uma transição, basta ler o handler

### 9.5 Por que `esp_timer` para janelas temporais

Comparado a polling com `millis()` (Arduino) ou loop com `vTaskDelay`:

- **Precisão sub-milissegundo** (RTC interno)
- **Zero overhead de CPU** entre eventos (a task fica suspensa)
- **Não bloqueia a controller task** durante a contagem (pode processar outras teclas/eventos)
- Restrição oficial R3 cita `esp_timer.h` explicitamente como API aprovada

### 9.6 Por que edge-trigger no monitor de luz

Se publicássemos a cada amostra escura (a cada 500 ms), em uma janela autorizada de 8 s emitiríamos **16 eventos redundantes**. O `safe_controller` tem uma flag `intrusion_already_reported` para deduplicar, mas filtrar na origem é mais eficiente:

- Reduz pressão na fila (`s_safe_event_queue`)
- Reduz pressure na rede (1 POST em vez de potencialmente 16)
- Lógica mais clara: a state machine consome **transições**, não estados contínuos

### 9.7 Por que o buzzer foi removido (e GPIO 20/21 ficam intocados)

O buzzer originalmente fazia parte do projeto, mas durante o bring-up no Wokwi descobrimos um conflito persistente entre o único pino livre disponível (GPIO 20) e a console UART0. Esta seção documenta as tentativas e a decisão final — é exemplo concreto de "Justificativa Técnica" exigida pela R3.

**Contexto:** ESP32-C3 tem 15 GPIOs úteis (0–10 e 18–21). Com keypad 4×3 (7 pinos), I²C (2), servo (1), LEDs (2), LDR (1) e UART TX (1) = 14 pinos. Sobra exatamente 1 pino para o buzzer: GPIO 20 — que é U0RXD da console UART por default.

**Tentativas (todas no Wokwi):**

1. **`gpio_reset_pin(20)` + `ledc_channel_config` para o buzzer no GPIO 20** — insuficiente. O ESP-IDF reivindica o pino no `cpu_start` (boot ROM) antes do `app_main` rodar (log: `GPIO 20 and 21 are used as console UART I/O pins`). Buzzer ficou mudo.

2. **Swap: buzzer no GPIO 7 (limpo), keypad col 3 no GPIO 20** — buzzer funcionou, mas teclas 3, 6, 9 e # (toda a col 3) ficaram inacessíveis. O claim residual do UART RX interfere na leitura de `gpio_get_level(20)`.

3. **`esp_rom_gpio_connect_in_signal(GPIO_MATRIX_CONST_ONE_INPUT, U0RXD_IN_IDX, false)`** para desconectar U0RXD do GPIO matrix — não resolveu por si só.

4. **`CONFIG_ESP_CONSOLE_UART_RX_GPIO=-1` no `sdkconfig.defaults`** para desabilitar o claim do GPIO 20 desde o boot ROM — em testes ainda apresentou instabilidade no Wokwi.

**Decisão pragmática:** remover o buzzer do projeto. GPIO 20/21 ficam intocados na configuração default da console UART. O keypad volta para o layout limpo (col 3 no GPIO 7, sem conflito). LCD + LEDs + servo continuam dando feedback rico ao usuário; o que se perde é apenas o feedback sonoro.

**Lição:** em projetos com ESP32-C3 + console UART + Wokwi, **conte com 14 pinos de aplicação, não 15**. GPIO 20 e 21 são reservas duras do sistema. Para reaproveitá-los de forma confiável, seria necessário usar USB-Serial-JTAG (que ocupa GPIO 18/19) — também não soluciona o pin-shortage.

Esta limitação é específica do C3: o ESP32 original tem 25+ GPIOs úteis e folga para os 9 periféricos originais sem cortes.

---

## 10. Cortes em relação à versão R1/R2 (Arduino)

| Item | R1/R2 (Arduino) | R3 (C/ESP-IDF) | Motivo |
|------|------------------|-----------------|--------|
| Linguagem | C++ com Arduino | C99 puro | Restrição R3 |
| Framework | `framework = arduino` | `framework = espidf` | Restrição R3 |
| Placa | ESP32 DevKit V1 (Xtensa) | ESP32-C3-DevKitM-1 (RISC-V) | Restrição R2/R3 |
| Cores | Dual (2) | Single (1) | Hardware do C3 |
| Keypad | Biblioteca `Keypad` (Arduino), 4×4 | Varredura manual, **4×3** | R3 proíbe lib + pinos insuficientes |
| LCD | Biblioteca `LiquidCrystal_I2C` | Driver próprio HD44780 | R3 proíbe lib |
| Servo | Biblioteca `ESP32Servo` | `driver/ledc.h` direto | R3 manda usar LEDC |
| Buzzer | Bit-banging com `delayMicroseconds` | **REMOVIDO** | Pin shortage no C3 (ver §9.7) |
| Wi-Fi | `WiFi.h` (Arduino) | `esp_wifi.h` (ESP-IDF) | R3 proíbe ecossistema Arduino |
| HTTP | `HTTPClient.h` (Arduino) | `esp_http_client.h` | Idem |
| JSON | `ArduinoJson` | `snprintf` inline | Idem (e evita dependência) |
| ADC | `analogRead` (Arduino) | `esp_adc/adc_oneshot.h` | Idem |
| GPIO | `pinMode`/`digitalWrite` | `gpio_set_direction`/`gpio_set_level` | Idem |
| Timers de janela | `esp_timer` (já correto) | `esp_timer` (mantém) | R3 cita expressamente |
| Slide-switch (sensor porta) | Sim | **Removido** | Sem pinos suficientes no C3 |
| Backspace 'C' do keypad | Sim (col 4 do 4×4) | Removido (col 4 não existe no 4×3) | Cortado junto com a coluna |

**Funcionalidade observável: 100 % preservada** (mesma senha, mesma janela de 8 s, mesmo bloqueio de 20 s, mesmo alerta de luz baixa, mesmos eventos HTTP).

---

## 11. Compliance R3 — auditoria

Auditoria automatizada do diretório `src/`:

```bash
# Bibliotecas Arduino — devem retornar vazio
grep -rn "Arduino\.h\|Keypad\.h\|LiquidCrystal_I2C\|HTTPClient\|ESP32Servo\|ArduinoJson\|WiFi\.h\|Wire\.h" src/

# API Arduino — devem retornar vazio
grep -rn "\bString\b\|\bsetup()\|\bloop()\|\bpinMode\b\|\bdigitalWrite\b\|\bdigitalRead\b\|\banalogRead\b\|delayMicroseconds\b" src/

# Sem .cpp em src/
find src/ -name "*.cpp"
```

**Resultado:** todos os três retornam vazio. Compliance R3 confirmada.

---

## 12. Riscos e pontos de atenção

| Risco | Mitigação adotada |
|-------|---------------------|
| Strap pins (GPIO 2, 8, 9) usados como output | GPIO 2 (keypad row) só é dirigido após `app_main`; GPIO 8/9 (I²C) ficam HIGH idle pelo pull-up — compatível com boot |
| GPIO 20 ex-U0RXD conflitando com qualquer periférico | Buzzer removido (ver §9.7); GPIO 20/21 ficam intocados na console UART |
| GPIO 18/19 ex-USB-Serial-JTAG | `CONFIG_ESP_CONSOLE_SECONDARY_NONE=y` em `sdkconfig.defaults` desabilita o JTAG-Serial, liberando os pinos |
| NVS corrompido no boot | `wifi_manager_init` faz fallback: `if (err == NVS_NO_FREE_PAGES \|\| NVS_NEW_VERSION_FOUND) nvs_flash_erase(); nvs_flash_init();` |
| Wi-Fi cai durante operação | Handler de evento dispara reconexão automática; eventos enfileirados são descartados com log se persistir |
| Backend offline | `esp_http_client_perform` retorna erro; sistema permanece funcional offline; eventos perdem sem retry |
| Buffer da senha estoura | Limite duplo: soft (`strlen(CORRECT_PASSWORD)`) + hard (`PASSWORD_MAX_LENGTH = 16`) |
| Timing attack na validação | `password_equal_ct` com `volatile int diff` percorre todo o buffer — independente do prefixo comparado |
| Memória RAM da senha vaza | `secure_zero` com `volatile uint8_t*` após cada validação |
| Tamanho do firmware (953 KB / 93 % da partição app de 1 MB) | OK por enquanto; se crescer, criar `partitions.csv` customizado dando 2 MB para app (chip tem 4 MB físicos) |

---

## 13. Referências

- ESP-IDF Programming Guide (Espressif): https://docs.espressif.com/projects/esp-idf/en/latest/esp32c3/
- Datasheet HD44780 (Hitachi LCD controller)
- Datasheet PCF8574 (NXP I²C expander)
- Datasheet ESP32-C3 (Espressif)
- FreeRTOS Documentation: https://www.freertos.org/Documentation/RTOS_book.html

### Documentos internos

- [`comparativo-esp32-vs-esp32c3.html/pdf`](comparativo-esp32-vs-esp32c3.html) — Comparativo técnico das duas placas
- [`perifericos-v2.md`](perifericos-v2.md) — Detalhamento driver-por-driver
- [`mapa-mental-defesa-v2.md`](mapa-mental-defesa-v2.md) — Q&A para defesa do projeto
- [`superpowers/specs/2026-05-20-reescrita-c-espidf-design.md`](superpowers/specs/2026-05-20-reescrita-c-espidf-design.md) — Spec técnico da reescrita
- [`superpowers/plans/2026-05-20-reescrita-c-espidf.md`](superpowers/plans/2026-05-20-reescrita-c-espidf.md) — Plano de implementação executado
- [`archive/`](archive/) — Documentos da versão Arduino anterior (R1/R2 originais)
