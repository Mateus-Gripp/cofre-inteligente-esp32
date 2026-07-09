---
marp: true
theme: uncover
size: 16:9
paginate: true
backgroundColor: "#0d1117"
color: "#e6edf3"
style: |
  section {
    font-family: 'Inter', 'Segoe UI', system-ui, sans-serif;
    background: linear-gradient(135deg, #0d1117 0%, #161b22 100%);
    color: #e6edf3;
    padding: 50px 70px;
    font-size: 26px;
    text-align: left;
    justify-content: flex-start;
  }
  section.lead {
    text-align: center;
    justify-content: center;
  }
  h1 {
    color: #58a6ff;
    font-size: 1.6em;
    border-bottom: 2px solid #30363d;
    padding-bottom: 0.2em;
    margin-bottom: 0.5em;
  }
  h2 {
    color: #79c0ff;
    font-size: 1.2em;
  }
  h3 {
    color: #a5d6ff;
  }
  code {
    background: #161b22;
    color: #d2a8ff;
    padding: 2px 8px;
    border-radius: 4px;
    font-size: 0.85em;
  }
  pre {
    background: #161b22;
    border-left: 4px solid #58a6ff;
    border-radius: 6px;
    padding: 16px;
    font-size: 0.72em;
    line-height: 1.4;
  }
  pre code {
    background: transparent;
    color: #e6edf3;
    padding: 0;
  }
  table {
    font-size: 0.78em;
    border-collapse: collapse;
    margin: 0 auto;
  }
  th {
    background: #1f6feb;
    color: white;
    padding: 8px 14px;
  }
  td {
    padding: 8px 14px;
    border-bottom: 1px solid #30363d;
  }
  strong { color: #ffa657; }
  em { color: #7ee787; font-style: normal; }
  ul, ol { line-height: 1.6; }
  blockquote {
    border-left: 4px solid #f85149;
    background: #161b22;
    padding: 10px 20px;
    color: #ffa657;
    font-style: italic;
  }
  .points {
    color: #7ee787;
    font-weight: bold;
    font-size: 0.9em;
  }
  .small { font-size: 0.7em; color: #8b949e; }
  footer { color: #8b949e; font-size: 0.6em; }
---

<!-- _class: lead -->

# Cofre Inteligente ESP32

### Sistema de Controle de Acesso por Senha
### com Notificação Remota via SMS

<br>

**Luis Felipe Cândido Sola** — 22250296
**Mateus Gripp Pereira** — 23150245

<br>

`EEL 7035 — Microprocessadores` · Turma 04202B
UFSC · 2026.1

---

# Visão geral em 30 segundos

- **9 periféricos** num ESP32 DevKit V1 (dual-core Xtensa LX6)
- **Firmware event-driven** em FreeRTOS — *6 tasks*, *2 cores*
- **Comunicação assíncrona** por filas e semáforos — *zero `delay()`*
- **Backend Node.js em Docker** + Twilio → *SMS no celular do dono*

<br>

> Senha correta → servo destrava por 8s → se houver violação (porta ou luz),
> dispara alarme local *e* manda SMS

---

# Arquitetura em camadas

```
main.cpp ── setup() inicializa 4 camadas, loop() vazio
    │
    ├── Config.h         → pinos, tempos, prioridades, stacks
    ├── hardware/        → LCD, LEDs, buzzer, servo, keypad, door ISR, LDR
    ├── core/            → MEF + autenticação constant-time
    ├── network/         → Wi-Fi STA + worker HTTP async (core 0)
    └── tasks/           → spawn de 6 tasks + fila central de eventos
```

**Princípio:** cada camada tem responsabilidade única e troca dados por *interfaces explícitas*

---

# Pinagem ESP32 DevKit V1

| Pino | Periférico | Modo |
|---|---|---|
| D15, D2, D4, D5 | Keypad linhas R1-R4 | OUTPUT |
| D18, D19, D27, D23 | Keypad colunas C1-C4 | INPUT (pull-up lib) |
| D21 / D22 | LCD 16×2 | **I²C** (SDA / SCL) |
| D14 | Servo | **PWM LEDC 50 Hz** |
| D32 / D33 | LED verde / vermelho | OUTPUT |
| D13 | Buzzer | OUTPUT (PWM software) |
| **D25** | Sensor de porta | **INPUT_PULLUP + ISR CHANGE** |
| **D34** | LDR (luz) | **ADC1_CH6 12 bits** |

---

# Máquina de Estados (flags booleanas)

```
                 ┌──────────────────┐
                 │   INICIALIZAÇÃO  │
                 └────────┬─────────┘
                          ▼
        ┌──────────────────────────────┐
        │  TRAVADO  (isLocked = true)   │◀──────┐
        │  - aceita teclas              │       │
        │  - mostra "Senha: ****"       │       │ timer 20s
        └──────┬─────────────┬─────────┘       │
   senha ok   ▼             ▼ 3 erros     ┌────┴───────────┐
  ┌──────────────────┐  ┌──────────────┐  │   BLOQUEADO    │
  │   DESTRAVADO     │  │ enterBlocked │─▶│ isBlocked=true │
  │ isAuthorizedWindow│  │ → SMS         │  │ LED vermelho   │
  │  = true · 8s      │  │ TOO_MANY...   │  │ LCD aguarde 20s│
  │  LED verde · servo│  └──────────────┘  └────────────────┘
  └────────┬─────────┘
           │ timer 8s expira
           └──▶ volta a TRAVADO
```

---

# Fluxo: senha correta → SMS

```
keypad → taskKeypadPoller (20ms) → safeEventQueue
                                          ▼
                          taskSafeController (consumer)
                                          ▼
                          safeHandleKeyPressed('#')
                                          ▼
                          evaluateTypedPassword()
                                          ▼
                          unlockSafe() ── arma esp_timer 8s
                                ├── servoUnlock() · LED verde
                                ├── networkEnqueueEvent("SAFE_OPENED")
                                └── buzzerSuccess()
                                          ▼
                          networkDispatch (core 0)
                                          ▼
                          HTTP POST → Backend → Twilio → 📱 SMS
```

---

<!-- _class: lead -->

# Os 8 critérios de complexidade

### `+8,0 pontos` ao todo

vamos pelo código

---

# ① Interrupções Externas <span class="points">+0,5</span>

**Onde:** `src/hardware/Hardware.cpp:37-41,76`

```cpp
static void IRAM_ATTR onDoorChangeIsr() {
  BaseType_t higherPriorityTaskWoken = pdFALSE;
  xSemaphoreGiveFromISR(doorChangeSignal, &higherPriorityTaskWoken);
  portYIELD_FROM_ISR(higherPriorityTaskWoken);
}

attachInterrupt(digitalPinToInterrupt(DOOR_SWITCH_PIN),
                onDoorChangeIsr, CHANGE);
```

- **`IRAM_ATTR`** → função residente em RAM (cache flash pode estar OFF na ISR)
- **`xSemaphoreGiveFromISR`** → versão *ISR-safe* do give
- **`portYIELD_FROM_ISR`** → troca de contexto imediata se task acordou mais alta

---

# ① Interrupções — *deferred interrupt handling*

```
[Hardware fisico]                [Software]
    │
slide switch muda
    │
    ▼
ISR onDoorChangeIsr  ──── microssegundos, sem heap, sem LCD
    │
    │ libera semáforo binário
    ▼
taskDoorWatcherLoop  ──── bloqueada em xSemaphoreTake(portMAX_DELAY)
    │ acorda imediatamente
    │ debounce 50ms + leitura digital
    ▼
xQueueSend → safeEventQueue → controller despacha
```

> Padrão clássico: **ISR só sinaliza; task faz o trabalho**

---

# ② Timers / Counters <span class="points">+1,0</span>

**Dois mecanismos diferentes para propósitos diferentes:**

### A) `esp_timer` (RTC do ESP32) — `src/core/SafeController.cpp:56-79`

```cpp
esp_timer_create(&authorizedArgs, &authorizedWindowTimerHandle);
esp_timer_start_once(authorizedWindowTimerHandle, 8000 * 1000ULL);
// callback: enqueueSafeEvent(AuthorizedWindowExpired)
```
*One-shot* para janela de 8s e bloqueio de 20s

### B) LEDC (PWM hardware) — `src/hardware/Hardware.cpp:66-68`

```cpp
ESP32PWM::allocateTimer(0);
lockServo.setPeriodHertz(50);
lockServo.attach(SERVO_PIN, 500, 2400);  // pulso 500-2400µs
```
*50 Hz* para servo SG90 — usa timer dedicado do periférico LEDC

---

# ③ Multitarefa FreeRTOS <span class="points">+1,5</span>

### 6 tasks pinadas em 2 cores

| Task | Core | Prio | Função |
|---|---|---|---|
| `taskKeypadPoller` | 1 | 2 | poll keypad a cada 20ms |
| `taskDoorWatcher` | 1 | 2 | bloqueia em semáforo ISR |
| `taskAmbientLightMonitor` | 1 | 1 | poll LDR a cada 500ms |
| `taskSafeController` | 1 | **3** | consome `safeEventQueue` |
| `networkDispatch` | **0** | 1 | worker HTTP async |
| `networkWifiSupervisor` | **0** | 1 | reconecta Wi-Fi (30s) |

**Core 1 = aplicação · Core 0 = stack Wi-Fi** → reconexão não trava UI

---

# ③ FreeRTOS — código de spawn

`src/tasks/Tasks.cpp:167-188`

```cpp
xTaskCreatePinnedToCore(
    taskSafeControllerLoop,           // função
    "safeCtrl",                       // nome (debug)
    TASK_STACK_CONTROLLER_BYTES,      // 4 KB
    nullptr,                          // parâmetro
    TASK_PRIORITY_CONTROLLER,         // 3 (mais alta)
    nullptr,                          // handle
    TASK_CORE_APP                     // core 1
);
```

- **Zero `delay()`** no projeto inteiro
- Toda espera é `vTaskDelay(pdMS_TO_TICKS(x))` → cede CPU pro scheduler
- `loop()` do Arduino é suspenso com `vTaskDelay(portMAX_DELAY)`

---

# ④ Sincronização de Tasks <span class="points">+1,0</span>

### 3 primitivas, cada uma com propósito específico

**Fila `safeEventQueue` (16 slots)** — `src/tasks/Tasks.h:24-31`
```cpp
struct SafeEvent {  // tagged union — 12 bytes
  SafeEventKind kind;       // KeyPressed, DoorStateChanged, ...
  union { char keyChar; bool doorIsOpen; int lightLevel; } payload;
};
```
**5 produtores, 1 consumidor** (single-consumer pattern → sem mutex)

**Fila `outboundEventQueue` (8 slots)** — desacopla controller de rede

**Semáforo binário `doorChangeSignal`** — ISR ↔ task watcher

---

# ④ Sincronização — diagrama

```
                  safeEventQueue (FreeRTOS Queue)
                  ┌────────────────────────────┐
                  │  [evt][evt][evt][..]  16 slots│
                  └─────┬─────────────────────┘
   produtores ──────────┘                   │ único consumidor
   (5)                                       ▼
                                   taskSafeController
   ┌──────────────────────────┐              │
   │ taskKeypadPoller          │              ▼
   │ taskDoorWatcher           │     switch (kind) {
   │ taskAmbientLightMonitor   │       KeyPressed: ...
   │ esp_timer (auth)          │       DoorStateChanged: ...
   │ esp_timer (blocked)       │       AmbientLightDropped: ...
   └──────────────────────────┘     }
```

> Como só **uma task** muta o estado, *não há race condition*

---

# ⑤ Conversão AD/DA <span class="points">+0,5</span>

**ADC do LDR** — `src/hardware/Hardware.cpp:57-58, 225-228`

```cpp
analogReadResolution(12);                              // 0..4095
analogSetPinAttenuation(LIGHT_SENSOR_PIN, ADC_11db);   // 0..3.3V

int lightSensorReadBrightness() {
  int rawAdc = analogRead(LIGHT_SENSOR_PIN);
  return 4095 - rawAdc;  // inverte polaridade do sensor Wokwi
}
```

- **D34 = ADC1_CH6** → único ADC que *não conflita com Wi-Fi*
- **`ADC_11db`** → estende faixa para 0–3.3 V
- **Edge-triggered** no monitor: dispara só na transição claro→escuro
- **Threshold:** `LIGHT_DARK_THRESHOLD = 1000`

---

# ⑥ Boas Práticas <span class="points">+0,5</span>

- **Modularização em 5 camadas** com responsabilidades únicas
- **Nomes autoexplicativos** — `safeHandleAmbientLightDropped`, `isAuthorizedWindow`
- **`inline constexpr`** em `Config.h` (type-safe, melhor que `#define`)
- Comentários **só no porquê**, nunca no o quê

### Segurança aplicada

```cpp
// Comparação em tempo constante — mitiga timing attack
volatile int diff = 0;
for (size_t i = 0; i < typedLen; i++) {
  diff |= typed[i] ^ expected[i];   // sempre percorre tudo
}
return diff == 0;
```
`secureZero` da senha após validação · buffer com limite duplo

---

# ⑦ Comunicação Serial (I²C + UART) <span class="points">+1,5</span>

### I²C — LCD 16×2 (`Wire` + `LiquidCrystal_I2C`)

```cpp
static LiquidCrystal_I2C lcdScreen(0x27, 16, 2);  // endereço 0x27
Wire.begin();          // SDA=D21, SCL=D22, 100 kHz
lcdScreen.init();
lcdScreen.backlight();
```
**2 fios** em vez de 7 do HD44780 paralelo → economia de pinos

### UART — Serial Monitor (debug)

```cpp
Serial.begin(115200);   // 115200 baud, 8N1
// formato: [CAMADA] mensagem  →  [CTRL] TRAVADO
//                                  [LIGHT] CLARO -> ESCURO brilho=200/4095
```

---

# ⑧ Conectividade Wi-Fi <span class="points">+1,5</span>

`src/network/Network.cpp` · *worker assíncrono no core 0*

```
SafeController ──networkEnqueueEvent()──▶ outboundEventQueue
   (retorna em µs)                                │
                                                  ▼
                              networkDispatchTaskLoop (core 0)
                              xQueueReceive(portMAX_DELAY)
                              postEventBlocking() ── HTTPClient
                                                  │
                                                  ▼
                              POST /event Bearer token + JSON
```

**Por que async?** `http.POST` bloqueia até 3s — se rodasse no controller, LCD/servo travariam

**Supervisor de Wi-Fi:** a cada 30s reconecta se caiu

---

# Backend & SMS

### Node.js + Express em Docker — `host.wokwi.internal:3000`

```json
POST /event   Authorization: Bearer <token>
{
  "eventType": "SAFE_OPENED",
  "deviceId": "cofre-esp32-devkit",
  "attempts": 0,
  "uptimeMs": 47823
}
```

### `SMSServiceFactory` — `mock | twilio`

| eventType | mensagem |
|---|---|
| `SAFE_OPENED` | "Acesso liberado: senha correta digitada..." |
| `TOO_MANY_ATTEMPTS` | "BLOQUEADO: 3 tentativas seguidas..." |
| `LIGHT_DROP_INTRUSION` | "SUSPEITA: cofre destravado e ambiente escuro..." |

---

# Resumo da pontuação esperada

| Critério | Pts |
|---|---|
| ① Interrupções (sensor de porta + IRAM_ATTR + semáforo) | **+0,5** |
| ② Timers (esp_timer one-shot × 2 + LEDC servo) | **+1,0** |
| ③ FreeRTOS (6 tasks · 2 cores · zero `delay()`) | **+1,5** |
| ④ Sincronização (2 filas + 1 semáforo + tagged union) | **+1,0** |
| ⑤ AD/DA (ADC1_CH6 12 bits + atenuação 11dB) | **+0,5** |
| ⑥ Boas práticas (modular + constant-time + secureZero) | **+0,5** |
| ⑦ Serial (I²C LCD + UART logs) | **+1,5** |
| ⑧ Conectividade (Wi-Fi STA + worker HTTP async) | **+1,5** |
| **TOTAL** | **+8,0** |

---

<!-- _class: lead -->

# Demo ao vivo

### `1234 #` → 🔓 → 8s → 🔒

### `9999 # × 3` → ⛔ → 20s → SMS

### cofre aberto + luz cai → 🚨 → SMS

---

<!-- _class: lead -->

# Obrigado

### Perguntas?

<br>

**Repositório:** `faculdade/cofre`
**Documentação:** `docs/arquitetura-cofre.pdf`

<br>

<span class="small">Luis Felipe Sola · Mateus Gripp · EEL 7035 · 2026.1</span>
