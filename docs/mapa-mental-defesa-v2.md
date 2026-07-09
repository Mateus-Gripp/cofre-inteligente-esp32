# Mapa Mental — Defesa do Projeto Cofre Inteligente (R3)

> **Para detalhes sobre polling/timers/eventos** com analogia leiga e refs a cada trecho de código → [`polling-timers-eventos.md`](polling-timers-eventos.md). Este documento é o Q&A rápido; o outro é o aprofundamento didático.


**Versão:** 2.0 (C/ESP-IDF)

Quick reference de perguntas antecipadas e respostas técnicas. Organizado por tópico. Para detalhamento aprofundado, consulte [`arquitetura-cofre-v2.md`](arquitetura-cofre-v2.md) e [`perifericos-v2.md`](perifericos-v2.md).

---

## 1. Perguntas sobre arquitetura e escolhas gerais

### "Por que ESP32-C3 e não o ESP32 original?"

Restrição explícita do edital. Além disso o C3 traz vantagens didáticas: arquitetura RISC-V (aberta, sem licenciamento Xtensa), USB-Serial-JTAG nativo (programação via USB sem conversor externo), e menor consumo em deep sleep (~5 µA vs ~10 µA).

Custo: apenas 15 GPIOs úteis vs ~25 do ESP32 — forçou cortes (sem slide-switch de porta, keypad 4×3 em vez de 4×4).

### "Por que C estrita e não C++/Arduino?"

Restrição do edital. Vantagens reais: binário menor (sem RTTI/exceptions), inicialização previsível (sem objetos globais), compatibilidade direta com o ESP-IDF (que é C puro), e demonstra domínio do framework profissional usado pela Espressif em produtos comerciais.

### "Por que reescrever do zero em vez de migrar?"

A versão anterior usava framework Arduino (`framework = arduino`), C++, e 4 bibliotecas do ecossistema Arduino (`Keypad`, `LiquidCrystal_I2C`, `ESP32Servo`, `ArduinoJson`). A restrição R3 proíbe expressamente esse ecossistema. Migrar parcialmente deixaria código Frankenstein metade Arduino, metade ESP-IDF. Reescrita do zero garante compliance e arquitetura coerente.

### "Quais bibliotecas vocês usam?"

**Zero bibliotecas externas.** Tudo do ESP-IDF oficial: `driver/gpio`, `driver/ledc`, `driver/i2c_master`, `esp_adc/adc_oneshot`, `esp_timer`, `esp_wifi`, `esp_event`, `esp_netif`, `nvs_flash`, `esp_http_client`, `esp_log`, `freertos`. Drivers de LCD e keypad foram escritos do zero.

Auditoria: `grep -rn "Arduino\.h\|Keypad\.h\|LiquidCrystal_I2C\|HTTPClient\|ESP32Servo\|ArduinoJson\|WiFi\.h\|Wire\.h" src/` retorna vazio.

---

## 2. Perguntas sobre pinagem

### "Por que o LDR no GPIO 0?"

GPIO 0 no C3 é ADC1_CH0 e está disponível para uso geral (não é input-only como o GPIO 34 do ESP32 original). Atenuação 12 dB cobre 0–3.3 V, perfeito para o divisor de tensão do módulo `wokwi-photoresistor-sensor`.

### "GPIO 2, 8, 9 não são strap pins? Não causam problema no boot?"

São strap pins, sim. Mas:
- **GPIO 2** (keypad row 2) é output, mas só é dirigido em `keypad_init` que roda **dentro de `app_main`** — bem depois do boot. No boot ainda está em alta impedância, sem influência.
- **GPIO 8 e 9** (I²C SDA/SCL) ficam em HIGH idle por causa do pull-up I²C (`enable_internal_pullup=true` no `i2c_master_bus_config_t`). HIGH é o nível esperado no boot, então não interfere.

### "Por que removeram o buzzer do projeto?"

Pin shortage no ESP32-C3 combinado com o claim agressivo do console UART sobre GPIO 20/21. Detalhes:

- O C3 tem **15 GPIOs úteis** (0–10 e 18–21)
- Periféricos necessários: keypad 4×3 (7 pinos), I²C LCD (2), servo (1), LEDs (2), LDR (1), UART TX (1) = **14 pinos**
- Sobrava 1 pino para o buzzer: **GPIO 20** — que é U0RXD da console UART

O ESP-IDF reivindica GPIO 20 e 21 para a UART0 desde o **`cpu_start` (boot ROM)**, antes do `app_main` rodar. Tentamos várias coisas para liberar GPIO 20:

1. `gpio_reset_pin(20)` + `ledc_channel_config` no buzzer — buzzer mudo
2. Swap: buzzer no GPIO 7 limpo, keypad col 3 no GPIO 20 — buzzer funcionou, mas teclas 3, 6, 9, # ficaram inacessíveis
3. `esp_rom_gpio_connect_in_signal(GPIO_MATRIX_CONST_ONE_INPUT, U0RXD_IN_IDX, false)` no GPIO matrix — sem efeito
4. `CONFIG_ESP_CONSOLE_UART_RX_GPIO=-1` no sdkconfig — ainda instável no Wokwi

**Decisão:** remover o buzzer. Sistema mantém feedback rico via LCD + LEDs + servo; o que se perde é só o feedback sonoro.

### "Isso é importante para a R3?"

Sim, é exemplo concreto de **debug em camada baixa do hardware** que demonstra:

1. **Conhecimento da ordem de inicialização do ESP-IDF** — saber que o console UART é configurado em `cpu_start` (boot ROM), antes do `app_main`, explica por que fixes em código de aplicação não conseguem soltar o pino
2. **Domínio do GPIO Matrix do ESP32-C3** — entender que múltiplos sinais podem ser roteados pelo matrix, com sinais virtuais como `GPIO_MATRIX_CONST_ONE_INPUT` para "soltar" peripheral inputs
3. **Capacidade de manipular sdkconfig** — saber que algumas decisões de pinout precisam ser feitas via `CONFIG_*` (afeta boot ROM), não em código C
4. **Debug iterativo via hardware-in-the-loop** — sintoma observado (4 teclas específicas falhando) → padrão (toda uma coluna) → causa (compartilhamento com UART) → várias tentativas de fix → decisão pragmática
5. **Saber quando parar e mudar de estratégia** — depois de 4 tentativas técnicas, optar por remover a feature em vez de continuar batendo no muro é uma habilidade de engenharia importante

### "Por que cortaram o slide-switch (sensor de porta)?"

ESP32-C3 só tem 15 GPIOs úteis. Mesmo com keypad reduzido a 4×3, restavam 14 pinos necessários e 13 disponíveis (com Serial bidirecional). Cortar o slide-switch libera um pino sem perder funcionalidade crítica: o **sensor LDR** continua como sinal de violação (detecta tentativa de obstrução do cofre durante a janela autorizada).

---

## 3. Perguntas sobre PWM e LEDC

### "Por que 13-bit de resolução no servo?"

50 Hz = período 20 ms. Com 13-bit (8192 contagens em 20 ms), cada degrau representa 2.4 µs. Para um SG90 com 1° = 10 µs de pulso, isso dá ~4 níveis por grau — bem além da precisão mecânica do servo (~1°).

Resolução fina permite ajustes futuros (calibração de zero/limites) sem reconfigurar o timer.

### "Como vocês calculam o duty cycle do servo?"

Fórmula: `duty = (pulso_ms / 20.0) * 8192`. Para SG90:
- Pulso 0.5 ms (0°) → duty 205
- Pulso 1.5 ms (90°) → duty 614

Esses valores estão hardcoded em `SERVO_DUTY_0_DEG` e `SERVO_DUTY_90_DEG`.

---

## 4. Perguntas sobre o LCD HD44780

### "Por que driver próprio em vez de biblioteca?"

R3 proíbe explicitamente `LiquidCrystal_I2C.h`. Implementar do zero também demonstra domínio do protocolo I²C, do datasheet do HD44780 e do mapeamento do PCF8574.

### "Como funciona a inicialização 4-bit?"

Código: [`src/hardware/lcd_hd44780.c:55-83`](../src/hardware/lcd_hd44780.c) (função `lcd_init`).


Sequência rígida do datasheet (página 46):

1. Aguarda 50 ms após power-on (LCD precisa estabilizar)
2. Envia 0x30 (8-bit mode) — aguarda 4.5 ms
3. Envia 0x30 — aguarda 150 µs
4. Envia 0x30 — aguarda 150 µs
5. Envia 0x20 (switch para 4-bit) — aguarda 150 µs
6. Function set 0x28 (4-bit, 2 lines, 5x8)
7. Display ON 0x0C
8. Clear 0x01 — aguarda 2 ms
9. Entry mode 0x06

Tempos críticos: usamos `esp_rom_delay_us` (preciso em µs) em vez de `vTaskDelay` (resolução de 1 ms), porque a sequência exige delays sub-milissegundo.

### "Por que I²C a 100 kHz?"

Velocidade padrão do barramento (standard mode). HD44780 não suporta fast-mode (400 kHz) de forma confiável. O PCF8574 suporta até 100 kHz oficialmente. Mais devagar = mais robusto contra ruído em protoboard.

### "Como funciona o pulso EN do HD44780?"

Para cada nibble (4 bits):
1. Coloca os 4 bits de dado nos pinos DB4–DB7 do PCF8574
2. Coloca EN em HIGH (envio I²C)
3. Aguarda 1 µs
4. Coloca EN em LOW (envio I²C) — borda de descida **latcheia** o nibble no HD44780
5. Aguarda 50 µs para o HD44780 processar

Para enviar um byte completo: 2 nibbles (alto primeiro, baixo depois).

### "Por que o PCF8574? Não dá pra falar com o HD44780 direto?"

O HD44780 tem interface paralela (4–11 pinos). O PCF8574 é um **expansor I²C de 8 bits**: faz a ponte entre os 2 fios I²C do C3 e os 8 pinos paralelos do HD44780. Reduz a fiação de 11 fios para 4 (SDA, SCL, VCC, GND). Os backpacks comerciais I²C-LCD usam exatamente essa arquitetura.

---

## 5. Perguntas sobre o keypad

### "Por que varredura manual em vez de biblioteca?"

R3 proíbe `Keypad.h`. Implementar varredura manual:
- Demonstra domínio do conceito de matriz de teclado
- Permite controle fino do debounce (150 ms) e settling (5 µs)
- Cabe em ~80 linhas de C

### "Como funciona o algoritmo de varredura?"

```c
for (cada row r de 1 a 4):
    drive(row[r], LOW)
    delay 5 µs (settling)
    para cada col c de 1 a 3:
        if (read(col[c]) == LOW):
            tecla pressionada = layout[r][c]
    drive(row[r], HIGH)
```

Rows são output, default HIGH. Cols são input com pull-up interno (default HIGH). Quando uma tecla é pressionada, conecta uma row e uma col. Quando drivamos row para LOW, a col conectada cai para LOW também — daí lemos a posição.

### "Por que polling a 20 ms em vez de interrupção?"

Latência humana ≫ 20 ms (humano não percebe). Polling simplifica:
- Sem necessidade de debounce em ISR (complexo)
- Handling natural de pressionamentos simultâneos
- Cabe em uma task FreeRTOS com `vTaskDelay`

Interrupção daria reação <100 µs mas adicionaria complexidade desnecessária para entrada humana.

**Código:** [`src/tasks/tasks.c:39-49`](../src/tasks/tasks.c) (task_keypad_poller) → [`src/hardware/keypad.c:61-94`](../src/hardware/keypad.c) (algoritmo).

Para uma explicação detalhada sobre quando usamos polling, timer e eventos no projeto, ver [`polling-timers-eventos.md`](polling-timers-eventos.md).

### "Como funciona o debounce?"

Software, baseado em tempo:
- Após detectar tecla, guarda timestamp (`esp_timer_get_time()`) e a tecla
- Se a próxima detecção é a **mesma tecla** em menos de 150 ms, ignora (auto-repeat suprimido)
- Se for **outra tecla** OU passou mais de 150 ms, aceita

### "Por que cortar A/B/C/D do keypad 4×4?"

ESP32-C3 não tem pinos sobrando. Reduzir para 4×3 economiza 1 GPIO. As 4 teclas eliminadas (A, B, C, D na 4ª coluna) não eram usadas pela lógica do cofre — só 'C' fazia backspace de dígito, função substituída por `*` (limpar tudo).

---

## 6. Perguntas sobre estado e máquina de estados

### "Como funciona a máquina de estados?"

3 estados principais:
- **TRAVADO** (default): aceita teclas, valida senha quando recebe `#`
- **DESTRAVADO**: aceita só `*` (que tranca manualmente); timer de 8 s tranca automaticamente
- **BLOQUEADO**: ignora teclas; timer de 20 s libera

Transições disparadas por:
- Senha correta → DESTRAVADO (arma timer 8 s)
- Senha errada × 3 → BLOQUEADO (arma timer 20 s)
- Timer expirou → volta para TRAVADO
- `*` durante DESTRAVADO → volta para TRAVADO (cancela timer)

Sub-estado de DESTRAVADO: **ALERTA INTRUSÃO** (luz baixa detectada) — LED vermelho aceso, evento HTTP enviado para o backend.

**Código:** máquina de estados em [`src/core/safe_controller.c`](../src/core/safe_controller.c). Handlers principais:
- `safe_handle_key_pressed` ([`safe_controller.c:209-251`](../src/core/safe_controller.c))
- `safe_handle_ambient_light_dropped` ([`safe_controller.c:253-263`](../src/core/safe_controller.c))
- `safe_handle_authorized_window_expired` ([`safe_controller.c:265-274`](../src/core/safe_controller.c))
- `safe_handle_blocked_period_ended` ([`safe_controller.c:276-282`](../src/core/safe_controller.c))

### "Por que single-writer pattern sem mutex?"

A `task_safe_controller` é o **único consumidor** da `s_safe_event_queue` e o **único escritor** do estado interno. Os produtores (keypad poller, light monitor, callbacks de `esp_timer`) só publicam eventos.

Como não há concorrência de escrita:
- **Sem race conditions** sem precisar de mutex
- **Sem deadlocks** porque não há lock
- **Latência baixa** (task acorda imediatamente quando há evento)
- **Simplicidade** de raciocínio: ler um handler já dá toda a transição

**Código:**
- Consumer único da fila: [`src/tasks/tasks.c:85-107`](../src/tasks/tasks.c) (`task_safe_controller`)
- Estado mutado apenas pelos handlers em [`src/core/safe_controller.c:18-32`](../src/core/safe_controller.c) (variáveis `static`)

### "E se uma tarefa quiser ler o estado do cofre?"

Nenhuma das outras tarefas precisa do estado (`s_is_locked`, etc.) — todas só publicam eventos. Se no futuro precisar (ex.: API HTTP de status), basta adicionar uma fila de saída ou copiar o estado para variáveis atomic.

### "Como vocês evitam timing attack na senha?"

Função `password_equal_ct` em [`src/core/safe_controller.c:46-52`](../src/core/safe_controller.c) percorre **todo o buffer** mesmo se já encontrou diferença:

```c
static bool password_equal_ct(const char *typed, size_t len, const char *expected) {
    if (len != strlen(expected)) return false;   // comprimento é público
    volatile int diff = 0;
    for (size_t i = 0; i < len; i++)
        diff |= typed[i] ^ expected[i];
    return diff == 0;
}
```

`volatile int diff` impede o compilador de fazer short-circuit. O tempo de execução é constante e independe do prefixo correto — impede atacante de medir tempo para descobrir letra por letra.

### "Como vocês limpam a senha da memória?"

`secure_zero` com pointer `volatile`:

```c
static void secure_zero(void *p, size_t n) {
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n--) *v++ = 0;
}
```

`volatile` impede o compilador de remover a escrita como dead store. Chamado em `clear_typed_password()` após cada validação — a senha não fica em RAM por tempo indeterminado.

---

## 7. Perguntas sobre FreeRTOS e tasks

### "Quantas tarefas vocês têm?"

**4 tasks**:
1. `task_keypad_poller` — scan a cada 20 ms
2. `task_light_monitor` — sample do LDR a cada 500 ms
3. `task_safe_controller` — consumer único da event_queue
4. `event_sender_task` — consumer único da outbound_queue (HTTP POST)

Não há `task_wifi_supervisor` porque a reconexão é tratada **automaticamente pelo handler de eventos** do `esp_wifi` (callback de `WIFI_EVENT_STA_DISCONNECTED` chama `esp_wifi_connect()`).

### "Por que ESP32-C3 não permite pinning em core?"

C3 é **single-core**. Não há `xTaskCreatePinnedToCore` aplicável. Usamos `xTaskCreate` puro. O scheduler do FreeRTOS divide tempo entre as tasks por prioridade preemptiva.

### "Como as prioridades estão dimensionadas?"

| Task | Prioridade | Razão |
|------|-----------|-------|
| `task_safe_controller` | 3 (alta) | Latência direta para o usuário (LCD, servo) |
| `task_keypad_poller` | 2 | Produtor de eventos críticos |
| `task_light_monitor` | 1 | Periódica, sem urgência |
| `event_sender_task` | 1 | Bloqueante (HTTP pode levar 3 s), não pode atrasar UI |

### "Os esp_timer callbacks rodam em ISR?"

**Não.** O `esp_timer` tem uma task dedicada (`esp_timer_service`) que processa callbacks. Por isso podemos chamar `xQueueSend` direto do callback (não precisa `xQueueSendFromISR`).

Código: callbacks em [`src/core/safe_controller.c:68-76`](../src/core/safe_controller.c). Configuração com `.dispatch_method = ESP_TIMER_TASK` em [`safe_controller.c:185-186, 192-193`](../src/core/safe_controller.c).

A configuração `.dispatch_method = ESP_TIMER_TASK` (em vez de `ESP_TIMER_ISR`) garante isso.

---

## 8. Perguntas sobre rede e backend

### "Como funciona o Wi-Fi?"

Código: [`src/network/wifi_manager.c`](../src/network/wifi_manager.c). Handler de eventos em `wifi_manager.c:17-31`. Pipeline de init em `wifi_manager.c:33-61`.


Pipeline em `wifi_manager_init`:
1. `nvs_flash_init` (esp_wifi precisa de NVS para guardar PMK)
2. `esp_netif_init` + `esp_event_loop_create_default`
3. `esp_netif_create_default_wifi_sta` (cria interface STA)
4. `esp_wifi_init`, handlers de WIFI_EVENT e IP_EVENT, `set_mode(STA)`, `set_config`, `start`

Reconexão: handler de `WIFI_EVENT_STA_DISCONNECTED` chama `esp_wifi_connect()` imediatamente.

### "E se o Wi-Fi cair durante operação?"

- Handler dispara `esp_wifi_connect()` automaticamente
- `wifi_is_connected()` retorna `false`
- `event_sender_task` lê isso antes de cada POST; se `false`, descarta evento com log
- Sistema continua operando offline (cofre, senha, alertas locais funcionam)

### "Por que `snprintf` em vez de cJSON?"

Payload tem só 4 campos fixos (`eventType`, `deviceId`, `attempts`, `uptimeMs`). Construir DOM via cJSON adiciona ~500 B de heap e complexidade. `snprintf` direto faz o JSON em 1 linha:

```c
snprintf(body, sizeof(body),
    "{\"eventType\":\"%s\",\"deviceId\":\"%s\","
    "\"attempts\":%d,\"uptimeMs\":%" PRIu64 "}",
    ev.event_type, DEVICE_ID, ev.attempts, ev.uptime_ms);
```

Bonus: demonstra manipulação de strings em C (R3 valoriza isso). Checagem de truncamento `n >= sizeof(body)` impede overflow.

### "Quais eventos são enviados ao backend?"

| Evento | Quando dispara | Payload extra |
|--------|----------------|---------------|
| `SAFE_OPENED` | Senha correta + ambiente claro | attempts=0 |
| `LIGHT_DROP_INTRUSION` | Luz cai abaixo do threshold durante janela autorizada | attempts=<raw_brightness> |
| `TOO_MANY_ATTEMPTS` | 3 senhas erradas seguidas | attempts=3 |

---

## 9. Perguntas sobre o sensor de luz (LDR)

### "Como detectam intrusão por luz?"

`task_light_monitor` lê o ADC do LDR a cada 500 ms. Se o brilho cai abaixo de `LIGHT_DARK_THRESHOLD = 1000` (de 0–4095), publica `EVT_AMBIENT_LIGHT_DROPPED` na fila.

O `safe_controller` verifica:
- Se está na janela autorizada (cofre destravado): dispara alerta de intrusão, LCD `ALERTA! AMBIENTE ESCURO`, LED vermelho, evento `LIGHT_DROP_INTRUSION` para o backend.
- Se está travado ou bloqueado: ignora (não tem sentido alertar quando está fechado).

### "Por que edge-trigger?"

Se publicássemos a cada amostra escura (a cada 500 ms), em 8 s emitiríamos 16 eventos redundantes — pressão na fila e na rede. Edge-trigger transforma "estado contínuo" em "transição", que é o que a state machine consome.

Detalhe: a flag `intrusion_already_reported` no controller dedupe ainda mais — se a luz oscila CLARO/ESCURO várias vezes na mesma janela autorizada, só o primeiro evento gera POST.

### "E se já estava escuro antes de destravar?"

Caso especial em `unlock_safe()`: amostra o LDR imediatamente. Se escuro, chama `safe_handle_ambient_light_dropped` inline (em vez de aguardar o próximo ciclo do light_monitor). Isso evita um gap onde o cofre estaria destravado por alguns ciclos sem alerta.

Bonus: deduplica notificações — em vez de mandar `SAFE_OPENED` seguido de `LIGHT_DROP_INTRUSION`, manda só o segundo (que já implica destravamento bem-sucedido).

---

## 10. Perguntas sobre o build e sdkconfig

### "Quanto ocupa o firmware?"

~953 KB (93 % da partição app de 1 MB). RAM em uso ~32 KB (9.6 % de 320 KB).

### "Por que tão grande?"

Stack ESP-IDF completo: Wi-Fi (~300 KB), HTTP client (~80 KB), TCP/IP/LWIP (~150 KB), FreeRTOS (~100 KB), ESP-IDF core (~200 KB), nosso código (~120 KB). Padrão para projetos com rede.

### "Se crescer mais não cabe?"

A partição app default é 1 MB. O chip C3 tem 4 MB. Solução: criar `partitions.csv` customizado dando 2 MB para app:
```
nvs,      data, nvs,     ,         16K,
phy_init, data, phy,     ,         4K,
factory,  app,  factory, ,         2M,
```
e adicionar `board_build.partitions = partitions.csv` no `platformio.ini`. Não precisa por enquanto.

### "Quais overrides vocês fizeram no sdkconfig?"

```
CONFIG_ESP_CONSOLE_UART_DEFAULT=y    # console pelo UART0 (TX = GPIO 21)
CONFIG_ESP_CONSOLE_SECONDARY_NONE=y  # desabilita USB-Serial-JTAG, libera GPIO 18/19
CONFIG_FREERTOS_HZ=1000              # tick 1 ms para vTaskDelay preciso
CONFIG_ESP_TASK_WDT_INIT=y           # watchdog inicializado
CONFIG_LWIP_LOCAL_HOSTNAME="cofre-c3"
```

---

## 11. Perguntas-cilada potenciais

### "Vocês usaram delay()?"

**Não.** O firmware usa `vTaskDelay(pdMS_TO_TICKS(...))` (cede CPU ao scheduler) ou `esp_rom_delay_us` (busy-wait microsegundo-preciso para timing rígido do HD44780). Nunca o `delay()` do Arduino (que bloqueia tudo).

### "Vocês usaram millis()?"

**Não.** Para timing usa `esp_timer_get_time()` (retorna µs desde boot, 64-bit, sub-ms). Convertemos para ms quando logamos.

### "Vocês usaram String?"

**Não.** Sem `<string>` C++, sem classe `String` Arduino. Apenas `char[]` C clássico. Todas as mensagens de log/LCD são string literals ou montadas com `snprintf` em buffer fixo.

### "Vocês usaram setup() e loop()?"

**Não.** Entry point ESP-IDF é `void app_main(void)`. Faz a inicialização e retorna — o scheduler FreeRTOS continua rodando as tasks. Não há `loop()`.

### "Como vocês fazem prints?"

`ESP_LOGI(TAG, ...)`, `ESP_LOGW(TAG, ...)`, `ESP_LOGE(TAG, ...)` do `esp_log.h`. Não usa `Serial.print` (Arduino). Os logs saem pelo UART0 TX (GPIO 21), capturados pelo Wokwi serial monitor.

### "Onde guardam credenciais Wi-Fi?"

Por enquanto: `#define WIFI_SSID "Wokwi-GUEST"` em `config.h`. Em produção, seria via NVS (já temos `nvs_flash_init` no pipeline). NVS permite gravar credenciais de forma persistente sem recompilar.

---

## 12. Pontos a destacar na demo

Antes da banca, ter pronto para mostrar:

1. **Build limpo:** `pio run` rodando, mostrando 0 warnings com `-Wall`.
2. **Greps de compliance:** mostrar que `grep Arduino.h | Keypad.h | LiquidCrystal_I2C | HTTPClient | ESP32Servo | ArduinoJson` em src/ retorna vazio.
3. **Wokwi simulation:** boot, digitar senha correta, mostrar servo girando, LED verde, LCD atualizando, evento chegando no backend (terminal com `docker-compose logs -f backend` visível).
4. **Bloqueio:** errar 3 vezes, mostrar LED vermelho sólido, LCD `BLOQUEADO!`, evento `TOO_MANY_ATTEMPTS`, contagem regressiva implícita no log.
5. **Intrusão:** destravar, arrastar slider do LDR para escuro, mostrar alerta `LIGHT_DROP_INTRUSION`.
6. **Código no editor:** abrir `safe_controller.c` mostrando a função `password_equal_ct` (timing-attack mitigation) e `secure_zero`.
7. **Arquitetura de drivers:** abrir `lcd_hd44780.c` mostrando a sequência init 4-bit com `esp_rom_delay_us` (timing rígido). E `keypad.c` mostrando o algoritmo de varredura.
8. **Diagrama do Wokwi:** abrir `diagram.json` mostrando o pin map físico real do C3.

---

## 13. Links rápidos

- Arquitetura geral → [`arquitetura-cofre-v2.md`](arquitetura-cofre-v2.md)
- Drivers detalhados → [`perifericos-v2.md`](perifericos-v2.md)
- Comparativo ESP32 vs C3 → [`comparativo-esp32-vs-esp32c3.html`](comparativo-esp32-vs-esp32c3.html)
- Spec técnico da reescrita → [`superpowers/specs/2026-05-20-reescrita-c-espidf-design.md`](superpowers/specs/2026-05-20-reescrita-c-espidf-design.md)
- Plano de implementação executado → [`superpowers/plans/2026-05-20-reescrita-c-espidf.md`](superpowers/plans/2026-05-20-reescrita-c-espidf.md)
- Versão anterior arquivada → [`archive/`](archive/)
