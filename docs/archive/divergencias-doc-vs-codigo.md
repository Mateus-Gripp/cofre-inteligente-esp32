# Divergências entre a Documentação R1/R2 e o Código Real

Comparação do documento **"Sistema de Controle de Acesso por Senha com ESP32 — Entregas R1 e R2"** (Especificação, Design e Planejamento — UFSC / EEL 7035 / 2026.1) com o código real do projeto.

Os pontos estão organizados por gravidade e referenciam tanto a seção da doc quanto o arquivo/linha real do código.

---

## CRÍTICAS (comportamento/feature divergente)

### 1. § 3.4.1 — Teclado tem ISR? Não.
A doc afirma: *"A flag levantada pela ISR é consumida pelo loop principal somente quando o estado atual for AGUARDANDO ou DIGITANDO"*, e § 4.2.1 reforça: *"As linhas do teclado matricial (D15, D2, D4, D5) serão configuradas como interrupções na borda de subida por meio de `gpio_isr_handler_add`"*.

**Realidade:** o teclado é **100% polling**. O arquivo `src/tasks/Tasks.cpp` (linhas 42–53) contém `taskKeypadPollerLoop`, que chama `keypadReadPressedKey()` a cada 20 ms via `vTaskDelay`.

A **única ISR** do projeto está no **sensor de porta D25** (modo `CHANGE`), em `src/hardware/Hardware.cpp:37-41,76`.

### 2. § 3.4.1 — Pull-down nas colunas e debounce duplo de 20 ms? Não.
Doc: *"entradas configuradas com pull-down interno"* e *"debounce por software com verificação dupla separada por 20 ms"*.

**Realidade:** usa a biblioteca **`Keypad`** (Arduino) com configuração padrão — pull-up interno nas linhas, varredura ativando linhas como saída em LOW. O debounce é o padrão da biblioteca (~50 ms), não o duplo 20 ms descrito. Ver `src/hardware/Hardware.cpp:23-25`.

### 3. § 3.4.3 — `lcd_show_countdown()` não existe.
A doc lista quatro funções: `lcd_clear()`, `lcd_print_line1()`, `lcd_print_line2()`, `lcd_show_countdown()`.

**Realidade:** as funções são `lcdShow(line1, line2)`, `lcdShowLockedScreen()`, `lcdShowPasswordMask()` (`src/hardware/Hardware.cpp:82-101`).

**Não há contagem regressiva no display** durante bloqueio — o LCD mostra "BLOQUEADO! Aguarde 20s" e fica estático (`src/core/SafeController.cpp:131`).

### 4. § 3.3 MEF — Todos os tempos estão errados

| Estado | Doc diz | Código real |
|---|---|---|
| ACESSO_OK | "Após 3 s retorna a AGUARDANDO" | **8 s** (`OPEN_TIME_MS = 8000` em `src/Config.h:25`) |
| ACESSO_NEG | "Após 2 s retorna a AGUARDANDO" | **~800 ms** (`src/core/SafeController.cpp:183`) |
| BLOQUEADO | "contagem regressiva de 10 s" | **20 s sem contagem regressiva** (`BLOCK_TIME_MS = 20000` em `src/Config.h:24`) |

### 5. § 4.2.2 — Timer de bloqueio decrementa de 1 em 1 s? Não.
Doc: *"esp_timer gerencia a contagem regressiva de bloqueio: um callback é disparado a cada 1 s para decrementar o contador e atualizar o display"*.

**Realidade:** é um **one-shot único de 20 s**, não periódico. Ver `startBlockedPeriodTimer()` em `src/core/SafeController.cpp:76-79` usando `esp_timer_start_once`.

### 6. § 4.2.2 / § 3.4.4 — Servo não usa `ledc_timer_config()/ledc_channel_config()` diretamente.
Doc: *"configurado diretamente por meio de `ledc_timer_config()` e `ledc_channel_config()`"*.

**Realidade:** usa a biblioteca **`ESP32Servo`** (Arduino) — `ESP32PWM::allocateTimer(0)`, `lockServo.setPeriodHertz(50)`, `lockServo.attach(SERVO_PIN, 500, 2400)` em `src/hardware/Hardware.cpp:66-68`. Não chama as funções ESP-IDF cruas.

### 7. § 4.2.3 — I²C não usa `i2c_master` do ESP-IDF.
Doc: *"por meio do driver `i2c_master` do ESP-IDF"*.

**Realidade:** usa a biblioteca **`Wire`** do Arduino + `LiquidCrystal_I2C` (`src/hardware/Hardware.cpp:60-62`).

### 8. Tabela 4 — `INTRUSION_DETECTED` não dispara SMS no código atual.
A doc lista o evento `INTRUSION_DETECTED` ("VIOLAÇÃO: porta aberta sem autorização ativa…") como SMS ao proprietário.

**Realidade:** `src/core/SafeController.cpp:282-299` só faz LED + buzzer + LCD "ALERTA! VIOLACAO!" — **não chama `networkEnqueueEvent("INTRUSION_DETECTED", …)`**. Os três eventos que realmente disparam SMS são `SAFE_OPENED`, `TOO_MANY_ATTEMPTS` e `LIGHT_DROP_INTRUSION`.

### 9. Requisito Funcional #12 — "Interrupções nos GPIOs de leitura do teclado" — não cumprido.
A interrupção externa real está no sensor de porta, não no teclado.

---

## MÉDIAS (estrutura/nomenclatura)

### 10. § 3.4 — Os 4 módulos descritos não existem como arquivos.
A doc cita `keypad.h/keypad.c`, `auth.h/auth.c`, `lcd.h/lcd.c`, `outputs.h/outputs.c`. **Nada disso existe**.

Organização real:
```
src/
├── main.cpp
├── Config.h
├── hardware/Hardware.{h,cpp}     ← keypad + lcd + leds + buzzer + servo + door ISR + LDR
├── core/SafeController.{h,cpp}   ← MEF + autenticação constant-time + buffer da senha
├── network/Network.{h,cpp}       ← Wi-Fi + worker HTTP + supervisor
└── tasks/Tasks.{h,cpp}           ← spawn das 6 tasks FreeRTOS + safeEventQueue
```

### 11. § 3.4.4 — Funções `outputs_access_granted/_denied/_lockout()` não existem.
As funções reais são granulares (`ledGreen`, `ledRedBlink`, `buzzerSuccess`, `buzzerError`, `buzzerBlocked`, `servoLock`, `servoUnlock`, etc.) e são chamadas diretamente pelo `SafeController`.

### 12. § 4.2.5 Boas Práticas — Nenhuma das convenções declaradas bate com o código

| Convenção declarada | Realidade |
|---|---|
| snake_case (`attempt_count`, `current_state`, `keypad_scan()`) | **camelCase** (`failedAttempts`, `isLocked`, `keypadReadPressedKey()`) |
| indentação de 4 espaços | **2 espaços** |
| constantes via `#define` ou `enum` | **`inline constexpr`** (`src/Config.h`) |
| arquivos `.h` e `.c` | **`.h` e `.cpp`** (é C++/Arduino, não C puro) |

### 13. § 3.4.2 — Variável `attempt_count` se chama `failedAttempts` no código.

### 14. § 2.3 Entradas/Saídas — Lista incompleta.
Não menciona o **sensor de porta (slide switch D25)** nem o **sensor de luz (LDR D34)**, embora ambos apareçam na Tabela 3 (pinagem) e sejam centrais para o sistema de alarme.

### 15. § 3.2 / § 3.4 — "Módulo de Rede" sumiu.
A Tabela 1 (§ 3.2) lista um "Módulo de Rede (worker HTTP, fila de eventos)", mas a § 3.4 só descreve 4 módulos e omite este — apesar de ser uma parte significativa do código (`src/network/`).

---

## LEVES (lacunas — features não mencionadas)

### 16. Arquitetura FreeRTOS multitask não aparece.
O projeto roda **6 tasks pinadas a 2 cores** (`src/tasks/Tasks.cpp:167-188`), com filas (`safeEventQueue` de 16 slots, `outboundEventQueue` de 8 slots) e semáforos. A doc não menciona isso em nenhum lugar — é um dos diferenciais técnicos mais fortes.

### 17. Comparação constant-time da senha não documentada.
`src/core/SafeController.cpp:91-100` implementa `isPasswordEqualConstantTime` (mitigação de timing attack). § 3.4.2 só diz "compara caractere a caractere" — ponto de segurança real perdido.

### 18. Zeragem segura da senha (`secureZero`) não documentada.
`src/core/SafeController.cpp:25-33`.

### 19. Tecla `C` como backspace não documentada.
A doc só cita `*` (limpa) e `#` (confirma). `src/core/SafeController.cpp:261-269` implementa também `C` para apagar o último dígito.

### 20. Sensor de luz / lógica de "luz caiu durante janela autorizada" não tem seção própria.
O LDR aparece na pinagem (§ 4.1) sem nenhuma explicação funcional. § 4.2 deveria ter uma subseção descrevendo o ADC1_CH6 12 bits e a regra "se brilho < `LIGHT_DARK_THRESHOLD = 1000` durante janela autorizada, dispara `LIGHT_DROP_INTRUSION`".

### 21. Sensor de porta / detecção de intrusão física não tem seção própria.
Mesmo problema: aparece na pinagem mas sem explicação da semântica (ISR libera semáforo → `taskDoorWatcherLoop` debounca → controller verifica se `isLocked || !isAuthorizedWindow`).

---

## Resumo executivo

| Categoria | Quantidade |
|---|---|
| Críticas (mudam comportamento/feature) | 9 |
| Médias (estrutura/nomes) | 6 |
| Leves (lacunas de cobertura) | 6 |

**Pontos mais sérios para a defesa do projeto** (podem cair em pergunta direta da banca):

- A ISR estar no sensor de porta e não no teclado (#1, #9)
- Os tempos errados da MEF (#4)
- A contagem regressiva inexistente (#3, #5)
- O uso de bibliotecas Arduino em vez das funções ESP-IDF cruas que a doc reivindica (#6, #7)
