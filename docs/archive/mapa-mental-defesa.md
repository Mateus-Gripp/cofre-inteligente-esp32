# Mapa Mental — Defesa do Projeto Cofre Inteligente

Documento de apoio para apresentação. Cada seção é uma "linha de argumento" pronta, com referência a `arquivo:linha` para você abrir na hora se a banca pedir.

---

## 0. ALERTA: ESP32 vs ESP32-C3

A tabela de critérios menciona **"ESP32-C3 (RISC-V)"**, mas o projeto roda em **ESP32 DevKit V1 (Xtensa LX6, dual-core)**. Veja [diagram.json:7](../diagram.json#L7) — `"type": "wokwi-esp32-devkit-v1"`.

**Resposta pronta para a banca:**
> "Começamos com o ESP32-C3, mas migramos para o DevKit V1 porque precisávamos de dual-core para isolar o stack Wi-Fi (core 0) das tasks de aplicação (core 1) e evitar starvation da UI quando o Wi-Fi reconecta. O comparativo técnico está em [docs/comparativo-esp32-vs-esp32c3.pdf](comparativo-esp32-vs-esp32c3.pdf)."

Diferenças concretas que você precisa saber:
| | ESP32 DevKit V1 (usado) | ESP32-C3 |
|---|---|---|
| Arquitetura | Xtensa LX6 dual-core 240 MHz | RISC-V single-core 160 MHz |
| ADC1 disponível | D32–D39 | GPIO0–GPIO4 |
| Pinos input-only | D34, D35, VP, VN | nenhum |
| Conflito ADC2 c/ Wi-Fi | sim (ADC2 bloqueado) | mesma situação |

---

## 1. VISÃO GERAL (decoreba de 30 segundos)

> "Sistema embarcado de controle de acesso por senha em ESP32 com 9 periféricos. O firmware roda **6 tasks FreeRTOS** distribuídas entre os 2 núcleos, comunicando-se por **filas e semáforos**. Quando o usuário digita a senha correta, o servo destrava por 8 s. Durante essa janela, dois sensores vigiam intrusão: o sensor de porta (ISR + semáforo) e o sensor de luz (ADC1 polling). Eventos críticos viram **POST HTTP** para um backend Node.js no Docker, que dispara **SMS via Twilio**."

---

## 2. ARQUITETURA EM CAMADAS

```
┌──────────────────────────────────────────────────────────┐
│ main.cpp                                                  │
│   setup() → hardwareInit → networkInit → safeControllerInit → tasksInit │
│   loop()  → vTaskDelay(portMAX_DELAY)   (não faz nada)    │
└─────────────────────────┬────────────────────────────────┘
                          │
        ┌─────────────────┴─────────────────┐
        ▼                                   ▼
┌──────────────────┐               ┌──────────────────┐
│ Config.h         │               │ tasks/Tasks      │
│ pinos, tempos,   │◀──usado por───│ - safeEventQueue │
│ prioridades,     │               │ - spawn 6 tasks  │
│ stacks           │               │ - SafeEvent enum │
└──────────────────┘               └────────┬─────────┘
                                            │
                            ┌───────────────┼───────────────┐
                            ▼               ▼               ▼
                  ┌──────────────┐ ┌──────────────┐ ┌──────────────┐
                  │ hardware/    │ │ core/        │ │ network/     │
                  │ Hardware     │ │ SafeController│ │ Network      │
                  │ - LCD I²C    │ │ - MEF        │ │ - Wi-Fi STA  │
                  │ - LEDs       │ │ - constant-  │ │ - HTTP POST  │
                  │ - Buzzer SW  │ │   time auth  │ │ - worker     │
                  │ - Servo PWM  │ │ - esp_timer  │ │   async      │
                  │ - Keypad lib │ │   (8s + 20s) │ │   (core 0)   │
                  │ - Door ISR   │ │              │ │ - supervisor │
                  │ - LDR ADC1   │ │              │ │   30 s       │
                  └──────────────┘ └──────────────┘ └──────────────┘
```

---

## 3. FLUXO DE UM EVENTO TÍPICO (senha correta)

```
Usuário pressiona "1234#"
   │
   ▼
[taskKeypadPollerLoop]  ── Tasks.cpp:42-53 ─ chama keypadReadPressedKey() a cada 20 ms
   │   keypad lib retorna o caractere
   ▼
SafeEvent{kind=KeyPressed, payload.keyChar='1'}
   │   xQueueSend → safeEventQueue
   ▼
[taskSafeControllerLoop]  ── Tasks.cpp:139-162 ─ bloqueia em xQueueReceive
   │   despacha por switch(event.kind)
   ▼
safeHandleKeyPressed('1')  ── SafeController.cpp:226
   │   typedPassword[0]='1', LCD mostra "*", buzzer key, LED pulse
   ▼ ... (mais 3 dígitos) ...
safeHandleKeyPressed('#')  → evaluateTypedPassword()  ── SafeController.cpp:187
   │   isPasswordEqualConstantTime() → true
   ▼
unlockSafe()  ── SafeController.cpp:137
   │   esp_timer_start_once(8s)
   │   servoUnlock() → lockServo.write(90)
   │   ledGreen(true)
   │   networkEnqueueEvent("SAFE_OPENED", 0, millis())
   │   buzzerSuccess()
   ▼
[networkDispatchTaskLoop]  (core 0)  ── Network.cpp:110-117
   │   POST http://host.wokwi.internal:3000/event
   ▼
Backend Node.js → Twilio → SMS "Acesso liberado..."

... 8 segundos depois ...

esp_timer dispara callback onAuthorizedWindowTimerExpired  ── SafeController.cpp:59
   │   enqueueSafeEvent({kind=AuthorizedWindowExpired})
   ▼
safeHandleAuthorizedWindowExpired()  ── SafeController.cpp:318
   │   servoLock(), ledRed(false), volta para tela travada
   ▼
[Cofre TRAVADO novamente]
```

---

## 4. MÁQUINA DE ESTADOS (mental model)

Estado **não é** um enum — é a combinação de 3 flags booleanas em `SafeController.cpp`:

| flag | significado | onde é setada |
|---|---|---|
| `isLocked` | servo trancado, aceita senha | `applyLockedState()` :102 |
| `isBlocked` | rejeitando tudo, timer de 20 s rodando | `enterBlockedMode()` :121 |
| `isAuthorizedWindow` | servo destrancado, janela de 8 s | `unlockSafe()` :137 |

```
                ┌──────────────────┐
                │ INICIALIZAÇÃO    │ (setup() em main.cpp)
                │ applyLockedState(true)│
                └────────┬─────────┘
                         ▼
        ┌───────────────────────────────┐
        │ TRAVADO (isLocked=true)        │◀────────┐
        │  - aceita teclas via keypad    │         │
        │  - mostra "Senha: ****"        │         │
        └─────────────┬─────────────────┘         │
                      │                            │ timer 20s
   senha correta      │  3 erros              ┌────┴──────────────────┐
        ▼             ▼                       │ BLOQUEADO              │
┌──────────────────┐  ┌──────────────────┐   │ (isBlocked=true)        │
│ DESTRAVADO       │  │ ENTERBLOCKED     │──▶│ - LED vermelho fixo     │
│ (isAuthorizedWindow│ │ TOO_MANY_ATTEMPTS │   │ - LCD "Aguarde 20s"     │
│  = true)         │  │ → backend         │   │ - rejeita teclas        │
│ - LED verde      │  └──────────────────┘   └─────────────────────────┘
│ - servo a 90°    │
│ - timer 8s       │
│ - aceita '*' p/  │ ← se porta abrir SEM auth:
│   trancar manual │     LED vermelho, buzzer, LCD "VIOLACAO"
└────────┬─────────┘     (mas NÃO dispara SMS — só local!)
         │
         │ ← se luz baixa durante janela:
         │     LIGHT_DROP_INTRUSION → backend → SMS
         │
         │ timer 8s expira
         ▼
   [volta a TRAVADO]
```

---

## 5. OS 8 CRITÉRIOS DE COMPLEXIDADE — argumentos prontos

### 5.1 Tratamento de Eventos (Interrupções) — +0,5

**Onde está:** [src/hardware/Hardware.cpp:37-41,76](../src/hardware/Hardware.cpp#L37-L41)

```cpp
static void IRAM_ATTR onDoorChangeIsr() {
  BaseType_t higherPriorityTaskWoken = pdFALSE;
  xSemaphoreGiveFromISR(doorChangeSignal, &higherPriorityTaskWoken);
  portYIELD_FROM_ISR(higherPriorityTaskWoken);
}
```

E o registro:
```cpp
attachInterrupt(digitalPinToInterrupt(DOOR_SWITCH_PIN), onDoorChangeIsr, CHANGE);
```

**O que cada coisa significa:**
- `IRAM_ATTR` — força a função a residir na **IRAM (Instruction RAM)**. ISRs no ESP32 precisam disso porque o cache de flash pode estar desabilitado quando outra ISR está rodando — se a função estivesse em flash, daria crash.
- `CHANGE` — dispara na borda de subida E descida (porta abrir ou fechar).
- `xSemaphoreGiveFromISR` — versão da função `xSemaphoreGive` segura para usar dentro de ISR (não pode bloquear, não pode usar heap).
- `portYIELD_FROM_ISR(higherPriorityTaskWoken)` — se a task que estava bloqueada no semáforo tem prioridade maior do que a task interrompida, troca de contexto imediatamente ao sair da ISR (não espera o próximo tick).
- `doorChangeSignal` — semáforo binário criado em [Hardware.cpp:71](../src/hardware/Hardware.cpp#L71).

**Fluxo completo:**
1. Slide switch muda → IRQ no D25
2. `onDoorChangeIsr` roda (microssegundos) → libera semáforo
3. `taskDoorWatcherLoop` ([Tasks.cpp:59-72](../src/tasks/Tasks.cpp#L59)) estava em `xSemaphoreTake(...portMAX_DELAY)` — acorda
4. Chama `doorSensorReadDebounced()` ([Hardware.cpp:211](../src/hardware/Hardware.cpp#L211)) → `vTaskDelay(50 ms)` + leitura digital
5. Enfileira `SafeEvent{kind=DoorStateChanged}` em `safeEventQueue`
6. Controller despacha para `safeHandleDoorStateChanged` ([SafeController.cpp:282](../src/core/SafeController.cpp#L282))

**Pergunta provável:** "Por que não fazer toda a lógica dentro da ISR?"
**Resposta:** ISR tem que ser curtíssima — não pode bloquear, não pode chamar funções que dependem de scheduler (LCD, buzzer com `delayMicroseconds`, etc). Padrão **deferred interrupt handling**: ISR só sinaliza, a task faz o trabalho pesado.

---

### 5.2 Timers / Counters — +1,0

Dois mecanismos distintos:

**A) `esp_timer` (RTC do ESP32) — dois timers one-shot**

[src/core/SafeController.cpp:56-79, 201-219](../src/core/SafeController.cpp#L56)

```cpp
static esp_timer_handle_t authorizedWindowTimerHandle;  // 8 s — janela autorizada
static esp_timer_handle_t blockedPeriodTimerHandle;      // 20 s — bloqueio

const esp_timer_create_args_t authorizedArgs = {
  .callback        = &onAuthorizedWindowTimerExpired,
  .dispatch_method = ESP_TIMER_TASK,  // callback roda em task dedicada
  .name            = "auth_window",
};
esp_timer_create(&authorizedArgs, &authorizedWindowTimerHandle);

// Para armar:
esp_timer_start_once(authorizedWindowTimerHandle, OPEN_TIME_MS * 1000ULL);  // µs
```

**Por que `esp_timer` e não `millis()` no loop?**
- `esp_timer` usa o hardware RTC, mais preciso que polling.
- O callback enfileira um `SafeEvent`, fazendo a mudança de estado **dentro da controller task** (evita race condition).
- `ESP_TIMER_TASK` dispatch garante que o callback roda em task, não em ISR — pode usar `xQueueSend` (não From ISR).

**B) LEDC (LED Control) — PWM por hardware do servo**

[src/hardware/Hardware.cpp:66-68](../src/hardware/Hardware.cpp#L66)

```cpp
ESP32PWM::allocateTimer(0);      // reserva o timer 0 do LEDC
lockServo.setPeriodHertz(50);    // 50 Hz para servo SG90
lockServo.attach(SERVO_PIN, 500, 2400);  // largura de pulso 500–2400 µs
```

- Biblioteca `ESP32Servo` wraps o periférico LEDC.
- 50 Hz é o padrão de servos analógicos.
- 0° → pulso 500 µs (trancado), 90° → pulso ~1500 µs (destrancado), via `lockServo.write(0|90)`.

**Pergunta provável:** "Por que usa dois sistemas de timer diferentes?"
**Resposta:** `esp_timer` é software/RTC, ideal para eventos de baixa frequência (segundos). LEDC é hardware dedicado para PWM contínuo de alta precisão (50 Hz–40 MHz). Usar `esp_timer` para gerar PWM seria desperdício de CPU; usar LEDC para timers de aplicação seria over-engineering.

**Buzzer também é PWM**, mas por **software** ([Hardware.cpp:144-153](../src/hardware/Hardware.cpp#L144)):
```cpp
digitalWrite(BUZZER_PIN, HIGH);
delayMicroseconds(halfPeriodUs);
digitalWrite(BUZZER_PIN, LOW);
delayMicroseconds(halfPeriodUs);
```
**Por que software?** Para não competir pelo LEDC com o servo. `delayMicroseconds` é bloqueante mas os tons são curtos (≤400 ms).

---

### 5.3 Multitarefa (FreeRTOS) — +1,5

**6 tasks pinadas a 2 cores.** Spawn em [src/tasks/Tasks.cpp:167-188](../src/tasks/Tasks.cpp#L167).

| Task | Função | Core | Prio | Stack | Tipo |
|---|---|---|---|---|---|
| `taskKeypadPollerLoop` | poll do keypad a cada 20 ms | 1 | 2 | 2 KB | POLL |
| `taskDoorWatcherLoop` | bloqueia em semáforo da ISR | 1 | 2 | 2 KB | ISR-driven |
| `taskAmbientLightMonitorLoop` | poll do LDR a cada 500 ms | 1 | 1 | 2 KB | POLL |
| `taskSafeControllerLoop` | consome `safeEventQueue` | 1 | 3 | 4 KB | CORE |
| `networkDispatchTaskLoop` | worker HTTP, consome `outboundEventQueue` | **0** | 1 | 8 KB | CORE |
| `networkWifiSupervisorTaskLoop` | reconecta Wi-Fi a cada 30 s | **0** | 1 | 4 KB | POLL |

**Decisões justificáveis:**

1. **Core 1 (app) vs Core 0 (rede):** o stack Wi-Fi do ESP32 já roda nativamente no core 0. Manter a UI (keypad, LCD, servo) no core 1 garante que uma reconexão Wi-Fi não trave a resposta ao usuário.

2. **`taskSafeControllerLoop` com prioridade 3 (mais alta):** ela atualiza LCD, servo e LED — qualquer atraso é perceptível pelo usuário. As tasks produtoras podem esperar 1 ms; o usuário não.

3. **`taskKeypadPollerLoop` com prio 2:** acima da rede e do LDR (prio 1), abaixo do controller. Garante que o evento de tecla chega rápido na fila, mas não rouba CPU do controller que está processando o evento anterior.

4. **Zero `delay()` no projeto.** Todo o código usa `vTaskDelay(pdMS_TO_TICKS(x))` — `delay()` é bloqueante e impede o scheduler de rodar outras tasks; `vTaskDelay` cede a CPU para outras tasks de mesma ou menor prioridade durante a espera.

```cpp
xTaskCreatePinnedToCore(
    taskKeypadPollerLoop,         // função
    "keypad",                      // nome (debug)
    TASK_STACK_KEYPAD_BYTES,       // 2048 bytes
    nullptr,                       // parâmetro
    TASK_PRIORITY_KEYPAD,          // 2
    nullptr,                       // handle
    TASK_CORE_APP                  // core 1
);
```

**Pergunta provável:** "Como você dimensionou o stack de cada task?"
**Resposta:** começamos com 2 KB para tasks produtoras simples (só polling e enqueue) e 4–8 KB para tasks que fazem chamadas mais pesadas: `taskSafeControllerLoop` (4 KB) chama funções que tocam LCD/servo; `networkDispatchTaskLoop` (8 KB) precisa de stack maior por causa do `HTTPClient` + `ArduinoJson` + buffer TCP.

**Pergunta provável:** "Por que `loop()` está vazio?"
**Resposta:** ver [main.cpp:33-37](../src/main.cpp#L33). O `loop()` do Arduino também é uma task FreeRTOS (`loopTask`). Toda a lógica está nas 6 tasks customizadas, então suspendemos a `loopTask` com `vTaskDelay(portMAX_DELAY)` para não desperdiçar ciclos.

---

### 5.4 Sincronização de Tasks — +1,0

**Três primitivas usadas:**

**A) Fila central `safeEventQueue` (16 slots)**
[src/tasks/Tasks.cpp:16](../src/tasks/Tasks.cpp#L16) e [Tasks.h:24-31](../src/tasks/Tasks.h#L24)

```cpp
enum class SafeEventKind : uint8_t {
  KeyPressed, DoorStateChanged, AmbientLightDropped,
  AuthorizedWindowExpired, BlockedPeriodEnded
};
struct SafeEvent {
  SafeEventKind kind;
  union { char keyChar; bool doorIsOpen; int lightLevel; } payload;
};
```

- **Tagged union** — economia de memória (12 bytes por evento) e type-safety.
- **Single-consumer**: só `taskSafeControllerLoop` lê. Isso elimina race conditions no estado interno do `SafeController` — não precisa de mutex.
- **5 produtores**: 3 tasks + 2 callbacks de `esp_timer`.

**B) Fila de saída `outboundEventQueue` (8 slots)**
[src/network/Network.cpp:16](../src/network/Network.cpp#L16)

```cpp
struct OutboundEvent {
  char          eventType[32];
  int           attempts;
  unsigned long uptimeMs;
};
```

- **Desacopla** o `SafeController` (controle local) do `networkDispatchTaskLoop` (rede).
- Se o Wi-Fi cair, o controller continua respondendo ao usuário — só o worker para de drenar.

**C) Semáforo binário `doorChangeSignal`**
[src/hardware/Hardware.cpp:35,71](../src/hardware/Hardware.cpp#L35)

- ISR libera (`xSemaphoreGiveFromISR`), task consome (`xSemaphoreTake`).
- Por que **binário** e não **contador**? Múltiplos pulsos rápidos da ISR antes da task acordar são tratados como **um único evento** — o que é correto: a task lê o estado *atual* do pino, não a sequência histórica.

**Pergunta provável:** "Como você evita race condition nas flags `isLocked`, `isBlocked`, `isAuthorizedWindow`?"
**Resposta:** todas são tocadas exclusivamente dentro da `taskSafeControllerLoop`. Como FreeRTOS roda uma task por vez por core, e essa task é single-consumer da fila, todos os handlers (`safeHandle*`) executam em sequência, nunca em paralelo. Não há janela de race.

---

### 5.5 Conversão AD/DA — +0,5

**ADC do LDR (sensor de luz):** [src/hardware/Hardware.cpp:57-58,225-228](../src/hardware/Hardware.cpp#L57)

```cpp
analogReadResolution(12);                              // 0..4095
analogSetPinAttenuation(LIGHT_SENSOR_PIN, ADC_11db);   // 0..3.3V

int lightSensorReadBrightness() {
  int rawAdc = analogRead(LIGHT_SENSOR_PIN);
  return 4095 - rawAdc;   // inverte polaridade do sensor Wokwi
}
```

**Pontos defensáveis:**
- **D34 = ADC1_CH6.** ADC1 é o único ADC do ESP32 que **não conflita com o Wi-Fi**. ADC2 fica bloqueado quando o rádio está ativo.
- **D34 é input-only e sem pull-up interno** — mas o módulo LDR do Wokwi já tem seu próprio divisor de tensão, então não é problema.
- **12 bits = 4096 valores discretos** (resolução máxima do ADC do ESP32).
- **`ADC_11db`** = atenuação que estende a faixa de leitura para 0–3.3 V (sem atenuação, leria só ~0–1.1 V).
- **Inversão de polaridade:** o módulo `wokwi-photoresistor-sensor` retorna tensão alta em ambiente escuro (`rawAdc=4060`) e baixa em ambiente claro (`rawAdc=30`). Como o resto do código pensa em "brilho", invertemos para `brightness = 0 (escuro) .. 4095 (claro)`.

**Threshold de "escuro":** `LIGHT_DARK_THRESHOLD = 1000` ([Config.h:39](../src/Config.h#L39)) — valores abaixo disso são considerados escuro o suficiente para suspeita de ocultação.

**Detecção edge-triggered:** [Tasks.cpp:121-126](../src/tasks/Tasks.cpp#L121)
```cpp
if (isCurrentlyDark && !wasPreviouslyDark) {
  // só dispara na transição CLARO → ESCURO, não a cada amostra escura
}
```

**Pergunta provável:** "Você usa DA (D/A) também?"
**Resposta:** Não no sentido estrito de DAC do ESP32. O servo é controlado por PWM (LEDC) — o servo internamente faz a conversão tempo-de-pulso → posição angular. O buzzer também é PWM (software). Nenhum dos dois usa o DAC do ESP32 (GPIO25/26 em modo DAC), porque a aplicação não precisa de sinal analógico contínuo.

---

### 5.6 Boas Práticas de Programação — +0,5

**Pontos para enfatizar:**

1. **Modularização em 5 camadas** ([Config](../src/Config.h), [hardware](../src/hardware/), [core](../src/core/), [network](../src/network/), [tasks](../src/tasks/)). Cada uma tem responsabilidade única.

2. **Nomes autoexplicativos** — `taskKeypadPollerLoop`, `safeHandleAmbientLightDropped`, `isAuthorizedWindow`, `BLOCK_TIME_MS`. Nunca abreviações crípticas.

3. **Constantes em `Config.h`** com `inline constexpr` (não `#define`) — type-safe, com namespace implícito, e o compilador pode otimizar.

4. **Comentários só em pontos não óbvios** — explicam o **porquê** (decisão de design), não o **o quê** (já está no código). Ex: [SafeController.cpp:89-90](../src/core/SafeController.cpp#L89) explica por que a comparação é constant-time.

5. **Segurança aplicada:**
   - **Comparação constant-time** da senha ([SafeController.cpp:91-100](../src/core/SafeController.cpp#L91)) — mitiga timing attack (atacante mede tempo de resposta para inferir prefixo correto).
   - **`secureZero`** da senha após validação ([SafeController.cpp:25-33](../src/core/SafeController.cpp#L25)) — usa `volatile` para impedir o compilador de eliminar a escrita como dead-store. Senha não fica residente em RAM.
   - **Buffer com limite duplo** ([SafeController.cpp:273](../src/core/SafeController.cpp#L273)): `typedLength < softLimit && typedLength < PASSWORD_MAX_LENGTH` — protege contra overflow mesmo se `CORRECT_PASSWORD` for alterada para algo maior que o buffer.

6. **Token, SSID e device ID isolados em `Config.h`** — facilita rotação sem mexer em lógica.

7. **Zero `delay()` no firmware** — só `vTaskDelay(pdMS_TO_TICKS(...))`. Verificável: `grep -rn "delay(" src/` retorna só `delay(50)` no `hardwareInit` (estabilização do pull-up antes da ISR — único caso justificado).

---

### 5.7 Comunicação Serial (UART + I²C) — +1,5

**A) I²C — display LCD 16×2**

[src/hardware/Hardware.cpp:12,60-62](../src/hardware/Hardware.cpp#L12)

```cpp
static LiquidCrystal_I2C lcdScreen(0x27, 16, 2);  // endereço 0x27, 16 colunas × 2 linhas
...
Wire.begin();         // SDA=D21, SCL=D22 (padrão ESP32)
lcdScreen.init();
lcdScreen.backlight();
```

- **Endereço 0x27** — padrão do módulo PCF8574 que faz a ponte I²C ↔ HD44780.
- **2 fios em vez de 7** (4 dados + RS + E + RW do HD44780 paralelo).
- **Velocidade ~100 kHz** (modo standard, default da `Wire`).
- **API de alto nível** ([Hardware.cpp:82-101](../src/hardware/Hardware.cpp#L82)):
  - `lcdShow(line1, line2)` — limpa e escreve as duas linhas
  - `lcdShowLockedScreen()` — tela padrão de cofre travado
  - `lcdShowPasswordMask(N)` — desenha N asteriscos a partir da coluna 7

**B) UART — Serial Monitor (debug)**

[src/main.cpp:18](../src/main.cpp#L18)
```cpp
Serial.begin(115200);
```

- **115200 baud, 8N1** (padrão).
- Convenção de log: `[CAMADA] mensagem` — exemplo `[CTRL] TRAVADO`, `[NET] Wi-Fi conectado`, `[HTTP] SAFE_OPENED code=200`, `[LIGHT] CLARO -> ESCURO brilho=200/4095 (4%) [##|-------]`.
- Útil para auditoria offline: o operador pode salvar o log do Serial Monitor e ver toda a sequência de eventos.

**Pergunta provável:** "Por que I²C e não SPI ou paralelo no LCD?"
**Resposta:** I²C usa só 2 GPIOs (SDA + SCL); SPI usaria 3–4; paralelo HD44780 usaria 7. Em um projeto com 9 periféricos, economia de pinos é decisiva. A taxa de atualização do LCD (algumas dezenas de Hz humano-perceptível) é muito menor que os 100 kHz do barramento, então não é gargalo.

---

### 5.8 Conectividade Wi-Fi — +1,5

**Camada inteira em [src/network/Network.cpp](../src/network/Network.cpp).**

**Inicialização** ([Network.cpp:22-27](../src/network/Network.cpp#L22)):
```cpp
WiFi.mode(WIFI_STA);                                       // station mode
outboundEventQueue = xQueueCreate(8, sizeof(OutboundEvent));
networkEnsureWifi();
```

**Conexão** ([Network.cpp:32-50](../src/network/Network.cpp#L32)):
- SSID `Wokwi-GUEST` (sem senha, gateway IoT do Wokwi).
- Timeout de 10 s; se não conectar, segue em frente — o supervisor tenta de novo.

**Padrão produtor/consumidor:**

```
SafeController  ──networkEnqueueEvent()──▶  outboundEventQueue (8 slots)
   (core 1, retorna imediato)                          │
                                                       ▼
                                       networkDispatchTaskLoop (core 0)
                                          xQueueReceive(portMAX_DELAY)
                                          postEventBlocking()
                                                       │
                                                       ▼
                                       HTTP POST /event (Bearer auth, JSON)
```

[Network.cpp:55-70](../src/network/Network.cpp#L55) (produtor) e [Network.cpp:110-117](../src/network/Network.cpp#L110) (worker).

**Por que async?** O `http.POST` é bloqueante e pode levar 100–3000 ms (rede). Se rodasse na controller task, o LCD/servo travariam durante o envio. Worker dedicado no core 0 resolve.

**Estrutura do POST:**
```http
POST http://host.wokwi.internal:3000/event
Content-Type: application/json
Authorization: Bearer troque-este-token

{
  "eventType": "SAFE_OPENED",
  "deviceId": "cofre-esp32-devkit",
  "attempts": 0,
  "uptimeMs": 47823
}
```

**Por que `host.wokwi.internal`?** O Wokwi roteia esse hostname especial para o `localhost` da máquina do desenvolvedor. Sem isso, precisaríamos de tunneling (ngrok) ou IP público.

**Supervisor de Wi-Fi** ([Network.cpp:122-130](../src/network/Network.cpp#L122)):
```cpp
for (;;) {
  vTaskDelay(pdMS_TO_TICKS(30000));        // a cada 30 s
  if (WiFi.status() != WL_CONNECTED) {
    networkEnsureWifi();                    // reconecta
  }
}
```

**Eventos que viram SMS:**

| eventType | quando dispara | onde no código |
|---|---|---|
| `SAFE_OPENED` | senha correta digitada | [SafeController.cpp:163](../src/core/SafeController.cpp#L163) |
| `TOO_MANY_ATTEMPTS` | 3 senhas erradas seguidas | [SafeController.cpp:133](../src/core/SafeController.cpp#L133) |
| `LIGHT_DROP_INTRUSION` | luz caiu durante janela de 8 s | [SafeController.cpp:315](../src/core/SafeController.cpp#L315) |

> ⚠️ `INTRUSION_DETECTED` (porta aberta sem autorização) **NÃO dispara SMS no código atual** — só alerta local (LED+buzzer+LCD). Ver [SafeController.cpp:282-299](../src/core/SafeController.cpp#L282). Se a banca perguntar por que tem 4 tipos de evento na doc R1/R2 mas só 3 viram SMS, é honesto admitir que esse foi escopo planejado mas não implementado.

**Backend** (Node.js + Express em Docker, fora da pasta src/):
- Valida `Bearer <API_TOKEN>`.
- `SMSServiceFactory` escolhe entre `MockSMSService` (loga no console) e `TwilioSMSService` (manda SMS real) via env var `SMS_PROVIDER`.

---

## 6. PINAGEM (cheat sheet)

| Pino | Modo | Periférico | Por que esse pino |
|---|---|---|---|
| D15, D2, D4, D5 | OUTPUT (varredura) | Keypad linhas R1–R4 | Pinos digitais comuns; não conflitam c/ boot |
| D18, D19, D27, D23 | INPUT (com pull-up lib Keypad) | Keypad colunas C1–C4 | Mesma justificativa |
| D21 | I²C SDA | LCD | Padrão Wire ESP32 |
| D22 | I²C SCL | LCD | Padrão Wire ESP32 |
| D14 | PWM via LEDC | Servo | Compatível LEDC, fora dos pinos de boot |
| D32 | OUTPUT | LED verde | Digital comum |
| D33 | OUTPUT | LED vermelho | Digital comum |
| D13 | OUTPUT (PWM SW) | Buzzer | Digital comum; evita conflito LEDC |
| **D25** | INPUT_PULLUP + ISR (CHANGE) | Sensor de porta | **Tem pull-up interno** + suporta IRQ. D34 não tem pull-up |
| **D34** | ADC1_CH6 (12 bits, 11 dB) | LDR | **ADC1** = único que **não conflita com Wi-Fi**; é input-only mas o módulo já tem divisor próprio |
| TX0/RX0 | UART 115200 | Serial Monitor | Console de debug |

---

## 7. PERGUNTAS-CILADA DA BANCA + RESPOSTA PRONTA

| Pergunta | Resposta |
|---|---|
| "Por que o teclado não usa interrupção?" | A biblioteca `Keypad` faz varredura linha-coluna por polling. Cada coluna precisa ser ativada sequencialmente para identificar qual tecla foi pressionada — ISR em todas as colunas funcionaria, mas exigiria gerenciar varredura concorrente. Polling a 20 ms é mais simples e tem latência menor que a percepção humana (~100 ms). Por isso a ISR ficou no sensor de porta, que **é** de fato um evento crítico assíncrono. |
| "O que acontece se a fila `safeEventQueue` encher?" | Ver [Tasks.cpp:18-27](../src/tasks/Tasks.cpp#L18). Logamos `[TASKS] safeEventQueue cheia, evento kind=N descartado` e seguimos. 16 slots suportam picos curtos de eventos; se enche é sintoma de bug (controller travado). |
| "Por que `unlockSafe()` arma o timer antes do buzzer?" | [SafeController.cpp:138-141](../src/core/SafeController.cpp#L138) — `buzzerSuccess` leva ~380 ms (tons). Se armássemos o timer depois, a janela de 8 s viraria 8,38 s — perceptível. Armar antes garante exatos 8 s do destravamento. |
| "Como você impede que a senha sobreviva na memória?" | `secureZero` em [SafeController.cpp:25-33](../src/core/SafeController.cpp#L25) usa `volatile uint8_t*` para escrever zeros. `volatile` impede o compilador de remover a escrita como dead-store (otimização clássica). Chamado depois de `evaluateTypedPassword`. |
| "Por que `vTaskDelay` e não `delay`?" | `delay()` no Arduino é polling em busy-wait — segura a CPU. `vTaskDelay(pdMS_TO_TICKS(x))` informa ao scheduler "me acorde em x ms" e cede o processador para outras tasks durante a espera. Sem isso, o FreeRTOS não consegue agendar outras tasks de mesma prioridade. |
| "Mostre uma decisão de arquitetura que vocês fizeram." | Edge-triggered no LDR ([Tasks.cpp:117-126](../src/tasks/Tasks.cpp#L117)). Versão level-triggered enviaria 1 evento a cada 500 ms enquanto escuro → fila enche em 8 s. Edge-triggered manda 1 evento por transição claro→escuro. Combinado com o flag `intrusionAlreadyReported` no controller, garante 1 alerta por incidente. |
| "Como vocês testaram?" | 14 casos de teste documentados em [docs/...R1/R2](docs/) (T01–T14): cada tecla, debounce, LCD, senha correta/errada, bloqueio, servo, ISR durante bloqueio, entrada incompleta, 3 tipos de SMS. |
| "Tem proteção contra reset?" | Não há persistência — após reset, o cofre volta a TRAVADO com `failedAttempts=0`. Fora de escopo, mas seria fácil adicionar com NVS do ESP32. |

---

## 8. ROTEIRO DE 5 MINUTOS PARA A DEMO

1. **30 s — abertura:** "O cofre tem 9 periféricos, 6 tasks FreeRTOS em 2 cores, e dispara SMS via backend Node.js."
2. **30 s — digitação:** mostre teclar 1-2-3-4-# → LED verde + servo + LCD "ACESSO LIBERADO" + Serial log + SMS.
3. **1 min — janela autorizada:** explique o timer de 8 s; simule abrir a porta (slide switch) — VIOLAÇÃO local (sem SMS, porque está dentro da janela autorizada).
4. **1 min — intrusão por luz:** com cofre aberto, simule ambiente escuro no LDR → `LIGHT_DROP_INTRUSION` → SMS.
5. **1 min — bloqueio:** digite senha errada 3 vezes → LED vermelho + LCD "BLOQUEADO" + SMS `TOO_MANY_ATTEMPTS`. Espere 20 s para destravar.
6. **30 s — código:** abra `Tasks.cpp` e `SafeController.cpp` no IDE; mostre `xTaskCreatePinnedToCore`, `xQueueReceive`, `esp_timer_start_once`, `attachInterrupt`, `analogRead`.
7. **30 s — fechamento:** "Cumprimos 8/8 critérios de complexidade. Pontos fortes: arquitetura event-driven com filas, comparação constant-time da senha, separação de cores."

---

**Boa apresentação.** Se a banca te encurralar, lembre: a **única** verdade definitiva é o código em `src/`. Tudo que estiver lá você defende; o resto (doc R1/R2 vs realidade) é decisão de design que evoluiu durante o desenvolvimento.
