# Polling, Timers e Eventos — Como o Cofre Reage ao Mundo

**Para a apresentação R3 — explicação acessível das 3 técnicas que o firmware usa para reagir ao mundo, com referências exatas ao código.**

---

## 1. Analogia introdutória

Imagine que você é o porteiro de um prédio. Existem **três maneiras** de saber quando alguém precisa de algo:

1. **Polling** — você fica andando pelo corredor a cada minuto, batendo na porta de cada apartamento perguntando "precisa de alguma coisa?"
2. **Timer** — você programa um alarme: "em 5 minutos eu vou levar o pacote pro 3º andar"
3. **Interrupção / Evento** — o morador toca a campainha e você só atende quando ela toca

Cada técnica tem custo e benefício diferente:

| Técnica | Vantagem | Desvantagem |
|---|---|---|
| Polling | Simples, previsível | Gasta tempo/energia mesmo quando nada acontece |
| Timer | Preciso para coisas futuras | Precisa de hardware ou agendador |
| Interrupção | Reage só quando precisa, eficiente | Mais complexa de coordenar (concorrência) |

Um **sistema embarcado** como o Cofre Inteligente usa as três técnicas, **cada uma onde faz mais sentido**. Este documento mostra onde, como e por quê.

---

## 2. POLLING — varredura ativa

**Definição:** o firmware *pergunta repetidamente* "tem algo novo?". Se houver, processa; se não, espera um tempo e pergunta de novo.

### 2.1 Onde usamos polling no cofre

#### A) Leitura do teclado matricial

O keypad 4×3 é uma matriz de membrana: 4 linhas + 3 colunas, com botões nas intersecções. **Não há hardware capaz de "avisar" que uma tecla foi pressionada** — o firmware precisa varrer a matriz lendo o nível dos pinos.

**Código:** [`src/tasks/tasks.c:39-49`](../src/tasks/tasks.c) — a task `task_keypad_poller`:

```c
static void task_keypad_poller(void *arg) {
    (void)arg;
    for (;;) {
        char k = keypad_scan();              // pergunta: tem tecla?
        if (k != 0) {
            safe_event_t ev = { .kind = EVT_KEY_PRESSED, .payload.key_char = k };
            enqueue_safe_event(&ev);          // se tem, enfileira evento
        }
        vTaskDelay(pdMS_TO_TICKS(KEYPAD_POLL_PERIOD_MS));   // espera 20 ms
    }
}
```

A cada **20 ms** (`KEYPAD_POLL_PERIOD_MS` em [`src/config.h:92`](../src/config.h)), a task acorda, faz a varredura, e dorme de novo.

**Como a varredura funciona** ([`src/hardware/keypad.c:61-78`](../src/hardware/keypad.c)):

```c
char keypad_scan(void) {
    for (int r = 0; r < KEYPAD_ROWS; r++) {
        gpio_set_level(row_pins[r], 0);    // baixa a linha r
        esp_rom_delay_us(50);              // espera o sinal estabilizar
        for (int c = 0; c < KEYPAD_COLS; c++) {
            if (gpio_get_level(col_pins[c]) == 0) {
                return layout[r][c];        // achou tecla pressionada
            }
        }
        gpio_set_level(row_pins[r], 1);    // restaura a linha
    }
    return 0;
}
```

**Analogia:** é como bater na porta de cada quarto perguntando "tem alguém aqui apertando algo?". Faz isso 50 vezes por segundo (a cada 20 ms).

**Por que polling e não interrupção?** O teclado de membrana é **passivo** — não tem eletrônica interna para gerar sinal. O ESP32 *poderia* configurar interrupções de borda nas colunas, mas:
- Ainda assim teria que varrer as linhas para saber QUAL tecla (a coluna sozinha só diz "alguma tecla pressionada")
- 50 ms de latência (humano) é muito maior que 20 ms (nosso scan) — não há ganho perceptível
- Polling simplifica o tratamento de teclas simultâneas (ghosting)

#### B) Leitura do sensor de luz (LDR)

O LDR é um divisor de tensão analógico ligado ao ADC. O ESP32-C3 **não tem hardware para gerar interrupção quando a tensão muda** (não no oneshot mode usado aqui).

**Código:** [`src/tasks/tasks.c:51-83`](../src/tasks/tasks.c) — `task_light_monitor`:

```c
static void task_light_monitor(void *arg) {
    bool was_dark = false;
    for (;;) {
        int brightness = ldr_read_brightness();           // ADC oneshot read
        bool is_dark = brightness < LIGHT_DARK_THRESHOLD;

        // Edge-trigger: só publica quando há TRANSIÇÃO claro→escuro
        if (is_dark && !was_dark) {
            safe_event_t ev = { .kind = EVT_AMBIENT_LIGHT_DROPPED, ... };
            enqueue_safe_event(&ev);
        }
        was_dark = is_dark;
        vTaskDelay(pdMS_TO_TICKS(LIGHT_SAMPLE_INTERVAL_MS));  // espera 500 ms
    }
}
```

A cada **500 ms** (`LIGHT_SAMPLE_INTERVAL_MS` em [`src/config.h:39`](../src/config.h)), lê o LDR, decide se o ambiente está escuro, e — **se houve transição** — publica um evento.

**Otimização "edge-trigger":** mesmo sendo polling, não enviamos um evento a cada amostra. Só publicamos quando o estado **muda** (claro → escuro). Isso reduz pressão na fila e no Wi-Fi. É o melhor dos dois mundos: simplicidade do polling + parcimônia do evento.

### 2.2 Resumo do polling no cofre

| O que | Período | Onde no código |
|---|---|---|
| Keypad 4×3 | 20 ms | [`src/tasks/tasks.c:39-49`](../src/tasks/tasks.c) → [`src/hardware/keypad.c:61-78`](../src/hardware/keypad.c) |
| LDR (sensor de luz) | 500 ms | [`src/tasks/tasks.c:51-83`](../src/tasks/tasks.c) → [`src/hardware/periph.c:130-134`](../src/hardware/periph.c) |

---

## 3. TIMER — alarme do hardware

**Definição:** o firmware **programa um relógio do chip** para disparar uma ação no futuro. Enquanto isso, a CPU pode dormir ou fazer outras coisas.

### 3.1 Onde usamos timers no cofre

#### A) Janela autorizada de 8 segundos

Quando o usuário acerta a senha, o cofre destrava. Depois de **8 segundos** sem nova interação, trava automaticamente.

**Não queremos** fazer polling do tipo "passou 1 segundo? passou 2 segundos? passou 3 segundos?..." — isso ocuparia CPU à toa. Em vez disso, programamos um **timer de hardware** do ESP32-C3 (`esp_timer`):

**Código:** [`src/core/safe_controller.c:78-81`](../src/core/safe_controller.c):

```c
static void start_authorized_window_timer(void) {
    esp_timer_stop(s_authorized_window_timer);
    esp_timer_start_once(s_authorized_window_timer, (uint64_t)OPEN_TIME_MS * 1000);
}
```

`OPEN_TIME_MS = 8000` (em [`src/config.h:26`](../src/config.h)) → o timer dispara em 8.000.000 microssegundos. A CPU continua livre para processar teclas, monitorar luz, etc.

**Quando o timer expira**, um callback é executado ([`src/core/safe_controller.c:68-71`](../src/core/safe_controller.c)):

```c
static void on_authorized_window_expired(void *arg) {
    safe_event_enqueue_authorized_window_expired();  // enfileira evento
}
```

O callback é simples: só publica um evento na fila. Quem realmente trata o evento (apaga LED, fecha o servo, atualiza LCD) é o controller — em outra task, longe do contexto do timer.

#### B) Bloqueio de 20 segundos após 3 erros

Mesma técnica, outro timer: `s_blocked_period_timer` (em [`src/core/safe_controller.c:84-87`](../src/core/safe_controller.c)).

`BLOCK_TIME_MS = 20000` ([`src/config.h:25`](../src/config.h)) → dispara em 20 segundos. Callback: [`src/core/safe_controller.c:73-76`](../src/core/safe_controller.c).

#### C) PWM do servo (timer LEDC, hardware puro)

O servo precisa de pulsos PWM a **50 Hz precisos** (período de 20 ms). Se a CPU tivesse que gerar isso por software (toggle de GPIO em loop), gastaria muito tempo e teria jitter.

Em vez disso, configuramos o periférico **LEDC** do ESP32-C3, que tem um timer dedicado em silício:

**Código:** [`src/hardware/periph.c:82-100`](../src/hardware/periph.c):

```c
void servo_init(void) {
    ledc_timer_config_t timer_cfg = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .timer_num       = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_13_BIT,
        .freq_hz         = 50,                    // 50 Hz fixo
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&timer_cfg);
    // ...
}
```

Depois disso, o hardware gera os pulsos **sozinho, sem CPU envolvida**. O firmware só ajusta o "duty cycle" quando quer mudar a posição do servo.

### 3.2 Resumo dos timers no cofre

| O que | Tipo | Quando dispara | Onde no código |
|---|---|---|---|
| Janela autorizada (8 s) | `esp_timer` software (sobre hardware RTC) | 1 vez, 8 s após destravar | [`src/core/safe_controller.c:78-81`](../src/core/safe_controller.c), callback em `:68-71` |
| Bloqueio (20 s) | `esp_timer` software | 1 vez, 20 s após 3º erro | [`src/core/safe_controller.c:84-87`](../src/core/safe_controller.c), callback em `:73-76` |
| Servo PWM (50 Hz) | LEDC timer hardware | Contínuo, automático | [`src/hardware/periph.c:82-100`](../src/hardware/periph.c) |

**Diferença entre `esp_timer` e LEDC timer:**
- `esp_timer` é um agendador de software que roda em cima do RTC do chip. Dispara callbacks em uma task dedicada do ESP-IDF.
- LEDC é um periférico de hardware dedicado a gerar PWM. Após configurado, opera independentemente da CPU.

---

## 4. INTERRUPÇÃO / EVENTOS — reação só quando algo acontece

**Definição:** o firmware **dorme** (não gasta CPU) até que um sinal de hardware ou de software o **acorde**. Quando acorda, processa o evento e dorme de novo.

Esta é a técnica mais eficiente em termos de CPU, mas a mais complexa de coordenar.

### 4.1 Eventos de Wi-Fi (callbacks)

Quando o chip se conecta a uma rede Wi-Fi, há uma sequência de etapas (autenticação, associação, DHCP, ...). Em vez de fazer polling do tipo "já conectou? já conectou? já conectou?", **registramos callbacks** que o stack do ESP-IDF chama quando cada etapa acontece.

**Código:** [`src/network/wifi_manager.c:17-31`](../src/network/wifi_manager.c) — handler:

```c
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();                                // começou: conecte
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_connected = false;
        esp_wifi_connect();                                // caiu: reconecte
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_connected = true;                                // pegou IP: pronto!
    }
}
```

**Registro do handler** em [`src/network/wifi_manager.c:48-51`](../src/network/wifi_manager.c):

```c
esp_event_handler_instance_register(
    WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL);
esp_event_handler_instance_register(
    IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL);
```

**Como funciona internamente:** o driver Wi-Fi do ESP-IDF tem suas próprias tasks e interrupções de hardware (radio, MAC, DMA). Quando uma etapa termina, ele chama nosso handler. **Não precisamos saber dos detalhes** — só registramos "se acontecer X, me chame".

### 4.2 Filas FreeRTOS (eventos entre tasks)

A task `task_safe_controller` é a única que processa eventos do cofre (teclas, transições de luz, expiração de timers). Em vez de fazer polling de cada possível fonte, ela **bloqueia em uma fila** até que algum evento chegue:

**Código:** [`src/tasks/tasks.c:85-107`](../src/tasks/tasks.c):

```c
static void task_safe_controller(void *arg) {
    safe_event_t ev;
    for (;;) {
        if (xQueueReceive(s_safe_event_queue, &ev, portMAX_DELAY) != pdTRUE) continue;
        //                                       ^^^^^^^^^^^^^^^
        //                                       dorme até evento chegar

        switch (ev.kind) {
            case EVT_KEY_PRESSED:                safe_handle_key_pressed(...); break;
            case EVT_AMBIENT_LIGHT_DROPPED:      safe_handle_ambient_light_dropped(...); break;
            case EVT_AUTHORIZED_WINDOW_EXPIRED:  safe_handle_authorized_window_expired(); break;
            case EVT_BLOCKED_PERIOD_ENDED:       safe_handle_blocked_period_ended(); break;
        }
    }
}
```

`portMAX_DELAY` significa "espere indefinidamente" — a task fica **completamente sem usar CPU** até alguém enfileirar um evento.

**Quem enfileira:**
- A task do keypad ([`src/tasks/tasks.c:39-49`](../src/tasks/tasks.c)) enfileira `EVT_KEY_PRESSED`
- A task do light_monitor ([`src/tasks/tasks.c:51-83`](../src/tasks/tasks.c)) enfileira `EVT_AMBIENT_LIGHT_DROPPED`
- Os callbacks dos `esp_timer` ([`src/core/safe_controller.c:68-76`](../src/core/safe_controller.c)) enfileiram `EVT_AUTHORIZED_WINDOW_EXPIRED` ou `EVT_BLOCKED_PERIOD_ENDED`

**Esse padrão é poderoso:** múltiplas fontes de evento, um único consumidor. Sem necessidade de mutex/lock porque só uma task escreve o estado do cofre.

### 4.3 Resumo de eventos no cofre

| Fonte do evento | Mecanismo | Onde no código |
|---|---|---|
| Wi-Fi conectou / caiu | `esp_event` callbacks | [`src/network/wifi_manager.c:17-31`](../src/network/wifi_manager.c) |
| esp_timer expirou | Callback do esp_timer service | [`src/core/safe_controller.c:68-76`](../src/core/safe_controller.c) |
| Eventos do cofre | FreeRTOS queue (`xQueueReceive`) | [`src/tasks/tasks.c:85-107`](../src/tasks/tasks.c) |
| Eventos para o backend | FreeRTOS queue HTTP | [`src/network/event_sender.c`](../src/network/event_sender.c) |

---

## 5. Comparação rápida das 3 técnicas no Cofre

```
┌─────────────────┬─────────────┬──────────────┬───────────────────┐
│    Componente   │   Polling   │    Timer     │  Evento/Callback  │
├─────────────────┼─────────────┼──────────────┼───────────────────┤
│  Keypad         │  ✅ 20 ms    │              │                   │
│  LDR            │  ✅ 500 ms   │              │                   │
│  Servo PWM      │              │  ✅ LEDC 50Hz │                   │
│  Janela 8 s     │              │  ✅ esp_timer │                   │
│  Bloqueio 20 s  │              │  ✅ esp_timer │                   │
│  Wi-Fi conexão  │              │              │  ✅ esp_event      │
│  Inter-tasks    │              │              │  ✅ FreeRTOS queue │
└─────────────────┴─────────────┴──────────────┴───────────────────┘
```

---

## 6. Por que essa mistura é a "engenharia" do projeto

A escolha de qual técnica usar **não é arbitrária**. Cada periférico tem uma característica que favorece uma técnica:

- **Polling** para sensores **passivos** sem hardware de notificação (keypad, LDR oneshot)
- **Timer** para coisas que precisam acontecer **no futuro** em momento específico (auto-lock 8 s, fim do bloqueio 20 s, PWM 50 Hz)
- **Evento** para coisas que **podem acontecer a qualquer momento** mas raramente (Wi-Fi caiu, tecla foi pressionada, timer expirou)

**Mistura inteligente das três** = sistema responsivo, eficiente em CPU e fácil de raciocinar.

### Comparação com a versão Arduino original

A versão R1/R2 (Arduino) tinha o **slide-switch** (sensor de porta aberta/fechada) que usava uma **interrupção de hardware GPIO real** (`attachInterrupt` em modo `CHANGE`). Essa era a única interrupção "raw" do projeto.

Removemos o slide-switch na migração para o C3 por pin shortage, então hoje **não temos ISRs (interrupt service routines) em código de aplicação**. Mas temos o padrão **event-driven** completo via `esp_event`, callbacks de `esp_timer` e filas FreeRTOS — que **são construídos por baixo de ISRs reais** no nível do driver do ESP-IDF.

Em outras palavras: a interrupção continua existindo, só que **abstraída** em uma API de mais alto nível (callbacks) que é mais fácil e mais segura de usar.

---

## 7. Resumo executivo (para slide)

1. **Polling** → quando o sensor é passivo (keypad, LDR). Custo: CPU acordando periodicamente.
2. **Timer** → quando precisa contar tempo sem ocupar CPU (auto-lock, bloqueio, PWM). Custo: hardware/scheduler dedicado.
3. **Evento/Callback** → quando reagimos a um sinal externo ou inter-task (Wi-Fi, queue). Custo: complexidade de coordenação.

**No Cofre, as três aparecem juntas, cada uma onde faz mais sentido.** O firmware é mais eficiente do que se usasse só polling, e mais simples do que se usasse só interrupções.

---

## 8. Links para o código (referência rápida)

| Conceito | Arquivo | Linhas |
|---|---|---|
| **Polling do keypad** | `src/tasks/tasks.c` | 39–49 |
| **Algoritmo de scan** | `src/hardware/keypad.c` | 61–78 |
| **Polling do LDR** | `src/tasks/tasks.c` | 51–83 |
| **Leitura ADC do LDR** | `src/hardware/periph.c` | 130–134 |
| **Timer 8 s (janela autorizada)** — armar | `src/core/safe_controller.c` | 78–81 |
| **Timer 8 s** — callback | `src/core/safe_controller.c` | 68–71 |
| **Timer 20 s (bloqueio)** — armar | `src/core/safe_controller.c` | 84–87 |
| **Timer 20 s** — callback | `src/core/safe_controller.c` | 73–76 |
| **Criação dos esp_timers** | `src/core/safe_controller.c` | 183–199 |
| **PWM do servo (LEDC)** | `src/hardware/periph.c` | 82–100 |
| **Wi-Fi event handler** | `src/network/wifi_manager.c` | 17–31 |
| **Registro do handler** | `src/network/wifi_manager.c` | 48–51 |
| **Consumer de fila (controller)** | `src/tasks/tasks.c` | 85–107 |
| **Criação da fila** | `src/tasks/tasks.c` | 119–127 |
