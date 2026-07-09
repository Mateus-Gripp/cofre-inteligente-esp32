# Periféricos: Teclado Matricial, LCD I²C e Sensor de Luz

Documento técnico detalhando os três periféricos de entrada/saída principais do cofre. Para cada um: pinagem, conexão física, protocolo, bibliotecas, fluxo no firmware e referência ao código real.

---

## Mapa rápido dos 3 periféricos

| Periférico | Pinos ESP32 | Protocolo | Tipo | Função no projeto |
|---|---|---|---|---|
| **Keypad 4×4** | D15, D2, D4, D5 (linhas) <br> D18, D19, D27, D23 (colunas) | GPIO digital (varredura matricial) | Entrada | Captura da senha |
| **LCD 16×2** | D21 (SDA) <br> D22 (SCL) | I²C @ 100 kHz, endereço 0x27 | Saída | Feedback visual (estado, senha, alertas) |
| **LDR (sensor de luz)** | D34 (AO) | ADC1_CH6 @ 12 bits | Entrada (analógica) | Detectar ambiente escuro durante janela autorizada |

---

# 1. TECLADO MATRICIAL 4×4

## 1.1 Conexão física (diagram.json)

```
                    ┌─────────────────────────┐
                    │  Membrane Keypad 4x4    │
                    │  ┌───┬───┬───┬───┐      │
                    │  │ 1 │ 2 │ 3 │ A │      │  R1 ───────▶ ESP32 D15
                    │  ├───┼───┼───┼───┤      │
                    │  │ 4 │ 5 │ 6 │ B │      │  R2 ───────▶ ESP32 D2
                    │  ├───┼───┼───┼───┤      │
                    │  │ 7 │ 8 │ 9 │ C │      │  R3 ───────▶ ESP32 D4
                    │  ├───┼───┼───┼───┤      │
                    │  │ * │ 0 │ # │ D │      │  R4 ───────▶ ESP32 D5
                    │  └─┬─┴─┬─┴─┬─┴─┬─┘      │
                    │    C1  C2  C3  C4       │
                    │    │   │   │   │        │
                    └────┼───┼───┼───┼────────┘
                         ▼   ▼   ▼   ▼
                        D18 D19 D27 D23
                        (ESP32)
```

**Conexões em `diagram.json`** ([diagram.json:88-95](../diagram.json#L88-L95)):
```json
[ "esp:D15", "keypad1:R1", "green", ... ],
[ "esp:D2",  "keypad1:R2", "green", ... ],
[ "esp:D4",  "keypad1:R3", "green", ... ],
[ "esp:D5",  "keypad1:R4", "green", ... ],
[ "esp:D18", "keypad1:C1", "blue",  ... ],
[ "esp:D19", "keypad1:C2", "blue",  ... ],
[ "esp:D27", "keypad1:C3", "blue",  ... ],
[ "esp:D23", "keypad1:C4", "blue",  ... ],
```

Verdes = linhas (controladas pelo MCU), azuis = colunas (lidas pelo MCU). **Não há resistor externo** — a biblioteca usa pull-up interno do ESP32.

## 1.2 Como a varredura matricial funciona

Um teclado matricial 4×4 tem **16 teclas** mas só **8 fios**. O segredo é a varredura sequencial:

```
Estado de repouso (nenhuma tecla pressionada):
   - Todas as linhas R1-R4: HIGH
   - Todas as colunas C1-C4: HIGH (pull-up interno)

Varredura:
  Para cada linha Rn (n = 1..4):
    1. Coloca Rn em LOW, mantém as outras 3 em HIGH
    2. Lê C1, C2, C3, C4
    3. Se alguma coluna leu LOW → tecla pressionada em (Rn, Cm)
    4. Restaura Rn = HIGH

Exemplo: tecla '5' (linha 2, coluna 2)
   ESP32 puxa D2 (R2) para LOW
   ESP32 lê D19 (C2) → LOW (porque a tecla 5 fechou o curto)
   Biblioteca traduz (R2, C2) → '5'
```

A biblioteca `Keypad` faz essa varredura toda vez que `getKey()` é chamado.

## 1.3 Configuração no código

**Layout das teclas** — [src/hardware/Hardware.cpp:15-25](../src/hardware/Hardware.cpp#L15-L25):

```cpp
static char keypadKeyLayout[KEYPAD_ROWS][KEYPAD_COLS] = {
  {'1', '2', '3', 'A'},
  {'4', '5', '6', 'B'},
  {'7', '8', '9', 'C'},   // tecla C usada como BACKSPACE
  {'*', '0', '#', 'D'}    // * = limpa, # = confirma
};

static byte keypadRowPins[KEYPAD_ROWS] = {15, 2, 4, 5};
static byte keypadColPins[KEYPAD_COLS] = {18, 19, 27, 23};

static Keypad keypadDriver = Keypad(makeKeymap(keypadKeyLayout),
                                    keypadRowPins, keypadColPins,
                                    KEYPAD_ROWS, KEYPAD_COLS);
```

**Constantes** — [src/Config.h:54-55](../src/Config.h#L54-L55):
```cpp
inline constexpr byte KEYPAD_ROWS = 4;
inline constexpr byte KEYPAD_COLS = 4;
inline constexpr TickType_t KEYPAD_POLL_PERIOD_TICKS = pdMS_TO_TICKS(20);
```

**Função de leitura** — [src/hardware/Hardware.cpp:196-198](../src/hardware/Hardware.cpp#L196-L198):
```cpp
char keypadReadPressedKey() {
  return keypadDriver.getKey();   // '\0' se nada pressionado
}
```

## 1.4 Fluxo no firmware

```
┌─────────────────────────────────────────────────────────────┐
│ taskKeypadPollerLoop (core 1, prioridade 2)                  │
│ src/tasks/Tasks.cpp:42-53                                    │
└────────────────────────┬────────────────────────────────────┘
                         │
                         ▼
              ┌──────────────────────┐
              │ vTaskDelay(20 ms)    │
              └──────────┬───────────┘
                         ▼
              ┌──────────────────────┐
              │ keypadReadPressedKey()│  ← varredura matricial
              └──────────┬───────────┘
                         ▼
                  retornou '\0'?
                   sim │     │ não (alguma tecla)
                       │     │
                       │     ▼
                       │  ┌──────────────────────────────┐
                       │  │ SafeEvent{                    │
                       │  │   kind = KeyPressed,          │
                       │  │   payload.keyChar = 'X'       │
                       │  │ }                             │
                       │  └──────────────┬───────────────┘
                       │                 ▼
                       │  ┌──────────────────────────────┐
                       │  │ xQueueSend(safeEventQueue)   │
                       │  └──────────────┬───────────────┘
                       │                 ▼
                       │  ┌──────────────────────────────┐
                       │  │ taskSafeControllerLoop       │
                       │  │ → safeHandleKeyPressed('X')  │
                       │  └──────────────────────────────┘
                       ▼
                  (volta ao loop)
```

## 1.5 Lógica de teclas — `safeHandleKeyPressed()`

[src/core/SafeController.cpp:226-280](../src/core/SafeController.cpp#L226-L280)

| Tecla | Estado TRAVADO | Estado DESTRAVADO | Estado BLOQUEADO |
|---|---|---|---|
| `0`-`9` | adiciona ao buffer da senha, mostra `*` no LCD, beep + pulso LED verde | ignorada | ignorada (log: "Tecla ignorada: bloqueado") |
| `#` | confirma e valida senha (chama `evaluateTypedPassword()`) | ignorada | ignorada |
| `*` | limpa buffer da senha, mostra "Senha:" vazio, blink LED verde | tranca manualmente (`servoLock()`, cancela timer) | ignorada |
| `C` | backspace — apaga último dígito | ignorada | ignorada |
| `A`, `B`, `D` | ignoradas (sem ação) | ignoradas | ignoradas |

**Trecho do código:**
```cpp
if (key == '#') {                          // confirma
  if (typedLength == 0) return;
  lcdShow("VALIDANDO...", "");
  ledGreenPulse(120);
  evaluateTypedPassword();
  return;
}

if (key == 'C') {                          // backspace
  if (typedLength > 0) {
    typedLength--;
    typedPassword[typedLength] = '\0';
    buzzerKey();
    lcdShowPasswordMask(typedLength);
  }
  return;
}

// dígitos 0-9 — limite duplo de tamanho
const size_t softLimit = strlen(CORRECT_PASSWORD);
if (key >= '0' && key <= '9' && typedLength < softLimit && typedLength < PASSWORD_MAX_LENGTH) {
  typedPassword[typedLength++] = key;
  typedPassword[typedLength] = '\0';
  buzzerKey();
  lcdShowPasswordMask(typedLength);
  ledGreenPulse(60);
}
```

## 1.6 Por que polling e não interrupção?

A varredura matricial **exige** que o MCU controle qual linha está ativa em cada instante. Uma ISR poderia ser configurada nas colunas para detectar o pull-down, mas:

- ISR não sabe **qual linha** estava ativa no momento da detecção → a ISR teria que congelar varredura, ler colunas, retomar — complexidade alta
- A latência humana de pressionamento (~50-150 ms) é muito maior que o intervalo de polling (20 ms) — usuário **não percebe** a diferença
- `Keypad.h` já implementa debounce interno (~50 ms padrão), evita registro duplicado

**Decisão:** polling a 20 ms em task FreeRTOS — simples, eficiente, sem race conditions.

---

# 2. LCD 16×2 I²C

## 2.1 Conexão física

```
                    ┌──────────────────────┐
                    │   LCD 16x2 + PCF8574 │
                    │                       │
                    │   ┌──────────────┐   │
                    │   │ COFRE TRAVADO│   │
                    │   │ Senha: ****  │   │
                    │   └──────────────┘   │
                    │                       │
                    │   VCC ─────── 3V3    │
                    │   GND ─────── GND    │
                    │   SDA ─────── D21    │ ← dados I²C (bidirecional)
                    │   SCL ─────── D22    │ ← clock I²C (do ESP32)
                    └──────────────────────┘
```

**Conexões em `diagram.json`** ([diagram.json:97-100](../diagram.json#L97-L100)):
```json
[ "esp:D21",   "lcd1:SDA", "green",  ... ],
[ "esp:D22",   "lcd1:SCL", "yellow", ... ],
[ "esp:3V3",   "lcd1:VCC", "red",    ... ],
[ "esp:GND.1", "lcd1:GND", "black",  ... ],
```

**Só 4 fios** (2 de dados + alimentação). Sem expansor I²C precisaria de 7 fios para o controlador HD44780 paralelo.

## 2.2 Como funciona o I²C com o LCD

O LCD 16×2 *cru* tem um controlador **HD44780** com interface paralela (4 ou 8 bits + RS + E + RW = 6-11 pinos). O módulo I²C adiciona um **expansor PCF8574** que faz a tradução:

```
ESP32                       PCF8574                  HD44780
  │                            │                        │
  │ ─── SDA ─────────────────▶ │                        │
  │ ─── SCL ─────────────────▶ │                        │
                               │ ── P0..P7 (8 GPIO) ──▶ │ ── RS, E, D4-D7, BL
                               │                        │
                          1 byte I²C =                  │
                          comando ou dado               │
                          para o HD44780                │
```

**Endereço I²C: 0x27** (padrão do módulo Wokwi e da maioria dos PCF8574 ajustados via jumpers A0-A2).

A biblioteca `LiquidCrystal_I2C` encapsula todo o protocolo HD44780 (timing dos pulsos E, modo 4-bit, comandos de cursor, etc) por cima do I²C.

## 2.3 Inicialização no código

[src/hardware/Hardware.cpp:60-63](../src/hardware/Hardware.cpp#L60-L63):

```cpp
static LiquidCrystal_I2C lcdScreen(0x27, 16, 2);
// ...
Wire.begin();                              // SDA=D21, SCL=D22 padrão ESP32, 100 kHz
lcdScreen.init();
lcdScreen.backlight();
lcdShow("COFRE ESP32", "Inicializando..");
```

- `Wire.begin()` — inicia o barramento I²C com os pinos padrão do ESP32 (D21/D22) e frequência padrão (100 kHz, modo *standard*).
- `lcdScreen.init()` — envia a sequência de inicialização do HD44780 (modo 4-bit, display ON, cursor OFF).
- `lcdScreen.backlight()` — liga o backlight LED (P3 do PCF8574).

## 2.4 API de alto nível do projeto

[src/hardware/Hardware.cpp:82-101](../src/hardware/Hardware.cpp#L82-L101):

```cpp
void lcdShow(const String &line1, const String &line2) {
  lcdScreen.clear();
  lcdScreen.setCursor(0, 0);
  lcdScreen.print(line1);
  lcdScreen.setCursor(0, 1);
  lcdScreen.print(line2);
}

void lcdShowLockedScreen() {
  lcdShow("COFRE TRAVADO", "Senha:");
}

void lcdShowPasswordMask(size_t typedLength) {
  lcdScreen.setCursor(0, 1);
  lcdScreen.print("Senha:          ");   // 10 espaços = limpa linha
  lcdScreen.setCursor(7, 1);
  for (size_t i = 0; i < typedLength; i++) {
    lcdScreen.print('*');
  }
}
```

## 2.5 Telas que o LCD mostra ao longo do uso

| Situação | Linha 1 | Linha 2 | Chamada |
|---|---|---|---|
| Boot | `COFRE ESP32` | `Inicializando..` | `lcdShow(...)` |
| Aguardando senha | `COFRE TRAVADO` | `Senha:` | `lcdShowLockedScreen()` |
| Digitando senha | `COFRE TRAVADO` | `Senha:  ***` | `lcdShowPasswordMask(N)` |
| Validando | `VALIDANDO...` | (vazio) | `lcdShow("VALIDANDO...", "")` |
| Acesso liberado | `ACESSO LIBERADO` | `* para trancar` | em `applyLockedState(false)` |
| Senha incorreta | `SENHA INCORRETA` | `Tentativa 1/3` | em `denyAccess()` |
| Bloqueado | `BLOQUEADO!` | `Aguarde 20s` | em `enterBlockedMode()` |
| Violação (porta) | `ALERTA!` | `VIOLACAO!` | em `safeHandleDoorStateChanged` |
| Violação (luz) | `ALERTA!` | `AMBIENTE ESCURO` | em `safeHandleAmbientLightDropped` |

## 2.6 Fluxo de uma atualização no LCD

```
SafeController decide mostrar algo
              │
              ▼
        lcdShow(L1, L2)  ── chamada síncrona dentro da controller task
              │
              ▼
        lcdScreen.clear()     ─┐
        lcdScreen.setCursor()  │  cada uma vira 1+ transações I²C
        lcdScreen.print(L1)    │  (~10-100 bytes a 100 kHz = 1-10 ms)
        lcdScreen.setCursor()  │
        lcdScreen.print(L2)   ─┘
              │
              ▼
        Wire.beginTransmission(0x27)
        Wire.write(byte)
        ...
        Wire.endTransmission()
              │
              ▼
        SDA ─┐                ┌─ 0x27 PCF8574 ──▶ HD44780 ──▶ pixels
        SCL ─┴── pulsos I²C ──┘
```

**Importante:** as chamadas ao LCD são feitas **dentro da task do controller** (single-consumer). Como nenhuma outra task chama `lcdShow*`, não há risco de duas tasks tentarem escrever ao mesmo tempo (não precisa de mutex).

---

# 3. SENSOR DE LUZ (LDR)

## 3.1 Conexão física

```
                    ┌──────────────────────────┐
                    │  Photoresistor Module     │
                    │                            │
                    │   ┌─────┐                  │
                    │   │ LDR │  (resistor       │
                    │   └──┬──┘   variável c/    │
                    │      │       luz)          │
                    │      │                     │
                    │      ▼                     │
                    │   ┌───────┐                │
                    │   │ amp + │                │
                    │   │ divisor                │
                    │   │ R     │                │
                    │   └──┬────┘                │
                    │      │                     │
                    │   VCC ─────── 3V3          │
                    │   GND ─────── GND          │
                    │   AO  ─────── D34 (ADC1_CH6)│
                    └──────────────────────────┘
```

**Conexões em `diagram.json`** ([diagram.json:120-122](../diagram.json#L120-L122)):
```json
[ "esp:3V3",   "ldr1:VCC", "red",    ... ],
[ "esp:GND.1", "ldr1:GND", "black",  ... ],
[ "esp:D34",   "ldr1:AO",  "yellow", ... ],
```

## 3.2 Por que D34?

D34 é um pino **especial** do ESP32 — junto com D35, VP (D36) e VN (D39), forma o conjunto de pinos **input-only**:

| Característica | Impacto |
|---|---|
| **Input-only** | Não pode ser saída digital — perfeito para sensores |
| **Sem pull-up/down interno** | Não importa aqui: o módulo LDR já tem divisor de tensão próprio |
| **Pertence ao ADC1** (canais 0–7) | Único ADC que **não conflita com Wi-Fi** |
| **D34 = ADC1_CH6** | Endereço do canal |

**ADC2 (D25, D26, D27, D14, D12, D13...)** é **bloqueado** quando o Wi-Fi está ativo. Como o cofre depende de Wi-Fi para mandar SMS, o LDR **tem que** estar em ADC1.

## 3.3 Configuração do ADC

[src/hardware/Hardware.cpp:56-58](../src/hardware/Hardware.cpp#L56-L58):

```cpp
analogReadResolution(12);                              // saída: 0..4095
analogSetPinAttenuation(LIGHT_SENSOR_PIN, ADC_11db);   // faixa: 0..3.3V
```

| Configuração | Significado |
|---|---|
| `analogReadResolution(12)` | Saída do ADC em 12 bits → valores 0 a 4095 (4096 níveis discretos) |
| `ADC_11db` | Atenuação de 11 dB → faixa de entrada **0–3.3 V** (sem atenuação leria só 0–1.1 V) |

Sem `ADC_11db` a leitura saturaria em ~1380 (que é 1.1 V / 3.3 V × 4095).

## 3.4 Leitura e inversão de polaridade

[src/hardware/Hardware.cpp:225-228](../src/hardware/Hardware.cpp#L225-L228):

```cpp
int lightSensorReadBrightness() {
  int rawAdc = analogRead(LIGHT_SENSOR_PIN);
  return 4095 - rawAdc;
}
```

**Por que inverter?** O módulo `wokwi-photoresistor-sensor` tem polaridade invertida no AO:

| Ambiente | `rawAdc` | `brightness` (4095 - rawAdc) |
|---|---|---|
| Claro total | ~30 | ~4065 (claro) |
| Sombra | ~1500 | ~2595 |
| Escuro total | ~4060 | ~35 (escuro) |

Após a inversão, o resto do código pensa em **brilho direto**: valor alto = claro, valor baixo = escuro. Mais intuitivo.

## 3.5 Lógica de detecção de "ambiente escuro"

**Threshold** ([Config.h:39](../src/Config.h#L39)):
```cpp
inline constexpr int LIGHT_DARK_THRESHOLD = 1000;
```

Brilho **abaixo de 1000** (em escala 0-4095, ~24%) = considerado escuro o suficiente para suspeita de ocultação.

**Task que amostra** — [src/tasks/Tasks.cpp:98-132](../src/tasks/Tasks.cpp#L98-L132):

```cpp
static void taskAmbientLightMonitorLoop(void *) {
  bool wasPreviouslyDark = false;
  for (;;) {
    int brightness = lightSensorReadBrightness();
    bool isCurrentlyDark = brightness < LIGHT_DARK_THRESHOLD;

    // log apenas em transição
    if (isCurrentlyDark != wasPreviouslyDark) {
      // [LIGHT] CLARO -> ESCURO  brilho=200/4095 (4%) [##|-------]
    }

    // edge-triggered: só dispara na transição CLARO → ESCURO
    if (isCurrentlyDark && !wasPreviouslyDark) {
      SafeEvent event{};
      event.kind = SafeEventKind::AmbientLightDropped;
      event.payload.lightLevel = brightness;
      enqueueSafeEvent(event);
    }

    wasPreviouslyDark = isCurrentlyDark;
    vTaskDelay(pdMS_TO_TICKS(LIGHT_SAMPLE_INTERVAL_MS));  // 500 ms
  }
}
```

**Por que edge-triggered (só na borda) e não level-triggered (sempre que escuro)?**

| Modo | Resultado |
|---|---|
| Level-triggered | enquanto escuro → 1 evento a cada 500 ms → fila enche em 8 s |
| **Edge-triggered** | 1 evento na transição claro→escuro → fila estável |

## 3.6 Barra visual no log Serial

Truque do projeto: o log do LDR no Serial Monitor mostra uma **barra ASCII** representando o brilho atual e a posição do threshold ([Tasks.cpp:85-96](../src/tasks/Tasks.cpp#L85-L96)):

```
[LIGHT] CLARO -> ESCURO  brilho=200/4095 (4%)  [##|-------]
                                                 ▲▲▲       ▲
                                                 │└── threshold marcador "|"
                                                 │
                                                 brilho atual (preenchidos com #)

[LIGHT] ESCURO -> CLARO  brilho=3500/4095 (85%)  [#|########]
                                                  ▲▲
                                                  threshold "|" + 8 preenchidos
```

Facilita o diagnóstico durante a demonstração: dá pra ver se o brilho está perto do limite só olhando o log.

## 3.7 Tratamento do evento no controller

[src/core/SafeController.cpp:301-316](../src/core/SafeController.cpp#L301-L316):

```cpp
void safeHandleAmbientLightDropped(int rawLevel) {
  // só importa se o cofre está aberto (janela autorizada)
  if (!isAuthorizedWindow) return;
  if (intrusionAlreadyReported) return;

  intrusionAlreadyReported = true;
  ledRed(true);
  buzzerIntrusion();
  logStatus(String("LUZ BAIXA detectada (brilho=") + rawLevel + ") com cofre aberto");
  lcdShow("ALERTA!", "AMBIENTE ESCURO");

  networkEnqueueEvent("LIGHT_DROP_INTRUSION", rawLevel, millis());  // → SMS
}
```

**Regra:** só vira alerta de intrusão se o ambiente escurece **enquanto o cofre está destrancado**. Faz sentido — alguém pode estar tentando esconder algo das câmeras durante o acesso autorizado.

Se o ambiente já estava escuro **antes** do destravamento, o `unlockSafe()` amostra o LDR e dispara o mesmo alerta manualmente ([SafeController.cpp:157-164](../src/core/SafeController.cpp#L157-L164)) — cobre o gap do edge-trigger.

---

# 4. COMO OS 3 INTERAGEM ENTRE SI

Cenário típico: **usuário tenta autenticar com ambiente escuro suspeito**

```
1. Tela inicial
   └─▶ LCD: "COFRE TRAVADO / Senha:"  (lcdShowLockedScreen)

2. Usuário pressiona "1234"
   └─▶ Keypad: cada dígito vira KeyPressed → SafeController
   └─▶ LCD atualiza máscara: "Senha: *", "**", "***", "****"
       (lcdShowPasswordMask a cada tecla)

3. Usuário pressiona "#"
   └─▶ Keypad → KeyPressed('#') → evaluateTypedPassword()
   └─▶ LCD: "VALIDANDO..."
   └─▶ Comparação constant-time → bate
   └─▶ unlockSafe():
        ├─▶ servo destrava (90°)
        ├─▶ LCD: "ACESSO LIBERADO / * para trancar"
        ├─▶ LDR é amostrado naquele instante
        │    └─▶ se brilho < 1000 → dispara LIGHT_DROP_INTRUSION agora
        │        (cobre o gap edge-trigger)
        │    └─▶ se brilho ≥ 1000 → manda SAFE_OPENED para o backend
        └─▶ esp_timer armado para 8 s

4. Durante a janela autorizada (8s)
   ├─▶ Keypad continua sendo lido — só * é aceito (trancar manual)
   ├─▶ LDR é amostrado a cada 500 ms pela taskAmbientLightMonitorLoop
   │    └─▶ se brilho cai abaixo de 1000 → AmbientLightDropped
   │        └─▶ safeHandleAmbientLightDropped:
   │             ├─▶ LCD: "ALERTA! / AMBIENTE ESCURO"
   │             ├─▶ buzzer intrusion + LED vermelho
   │             └─▶ networkEnqueueEvent("LIGHT_DROP_INTRUSION") → SMS
   └─▶ Sensor de porta também monitora (ISR), mas é outro periférico

5. Timer de 8s expira
   └─▶ AuthorizedWindowExpired → safeHandleAuthorizedWindowExpired
        ├─▶ servo trava (0°)
        ├─▶ LED verde apaga
        └─▶ LCD: "COFRE TRAVADO / Senha:"  (volta para tela inicial)
```

**Os três periféricos cooperam:**

- **Keypad** captura a intenção do usuário
- **LCD** dá feedback contínuo sobre o que está acontecendo
- **LDR** vigia o ambiente durante a janela vulnerável

---

# 5. PERGUNTAS QUE A BANCA PODE FAZER

| Pergunta | Resposta |
|---|---|
| "Por que o keypad usa polling se a doc menciona ISR?" | Varredura matricial exige controle do MCU sobre qual linha está ativa. Polling a 20 ms tem latência menor que a percepção humana e a biblioteca `Keypad` já trata debounce. ISR ficou no sensor de porta, que é um evento assíncrono real. |
| "O que acontece se duas teclas forem pressionadas ao mesmo tempo?" | A biblioteca `Keypad` por padrão retorna a primeira tecla detectada na varredura (linha menor primeiro). Não há tratamento especial — o usuário só vai conseguir digitar uma tecla por vez efetivamente. |
| "Qual a velocidade do barramento I²C?" | 100 kHz, modo *standard*. É o default da biblioteca `Wire`. Suficiente para o LCD, que precisa de poucas dezenas de bytes por atualização. |
| "Por que o endereço do LCD é 0x27?" | É o endereço padrão do módulo PCF8574 com jumpers A0-A2 em GND (configuração de fábrica). Se mudasse os jumpers iria para 0x20-0x27. |
| "Você precisaria de resistor pull-up externo no I²C?" | Não — os módulos PCF8574 do Wokwi e a maioria dos comerciais já trazem pull-ups de 4.7 kΩ embarcados. Em PCB própria precisaria adicionar. |
| "Por que o LDR está em D34 e não em outro pino do ADC1?" | D34 é input-only (não preciso usá-lo como output). Os outros ADC1 (D32, D33) estão ocupados pelos LEDs. D35, VP, VN também serviriam, mas D34 foi suficiente. |
| "Por que a resolução do ADC é 12 bits?" | É a resolução **máxima** do ADC do ESP32. Se fosse 10 bits (default Arduino), perdeu-se 4× de resolução sem necessidade. |
| "E se o LDR der leitura errática?" | O threshold de 1000 deixa margem confortável (faixa total 0-4095). Pequenas oscilações na faixa clara (>1500) ou escura (<500) não causam falso-trigger. O edge-triggering também filtra picos transitórios. |
| "Você poderia mandar a senha pelo LCD se a banca pedir?" | **Nunca** — `lcdShowPasswordMask` propositalmente mostra só `*`. O buffer `typedPassword` é limpo com `secureZero` após validação para nem ficar na RAM. |

---

# 6. CHEAT SHEET — PINOS E FUNÇÕES

```
┌────────────────────────────────────────────────────────────────────┐
│                                                                     │
│   KEYPAD 4x4                LCD 16x2 I2C            LDR              │
│   ─────────────             ──────────────         ──────             │
│   D15 ── R1                 D21 ── SDA              D34 ── AO        │
│   D2  ── R2                 D22 ── SCL              3V3 ── VCC       │
│   D4  ── R3                 3V3 ── VCC              GND ── GND       │
│   D5  ── R4                 GND ── GND                                │
│   D18 ── C1                 0x27 (I2C addr)        ADC1_CH6 12 bits  │
│   D19 ── C2                                         atten 11dB        │
│   D27 ── C3                                                           │
│   D23 ── C4                                                           │
│                                                                       │
│   Lib: Keypad.h             Lib: LiquidCrystal_I2C  Lib: analogRead   │
│   Func: keypadReadPressed    Func: lcdShow(L1, L2)   Func: lightSensor│
│         Key()                      lcdShowLocked...        Read       │
│                                    lcdShowPassword...      Brightness │
│                                                                       │
│   Task: taskKeypadPoller     Sync: chamada direta   Task: taskAmbient │
│         Loop (20 ms)               do controller          LightMonitor│
│                                                            Loop(500ms) │
│                                                                       │
└────────────────────────────────────────────────────────────────────┘
```

---

**Documento gerado para apoio à defesa do projeto Cofre Inteligente — EEL 7035 / UFSC / 2026.1**
