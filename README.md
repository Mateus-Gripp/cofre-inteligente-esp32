# Cofre Inteligente

Projeto da disciplina **EEL 7035 — Microprocessadores** (UFSC, 2026.1). Sistema embarcado de controle de acesso por senha em **ESP32-C3-DevKitM-1** (RISC-V), com firmware em **C puro sobre ESP-IDF** (sem Arduino), simulado no Wokwi e integrado com backend HTTP.

Duas partes:

- `src/`: firmware ESP-IDF / FreeRTOS para o ESP32-C3, simulado no VS Code com Wokwi.
- `backend/`: endpoint HTTP que recebe eventos do firmware e envia SMS (Twilio ou mock).

O Wokwi roda dentro do VS Code. O Docker sobe apenas o backend HTTP local. O firmware simulado acessa o backend pelo host especial `host.wokwi.internal`, sem precisar de ngrok.

## Restrições atendidas (R2/R3)

- ✅ **Arquitetura:** ESP32-C3-DevKitM-1 (RISC-V)
- ✅ **Linguagem:** C estrita (C99), sem C++ ou Arduino
- ✅ **Framework:** ESP-IDF (PlatformIO `framework = espidf`)
- ✅ **Sem bibliotecas Arduino:** drivers próprios para LCD HD44780 e keypad 4×3
- ✅ **PWM via `driver/ledc.h`** (servo)
- ✅ **Timing via `esp_timer.h`** (janela autorizada e bloqueio)

Auditoria: `grep -r "Arduino.h\|Keypad.h\|LiquidCrystal_I2C\|HTTPClient\|ESP32Servo\|ArduinoJson\|WiFi.h\|Wire.h" src/` retorna vazio.

## Estrutura do projeto

```text
cofre/
  src/
    main.c                        # app_main() — bootstrap das 4 camadas
    config.h                      # constantes (pinos, tempos, prioridades, threshold)
    core/
      safe_controller.h
      safe_controller.c           # maquina de estados + esp_timers
    hardware/
      hardware.h                  # API HAL agregada
      lcd_hd44780.h / .c          # driver LCD HD44780 via PCF8574 I2C (do zero)
      keypad.c                    # varredura matricial 4x3 manual
      periph.c                    # LEDs, servo (LEDC), LDR (ADC oneshot), LCD helpers
    network/
      network.h
      wifi_manager.c              # esp_wifi state machine + reconexao
      event_sender.c              # esp_http_client + JSON via snprintf
    tasks/
      tasks.h
      tasks.c                     # filas + 3 tasks FreeRTOS
    CMakeLists.txt                # componente ESP-IDF
  backend/
    server.js
    config.js
    services/smsService.js        # TwilioSMSService + MockSMSService
    Dockerfile
    .env.example
  docs/
    arquitetura-cofre-v2.md       # documento principal (arquitetura, drivers, justificativas)
    perifericos-v2.md             # detalhamento driver-por-driver com snippets
    polling-timers-eventos.md     # explicacao didatica das 3 tecnicas (com refs ao codigo)
    mapa-mental-defesa-v2.md      # Q&A para defesa
    archive/                      # documentos da versao Arduino anterior (R1/R2)
    superpowers/                  # spec e plano internos da reescrita
  diagram.json                    # circuito Wokwi
  wokwi.toml
  platformio.ini
  sdkconfig.defaults              # overrides do menuconfig do ESP-IDF
  docker-compose.yml
```

## Documentação

| Documento | Conteúdo | Quando ler |
|---|---|---|
| [`docs/arquitetura-cofre-v2.md`](./docs/arquitetura-cofre-v2.md) | Visão geral: pin map, file structure, máquina de estados, tasks, drivers, justificativas técnicas | Primeiro contato |
| [`docs/perifericos-v2.md`](./docs/perifericos-v2.md) | Driver-por-driver: LEDs, servo, keypad, LCD HD44780, LDR — com snippets e referências ao código | Mergulho técnico em um periférico |
| [`docs/polling-timers-eventos.md`](./docs/polling-timers-eventos.md) | Explicação didática (analogia leiga) das 3 técnicas que o firmware usa: polling, timer e evento. Referências `arquivo:linha` para cada exemplo | Apresentação / defesa |
| [`docs/mapa-mental-defesa-v2.md`](./docs/mapa-mental-defesa-v2.md) | Q&A com perguntas antecipadas da banca e respostas técnicas | Preparação para defesa |
| [`docs/archive/`](./docs/archive/) | Documentos da versão R1/R2 (Arduino) — histórico | Referência ao código original |

## Arquitetura FreeRTOS

O firmware roda como **4 tasks** que se comunicam por **filas**, sem usar `delay()` em lugar nenhum (sempre `vTaskDelay`):

```
+----------------------+    safe_event_queue    +-----------------------+
| task_keypad_poller   | ---------------------> |                       |
| task_light_monitor   | ---------------------> | task_safe_controller  |
| esp_timer auth (8s)  | ---------------------> | (state machine)       |
| esp_timer block (20s)| ---------------------> |                       |
+----------------------+                        +-----------+-----------+
                                                            |
                                                outbound_queue
                                                            v
                                                +-----------------------+
                                                | event_sender_task     |
                                                |  → backend HTTP POST  |
                                                +-----------------------+
```

### Tasks

| Task | Função | Prioridade | Stack | Código |
|---|---|---|---|---|
| `task_keypad_poller` | Poll do keypad 4×3 a cada 20 ms, gera `EVT_KEY_PRESSED` | 2 | 2 KB | [`tasks.c:39-49`](./src/tasks/tasks.c) |
| `task_light_monitor` | Lê LDR a cada 500 ms, edge-trigger CLARO→ESCURO gera `EVT_AMBIENT_LIGHT_DROPPED` | 1 | 2 KB | [`tasks.c:51-83`](./src/tasks/tasks.c) |
| `task_safe_controller` | Bloqueia em `xQueueReceive`, despacha eventos para handlers | 3 (alta) | 4 KB | [`tasks.c:85-107`](./src/tasks/tasks.c) |
| `event_sender_task` | Worker persistente: consome `outbound_event_t` e faz HTTP POST | 1 | 8 KB | [`event_sender.c`](./src/network/event_sender.c) |

Reconexão Wi-Fi é tratada por **handler de evento** (não por task supervisora). Ver [`wifi_manager.c:17-31`](./src/network/wifi_manager.c).

### Sincronização

- **`s_safe_event_queue`** (16 slots) — fila tagged: cada `safe_event_t` carrega `safe_event_kind_t` (enum) + union dos dados. Multi-produtor, **single-consumer** (a controller task). Sem mutex porque só uma task escreve o estado. Definição em [`tasks.h:13-26`](./src/tasks/tasks.h).
- **`s_outbound_queue`** (8 slots) — fila de eventos HTTP. Single-producer (controller) → single-consumer (event_sender_task). Descarta se cheia. Definição em [`event_sender.c`](./src/network/event_sender.c).

### Tempo (`esp_timer` e LEDC)

| Recurso | Tipo | Quando dispara | Código |
|---|---|---|---|
| Janela autorizada (8 s) | `esp_timer` one-shot (RTC) | Após senha correta, ao expirar trava de volta | [`safe_controller.c:78-81`](./src/core/safe_controller.c), callback em `:68-71` |
| Bloqueio (20 s) | `esp_timer` one-shot (RTC) | Após 3 erros, ao expirar libera tentativa | [`safe_controller.c:84-87`](./src/core/safe_controller.c), callback em `:73-76` |
| Servo PWM (50 Hz) | LEDC timer 0 (hardware) | Contínuo, automático | [`periph.c:82-110`](./src/hardware/periph.c) |

**Detalhes didáticos** sobre polling vs timer vs evento (com analogia e refs ao código): [`docs/polling-timers-eventos.md`](./docs/polling-timers-eventos.md).

## Hardware simulado (Wokwi)

| Componente | GPIO ESP32-C3 | Modo | Driver ESP-IDF |
|---|---|---|---|
| LDR (sensor de luz) | 0 (ADC1_CH0) | ADC oneshot 12-bit, atenuação 12 dB | `esp_adc/adc_oneshot.h` |
| Keypad 4×3 — linhas | 1, 2, 3, 4 | digital out (varredura) | `driver/gpio.h` |
| Keypad 4×3 — colunas | 5, 6, 7 | digital in pull-up | `driver/gpio.h` |
| LCD 16×2 (I²C SDA) | 8 | I²C 100 kHz → PCF8574 → HD44780 | `driver/i2c_master.h` |
| LCD 16×2 (I²C SCL) | 9 | idem | `driver/i2c_master.h` |
| Servo (fechadura) | 10 | LEDC PWM 50 Hz, 13-bit | `driver/ledc.h` |
| LED verde | 18 | digital out | `driver/gpio.h` |
| LED vermelho | 19 | digital out | `driver/gpio.h` |
| UART0 RX (console) | 20 | reservado pelo boot ROM | — |
| UART0 TX (console) | 21 | logs via `ESP_LOGI` | — |

**Sem buzzer e sem slide-switch (sensor de porta)** em relação à versão R1/R2 (Arduino). Razões em [`arquitetura-cofre-v2.md` §9.7 e §10](./docs/arquitetura-cofre-v2.md).

## Extensões no VS Code

Instale:

- `Wokwi for VS Code`
- `PlatformIO IDE`

Depois ative a licença da extensão Wokwi pelo comando `Wokwi: Request a new License`.

O workspace inclui recomendações automáticas em [`.vscode/extensions.json`](./.vscode/extensions.json).

## Como rodar

1. Abra a pasta do projeto no VS Code.

2. Crie o `.env` na raiz a partir do template do backend:

   ```bash
   cp backend/.env.example .env
   ```

3. Edite `.env`:
   - `API_TOKEN` — token Bearer compartilhado com o firmware (precisa bater com `API_TOKEN` em [`src/config.h`](./src/config.h))
   - `OWNER_PHONE` — destinatário do SMS em E.164 (ex.: `+5599999999999`)
   - `SMS_PROVIDER` — `mock` (loga no console) ou `twilio` (manda SMS real)
   - Credenciais Twilio (se for usar provider real)

4. Suba o backend:

   ```bash
   docker compose up --build -d
   ```

   O backend fica em `http://localhost:3000`.

5. Compile o firmware:

   ```bash
   pio run
   ```

   (Primeira execução demora 2–5 min para baixar o toolchain RISC-V do ESP-IDF.)

6. No VS Code, abra a Command Palette (`Ctrl+Shift+P`) e execute `Wokwi: Start Simulator`.

Como atalho, o script `run-firmware.sh` faz o build do firmware.

## Tasks no VS Code

O projeto inclui [`.vscode/tasks.json`](./.vscode/tasks.json) com:

- `docker: up`
- `docker: down`
- `docker: logs`
- `dev: prepare`
- `firmware: build`

## Operação do cofre

| Tecla | Estado travado | Estado destravado |
|---|---|---|
| `0`–`9` | adiciona dígito à senha | — |
| `#` | confirma a senha | — |
| `*` | limpa a senha digitada | tranca o cofre manualmente |

Senha padrão: `1234` (constante `CORRECT_PASSWORD` em [`src/config.h:22`](./src/config.h)).

**Validação de senha em tempo constante** (mitiga timing attack): [`safe_controller.c:46-52`](./src/core/safe_controller.c).

**Zeragem segura do buffer de senha** após validação: [`safe_controller.c:36-39`](./src/core/safe_controller.c).

## Eventos enviados ao backend

Três eventos disparam SMS:

- **`SAFE_OPENED`** — senha correta digitada, cofre destrava. **Suprimido** quando o ambiente já está escuro no momento do destravamento: nesse caso só o `LIGHT_DROP_INTRUSION` é enviado, para evitar 2 SMS quase simultâneos (economia Twilio).
- **`TOO_MANY_ATTEMPTS`** — 3 senhas erradas seguidas, entra em bloqueio de 20 s.
- **`LIGHT_DROP_INTRUSION`** — ambiente ficou escuro durante a janela autorizada (transição claro→escuro), ou já estava escuro no momento do destravamento.

Pipeline de envio: `event_sender_enqueue(...)` → fila → `event_sender_task` → `esp_http_client_perform()`. Código em [`event_sender.c`](./src/network/event_sender.c).

### Modo de envio (mock vs real)

O backend escolhe a implementação de SMS pelo `SMS_PROVIDER` no `.env`:

| Valor | Comportamento |
|---|---|
| `mock` | Loga a mensagem no console do container, retorna SID fake `MOCK_...`. Útil pra desenvolvimento sem consumir quota Twilio. |
| `twilio` | Envia SMS real via Twilio API (precisa de credenciais válidas no `.env`). |

Para alternar, edite o `.env` e rode:

```bash
docker compose up -d --build backend
```

## Cobertura dos critérios da disciplina (EEL 7035)

| Recurso | Implementação | Código |
|---|---|---|
| Multitarefa (FreeRTOS) | 4 tasks com `xTaskCreate` + `vTaskDelay` | [`tasks.c`](./src/tasks/tasks.c) |
| Sincronização de tasks | Filas (`xQueueSend/Receive`) — sem mutex (single-writer) | [`tasks.c`](./src/tasks/tasks.c), [`event_sender.c`](./src/network/event_sender.c) |
| Tratamento de Eventos | Handlers de Wi-Fi (`esp_event`) + callbacks de `esp_timer` + queues | [`wifi_manager.c:17-31`](./src/network/wifi_manager.c), [`safe_controller.c:68-76`](./src/core/safe_controller.c) |
| Timers / Counters | `esp_timer` one-shot (janela + bloqueio) + LEDC (servo PWM) | [`safe_controller.c`](./src/core/safe_controller.c), [`periph.c:82-110`](./src/hardware/periph.c) |
| Conversão A/D | ADC oneshot 12-bit no LDR (ADC1_CH0, atenuação 12 dB) | [`periph.c:113-134`](./src/hardware/periph.c) |
| Comunicação Serial | I²C (LCD HD44780 via PCF8574) + UART0 (console `ESP_LOGI`) | [`lcd_hd44780.c`](./src/hardware/lcd_hd44780.c) |
| Conectividade | Wi-Fi STA + HTTP POST async | [`wifi_manager.c`](./src/network/wifi_manager.c), [`event_sender.c`](./src/network/event_sender.c) |
| Boas Práticas | Modularização em 4 camadas (core, hardware, network, tasks); single-writer pattern; constant-time crypto | toda a base |

Cada recurso tem aprofundamento didático em [`docs/`](./docs/). Para a defesa, ver especialmente [`mapa-mental-defesa-v2.md`](./docs/mapa-mental-defesa-v2.md) e [`polling-timers-eventos.md`](./docs/polling-timers-eventos.md).

## Observações

- O firmware usa o SSID `Wokwi-GUEST` (sem senha), conforme o ambiente do simulador.
- A extensão do Wokwi para VS Code inclui suporte ao IoT Gateway, então o microcontrolador simulado consegue sair para a internet.
- Para acessar um serviço HTTP rodando na sua máquina a partir do ESP32-C3 simulado, use `host.wokwi.internal`.
- O Docker sobe apenas o backend — a extensão do Wokwi continua no VS Code.
- O `sdkconfig.defaults` configura: console UART em GPIO 21 (TX), USB-Serial-JTAG desabilitado (libera GPIO 18/19 para LEDs), FreeRTOS tick @ 1 ms.
- A versão Arduino original do projeto está arquivada em [`docs/archive/`](./docs/archive/). A reescrita para ESP-IDF / C é completa — nenhum arquivo `.cpp` ou cabeçalho Arduino sobrevive em `src/`.
