# Fluxograma de Apresentacao: Tasks, Wi-Fi e I2C

Este documento foi feito para voce apresentar o projeto olhando para um fluxo visual. A ideia e explicar em tres blocos:

1. `Tasks`: como o sistema se organiza
2. `Wi-Fi`: como o ESP32 entra na rede e envia eventos
3. `I2C`: como o ESP32 conversa com o LCD

Use este arquivo como roteiro oral e como apoio visual.

---

## 1. Visao Geral do Sistema

```text
                           +------------------+
                           |    app_main()    |
                           |   src/main.c     |
                           +---------+--------+
                                     |
          +--------------------------+--------------------------+
          |                          |                          |
          v                          v                          v
 +-------------------+     +-------------------+     +-------------------+
 | hardware_init()   |     | wifi_manager_init |     | event_sender_init |
 | LCD, keypad, LDR, |     | sobe o Wi-Fi STA  |     | cria fila/task    |
 | servo, LEDs       |     | e registra eventos|     | de envio HTTP     |
 +-------------------+     +-------------------+     +-------------------+
                                     |
                                     v
                           +-------------------+
                           | safe_controller   |
                           | init()            |
                           | prepara timers e  |
                           | estado inicial    |
                           +---------+---------+
                                     |
                                     v
                           +-------------------+
                           |   tasks_init()    |
                           | cria as tasks do  |
                           | FreeRTOS          |
                           +-------------------+
```

### O que falar

> "O `app_main()` faz o bootstrap do sistema. Ele inicializa hardware, Wi-Fi, envio de eventos, controlador e por fim cria as tasks. Depois disso, o sistema passa a rodar de forma concorrente com FreeRTOS."

Arquivo principal:

- [src/main.c](/home/mateus/Development/projects/faculdade/cofre/src/main.c)

---

## 2. Fluxograma das Tasks

### Diagrama principal

```text
                    +----------------------------------+
                    |          tasks_init()            |
                    |       src/tasks/tasks.c          |
                    +----------------+-----------------+
                                     |
       +-----------------------------+------------------------------+
       |                             |                              |
       v                             v                              v
+-------------------+      +-------------------+       +----------------------+
| task_keypad_poller|      | task_light_monitor|       | task_safe_controller |
| poll do teclado   |      | le o LDR          |       | consome eventos      |
| a cada 20 ms      |      | a cada 500 ms     |       | e decide o estado    |
+---------+---------+      +---------+---------+       +----------+-----------+
          |                          |                              ^
          | EVT_KEY_PRESSED          | EVT_AMBIENT_LIGHT_DROPPED    |
          +-------------+------------+-------------+----------------+
                        |                          |
                        v                          |
               +----------------------------------------+
               |         s_safe_event_queue             |
               | fila central de eventos do cofre       |
               +------------------+---------------------+
                                  |
                                  v
                    +-------------------------------+
                    | safe_handle_key_pressed()     |
                    | safe_handle_ambient_light...  |
                    | safe_handle_authorized...     |
                    | safe_handle_blocked...        |
                    +-------------------------------+
```

### Leitura guiada

#### Ponto 1: `tasks_init()`

Arquivo:

- [src/tasks/tasks.c](/home/mateus/Development/projects/faculdade/cofre/src/tasks/tasks.c)

Trecho:

```c
void tasks_init(void) {
    s_safe_event_queue = xQueueCreate(SAFE_EVENT_QUEUE_DEPTH, sizeof(safe_event_t));
    configASSERT(s_safe_event_queue != NULL);

    xTaskCreate(task_keypad_poller,   "keypad",   TASK_STACK_KEYPAD_BYTES,
                NULL, TASK_PRIORITY_KEYPAD, NULL);
    xTaskCreate(task_light_monitor,   "lightMon", TASK_STACK_LIGHT_BYTES,
                NULL, TASK_PRIORITY_LIGHT, NULL);
    xTaskCreate(task_safe_controller, "safeCtrl", TASK_STACK_CONTROLLER_BYTES,
                NULL, TASK_PRIORITY_CONTROLLER, NULL);
}
```

O que essa funcao faz:

- Cria a fila central `s_safe_event_queue`
- Cria as tres tasks principais do sistema
- Define o inicio da parte concorrente do projeto

O que falar:

> "Essa funcao sobe a arquitetura de tasks. Ela cria a fila central e cria as tasks que vao produzir e consumir eventos."

#### Ponto 2: `task_keypad_poller()`

Trecho:

```c
static void task_keypad_poller(void *arg) {
    for (;;) {
        char k = keypad_scan();
        if (k != 0) {
            safe_event_t ev = { .kind = EVT_KEY_PRESSED, .payload.key_char = k };
            enqueue_safe_event(&ev);
        }
        vTaskDelay(pdMS_TO_TICKS(KEYPAD_POLL_PERIOD_MS));
    }
}
```

O que essa funcao faz:

- Fica em loop infinito
- Faz polling do teclado
- Se detectar tecla, monta um evento
- Coloca esse evento na fila

O que falar:

> "Essa task nao decide nada. Ela so detecta a tecla e publica `EVT_KEY_PRESSED`."

#### Ponto 3: `task_light_monitor()`

Trecho:

```c
static void task_light_monitor(void *arg) {
    bool was_dark = false;
    for (;;) {
        int brightness = ldr_read_brightness();
        bool is_dark = brightness < LIGHT_DARK_THRESHOLD;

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
```

O que essa funcao faz:

- Le o sensor de luz periodicamente
- Detecta transicao de claro para escuro
- Gera evento so quando ha mudanca relevante

O que falar:

> "Essa task implementa polling do LDR, mas com edge-trigger. Ela nao envia evento toda hora, so quando o ambiente muda para escuro."

#### Ponto 4: `task_safe_controller()`

Trecho:

```c
static void task_safe_controller(void *arg) {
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
```

O que essa funcao faz:

- Fica bloqueada esperando eventos
- Quando recebe um evento, decide qual handler chamar
- E a task que centraliza a logica do cofre

O que falar:

> "Essa e a task mais importante. Ela e a unica que altera o estado do cofre. Por isso o projeto fica organizado e sem disputa de escrita no estado."

### Resumo oral das tasks

> "No FreeRTOS, eu separei o sistema em captacao, monitoramento e decisao. O teclado e o LDR produzem eventos. A `task_safe_controller` consome esses eventos e toma as decisoes. Esse desacoplamento foi feito com fila."

---

## 3. Fluxograma do Wi-Fi

### Diagrama principal

```text
 +------------------------+
 | wifi_manager_init()    |
 | src/network/           |
 | wifi_manager.c         |
 +-----------+------------+
             |
             v
 +------------------------+
 | Inicializa NVS         |
 | esp_netif              |
 | event loop             |
 | esp_wifi               |
 +-----------+------------+
             |
             v
 +------------------------+
 | Configura modo STA     |
 | SSID e senha           |
 +-----------+------------+
             |
             v
 +------------------------+
 | esp_wifi_start()       |
 +-----------+------------+
             |
             v
 +------------------------+
 | wifi_event_handler()   |
 +-----------+------------+
             |
   +---------+----------+------------------+
   |                    |                  |
   v                    v                  v
+----------------+ +----------------+ +----------------------+
| STA_START      | | DISCONNECTED   | | GOT_IP               |
| chama connect  | | tenta reconnect| | marca conectado      |
+----------------+ +----------------+ | e loga o IP          |
                                      +----------+-----------+
                                                 |
                                                 v
                                      +----------------------+
                                      | wifi_is_connected()  |
                                      | libera envio HTTP    |
                                      +----------------------+
```

Arquivo principal:

- [src/network/wifi_manager.c](/home/mateus/Development/projects/faculdade/cofre/src/network/wifi_manager.c)

#### Ponto 1: `wifi_manager_init()`

Trecho:

```c
void wifi_manager_init(void) {
    esp_err_t ret = nvs_flash_init();
    ...
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    ...
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
}
```

O que essa funcao faz:

- Inicializa a infraestrutura de rede do ESP-IDF
- Cria a interface Wi-Fi
- Configura o ESP32 no modo `STA`
- Sobe o Wi-Fi

O que falar:

> "Aqui o ESP32 entra em modo station. Ou seja, ele nao cria uma rede, ele entra em uma rede existente para depois acessar o backend."

#### Ponto 2: `wifi_event_handler()`

Trecho:

```c
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_connected = false;
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_connected = true;
    }
}
```

O que essa funcao faz:

- Reage aos eventos do stack de rede
- Quando inicia, tenta conectar
- Quando desconecta, reconecta
- Quando recebe IP, marca Wi-Fi como pronto

O que falar:

> "O modulo de Wi-Fi e orientado a eventos. Em vez de ficar perguntando se conectou, o sistema reage aos eventos do ESP-IDF."

#### Ponto 3: ligacao com `event_sender.c`

Arquivo:

- [src/network/event_sender.c](/home/mateus/Development/projects/faculdade/cofre/src/network/event_sender.c)

Trecho:

```c
static void post_event_blocking(const outbound_event_t *ev) {
    if (!wifi_is_connected()) {
        ESP_LOGW(TAG, "Sem Wi-Fi, descartando: %s", ev->event_type);
        return;
    }
    ...
}
```

O que isso mostra:

- O envio HTTP depende do estado do Wi-Fi
- A rede foi isolada em modulo proprio

O que falar:

> "A task de rede so tenta enviar o evento se o Wi-Fi realmente estiver conectado. Isso mostra o acoplamento correto entre conectividade e comunicacao HTTP."

### Resumo oral do Wi-Fi

> "No Wi-Fi, o ponto principal e que usamos modo `STA` e tratamos tudo com eventos: iniciou, conectou, desconectou, recebeu IP. Isso deixa a conectividade robusta e automatica."

---

## 4. Fluxograma do I2C e LCD

### Diagrama principal

```text
 +--------------------------+
 | lcd_init()               |
 | src/hardware/            |
 | lcd_hd44780.c           |
 +------------+-------------+
              |
              v
 +--------------------------+
 | Configura barramento I2C |
 | SDA, SCL, clock, pull-up |
 +------------+-------------+
              |
              v
 +--------------------------+
 | Adiciona dispositivo     |
 | endereco 0x27            |
 +------------+-------------+
              |
              v
 +--------------------------+
 | Inicializa HD44780       |
 | em modo 4 bits           |
 +------------+-------------+
              |
              v
 +--------------------------+
 | lcd_print()              |
 | envia caracteres         |
 +------------+-------------+
              |
              v
 +--------------------------+
 | ESP32 -> I2C -> PCF8574  |
 | -> HD44780 LCD           |
 +--------------------------+
```

### Diagrama de envio de dados

```text
 caractere/comando
        |
        v
 +------------------+
 | lcd_send_byte()  |
 | divide em        |
 | nibble alto/baixo|
 +--------+---------+
          |
          v
 +------------------+
 | lcd_send_nibble()|
 | monta bits       |
 | RS, EN, BL       |
 +--------+---------+
          |
          v
 +------------------+
 | lcd_send_raw()   |
 | i2c_master_      |
 | transmit()       |
 +------------------+
```

Arquivo principal:

- [src/hardware/lcd_hd44780.c](/home/mateus/Development/projects/faculdade/cofre/src/hardware/lcd_hd44780.c)

#### Ponto 1: `lcd_init()`

Trecho:

```c
void lcd_init(void) {
    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = I2C_SCL_PIN,
        .sda_io_num = I2C_SDA_PIN,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ...
    i2c_device_config_t dev_cfg = {
        .scl_speed_hz = LCD_I2C_FREQ_HZ,
        .device_address = LCD_I2C_ADDR,
    };
    ...
}
```

O que essa funcao faz:

- Configura o barramento I2C
- Define SDA e SCL
- Habilita pull-up interno
- Registra o LCD no endereco `0x27`

O que falar:

> "Aqui eu configuro o barramento I2C do ESP32 e adiciono o LCD como dispositivo no endereco `0x27`."

#### Ponto 2: `lcd_send_raw()`

Trecho:

```c
static void lcd_send_raw(uint8_t byte) {
    i2c_master_transmit(s_lcd_dev, &byte, 1, pdMS_TO_TICKS(50));
}
```

O que essa funcao faz:

- Envia 1 byte bruto no barramento I2C
- E a camada mais baixa de transmissao

O que falar:

> "Essa e a funcao mais basica da comunicacao. Ela pega um byte e transmite via I2C para o expansor do LCD."

#### Ponto 3: `lcd_send_nibble()`

Trecho:

```c
static void lcd_send_nibble(uint8_t nibble, uint8_t rs_bit) {
    uint8_t data = (nibble & 0xF0) | LCD_BIT_BL | rs_bit;
    lcd_send_raw(data | LCD_BIT_EN);
    esp_rom_delay_us(1);
    lcd_send_raw(data);
    esp_rom_delay_us(50);
}
```

O que essa funcao faz:

- Prepara 4 bits de dado
- Controla `RS`
- Gera o pulso de `EN`
- Faz o latch do dado no LCD

O que falar:

> "O HD44780 precisa de um pulso no `EN` para capturar os bits. Essa funcao monta o nibble e gera esse pulso."

#### Ponto 4: `lcd_send_byte()`

Trecho:

```c
static void lcd_send_byte(uint8_t byte, uint8_t rs_bit) {
    lcd_send_nibble(byte & 0xF0, rs_bit);
    lcd_send_nibble((byte << 4) & 0xF0, rs_bit);
}
```

O que essa funcao faz:

- Divide o byte em duas metades
- Envia primeiro o nibble alto
- Depois envia o nibble baixo

O que falar:

> "Como o LCD esta em modo 4 bits, cada byte e transmitido em duas etapas."

#### Ponto 5: `lcd_print()`

Trecho:

```c
void lcd_print(const char *str) {
    while (*str) {
        lcd_send_data((uint8_t)*str++);
    }
}
```

O que essa funcao faz:

- Percorre a string
- Envia caractere por caractere para o LCD

O que falar:

> "Essa e a funcao de mais alto nivel. Ela transforma uma string em varios envios de dados para o display."

### Resumo oral do I2C

> "No I2C, o ESP32 conversa com o expansor PCF8574 usando SDA e SCL. O PCF8574 repassa esses sinais para o LCD HD44780. O driver foi implementado em camadas: enviar byte cru, enviar nibble, enviar byte, e por fim imprimir string."

---

## 5. Ligacao entre os tres temas

```text
 +-------------------+      +-------------------+      +-------------------+
 | TASKS             |      | WI-FI             |      | I2C               |
 | organizam o fluxo |      | conecta e envia   |      | mostra informacao |
 | interno do cofre  | ---> | eventos ao backend|      | ao usuario no LCD |
 +-------------------+      +-------------------+      +-------------------+
```

### Explicacao final

- `Tasks` organizam o funcionamento interno
- `Wi-Fi` conecta o ESP32 a rede e permite HTTP
- `I2C` permite comunicar com o LCD usando poucos pinos

O que falar:

> "Esses tres pontos mostram tres competencias principais do projeto: sistema operacional embarcado com tasks, conectividade com rede Wi-Fi e comunicacao serial com periferico via I2C."

---

## 6. Ordem sugerida de apresentacao

1. Mostrar [src/tasks/tasks.c](/home/mateus/Development/projects/faculdade/cofre/src/tasks/tasks.c)
2. Explicar `tasks_init()`, `task_keypad_poller()`, `task_light_monitor()` e `task_safe_controller()`
3. Mostrar [src/network/wifi_manager.c](/home/mateus/Development/projects/faculdade/cofre/src/network/wifi_manager.c)
4. Explicar `wifi_manager_init()` e `wifi_event_handler()`
5. Mostrar [src/network/event_sender.c](/home/mateus/Development/projects/faculdade/cofre/src/network/event_sender.c)
6. Explicar a dependencia de `wifi_is_connected()`
7. Mostrar [src/hardware/lcd_hd44780.c](/home/mateus/Development/projects/faculdade/cofre/src/hardware/lcd_hd44780.c)
8. Explicar `lcd_init()`, `lcd_send_raw()`, `lcd_send_nibble()`, `lcd_send_byte()` e `lcd_print()`

---

## 7. Frases prontas

### Para tasks

> "Esse arquivo organiza as tarefas do FreeRTOS. As tasks de entrada detectam eventos e a controller task centraliza a decisao."

### Para Wi-Fi

> "Aqui o ESP32 entra em modo `STA`, registra handlers e reage aos eventos de conexao e IP."

### Para I2C

> "Aqui eu configuro o barramento I2C e implemento a escrita no LCD em modo 4 bits usando o expansor PCF8574."

