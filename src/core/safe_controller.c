#include "safe_controller.h"
#include "config.h"
#include "hardware.h"
#include "log_colors.h"
#include "network.h"
#include "tasks.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>

static const char *TAG = "CTRL";

// =============================================================================
//  Estado interno (single-writer = sem mutex)
//
//  TODAS as variáveis abaixo são mutadas EXCLUSIVAMENTE dentro da
//  task_safe_controller (tasks.c), que é a única consumidora da
//  safe_event_queue. Os produtores (task_keypad_poller, task_light_monitor,
//  callbacks dos esp_timer) só publicam eventos na fila — nunca tocam estes
//  estáticos. Por isso não precisamos de mutex/semáforo: o modelo é serializado
//  pela fila, não por exclusão mútua.
//
//  Invariante crítico: qualquer função abaixo declarada como handler público
//  (safe_handle_*) ou helper privado SÓ pode ser chamada de dentro da
//  controller task. Quebrar isso reintroduz race conditions.
// =============================================================================
static char     s_typed_password[PASSWORD_MAX_LENGTH + 1] = {0};
static size_t   s_typed_length = 0;
static bool     s_is_locked = true;
static bool     s_is_blocked = false;
static bool     s_is_authorized_window = false;
static bool     s_intrusion_already_reported = false;
static int      s_failed_attempts = 0;
static uint64_t s_authorized_window_started_at_us = 0;
static uint64_t s_blocked_period_started_at_us = 0;

static esp_timer_handle_t s_authorized_window_timer = NULL;
static esp_timer_handle_t s_blocked_period_timer    = NULL;

// =============================================================================
//  Helpers
// =============================================================================
// Zeragem segura de uma regiao de memoria. O ponteiro volatile impede
// o compilador de remover a escrita como "dead store" (otimizacao -O2
// faria isso). Usado para apagar a senha digitada apos validacao.
static void secure_zero(void *p, size_t n) {
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n--) *v++ = 0;
}

// Limpa o buffer da senha digitada e zera o contador. Garante que a senha
// nao fique residual em RAM apos validacao (mesmo que falha).
static void clear_typed_password(void) {
    secure_zero(s_typed_password, sizeof(s_typed_password));
    s_typed_length = 0;
}

// Compara a senha digitada com a esperada em TEMPO CONSTANTE (mitigacao
// de timing attack): percorre TODO o buffer mesmo se ja encontrou
// diferenca, e usa XOR acumulado em volatile int para impedir o
// compilador de fazer short-circuit. Retorna true se senhas iguais.
static bool password_equal_ct(const char *typed, size_t len, const char *expected) {
    size_t exp_len = strlen(expected);
    if (len != exp_len) return false;
    volatile int diff = 0;
    for (size_t i = 0; i < len; i++) diff |= typed[i] ^ expected[i];
    return diff == 0;
}

// Callback chamado pelo esp_timer service quando os 8s da janela
// autorizada expiram. NAO mexe no estado direto: enfileira evento para
// a controller task processar (mantem single-writer).
static void on_authorized_window_expired(void *arg) {
    (void)arg;
    safe_event_enqueue_authorized_window_expired();
}

// Callback chamado pelo esp_timer service quando os 20s do bloqueio
// terminam. Idem ao anterior: so enfileira evento.
static void on_blocked_period_expired(void *arg) {
    (void)arg;
    safe_event_enqueue_blocked_period_ended();
}

// Para o timer da janela autorizada (caso esteja rodando) e arma de novo
// com OPEN_TIME_MS (8000 ms). Chamada em unlock_safe().
static void start_authorized_window_timer(void) {
    esp_timer_stop(s_authorized_window_timer);
    esp_timer_start_once(s_authorized_window_timer, (uint64_t)OPEN_TIME_MS * 1000);
    ESP_LOGI(TAG, COLOR_TIMER "⏳ Timer armado: janela autorizada de %lu ms" COLOR_RESET,
             (unsigned long)OPEN_TIME_MS);
}

// Para o timer do periodo de bloqueio e arma de novo com BLOCK_TIME_MS
// (20000 ms). Chamada em enter_blocked_mode().
static void start_blocked_period_timer(void) {
    esp_timer_stop(s_blocked_period_timer);
    esp_timer_start_once(s_blocked_period_timer, (uint64_t)BLOCK_TIME_MS * 1000);
    ESP_LOGI(TAG, COLOR_TIMER "⏳ Timer armado: bloqueio de %lu ms" COLOR_RESET,
             (unsigned long)BLOCK_TIME_MS);
}

// Retorna o uptime atual em milissegundos. Util para medir duracoes
// reais das janelas (vs valor configurado em config.h).
static uint64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// =============================================================================
//  Transições de estado
// =============================================================================
// Aplica o estado fisico do cofre (servo + LED verde + LCD) conforme o
// parametro. Single source of truth para a transicao TRAVADO <-> DESTRAVADO.
static void apply_locked_state(bool locked) {
    s_is_locked = locked;
    if (locked) {
        servo_lock();
        led_green(false);
        ESP_LOGI(TAG, COLOR_LOCK "🔒 TRAVADO" COLOR_RESET);
        lcd_show_locked_screen();
    } else {
        servo_unlock();
        led_green(true);
        ESP_LOGI(TAG, COLOR_UNLOCK "🔓 DESTRAVADO" COLOR_RESET);
        lcd_show("ACESSO LIBERADO", "* para trancar");
    }
}

// Transicao para o estado BLOQUEADO apos 3 senhas erradas. Arma o timer
// de 20s, ativa LED vermelho, mostra "BLOQUEADO!" no LCD e dispara o
// evento HTTP TOO_MANY_ATTEMPTS para o backend (que vira SMS no Twilio).
static void enter_blocked_mode(void) {
    s_is_blocked = true;
    clear_typed_password();
    s_blocked_period_started_at_us = esp_timer_get_time();
    start_blocked_period_timer();

    ESP_LOGI(TAG, COLOR_ALERT "🚨 BLOQUEADO por excesso de tentativas" COLOR_RESET);
    lcd_show("BLOQUEADO!", "Aguarde 20s");
    led_red(true);
    event_sender_enqueue("TOO_MANY_ATTEMPTS", s_failed_attempts);
}

// Transicao para o estado DESTRAVADO apos senha correta. Reseta o contador
// de tentativas, arma o timer da janela de 8s, abre o servo e amostra
// o LDR para enviar SAFE_OPENED (ou LIGHT_DROP_INTRUSION se ja escuro).
static void unlock_safe(void) {
    s_failed_attempts = 0;
    s_is_authorized_window = true;
    s_intrusion_already_reported = false;
    s_authorized_window_started_at_us = esp_timer_get_time();
    start_authorized_window_timer();

    led_red(false);
    apply_locked_state(false);

    // Amostra o LDR imediatamente para cobrir dois casos:
    //  1) Edge-trigger gap: se já estava escuro antes da senha correta, o
    //     light_monitor não vai gerar transição claro->escuro, então ninguém
    //     alertaria. Amostragem ativa aqui resolve.
    //  2) Deduplicação de notificações no backend: se já está escuro, emite
    //     LIGHT_DROP_INTRUSION em vez de SAFE_OPENED — evita 2 POSTs (e 2 SMS
    //     no Twilio) quase simultâneos para o mesmo evento.
    //
    // Chamada DIRETA (sem enfileirar via enqueue_safe_event): estamos dentro
    // da controller task, que é o único writer do estado. Enfileirar e
    // depender do scheduler reprocessar o evento na próxima iteração só
    // adicionaria latência sem ganho — o invariante single-writer não é
    // violado porque continuamos na mesma task.
    int initial_brightness = ldr_read_brightness();
    bool is_initially_dark = initial_brightness < LIGHT_DARK_THRESHOLD;
    if (is_initially_dark) {
        safe_handle_ambient_light_dropped(initial_brightness);
    } else {
        event_sender_enqueue("SAFE_OPENED", 0);
    }
}

// Trata uma senha incorreta: incrementa contador, atualiza LCD com
// "Tentativa N/3", pisca LED vermelho e aguarda 800ms para o usuario ler.
// Se foi a 3a tentativa, dispara enter_blocked_mode() em vez disso.
static void deny_access(void) {
    s_failed_attempts++;
    ESP_LOGI(TAG, COLOR_ALERT "❌ Senha incorreta %d/%d" COLOR_RESET,
             s_failed_attempts, MAX_ATTEMPTS);

    char line2[17];
    snprintf(line2, sizeof(line2), "Tentativa %d/%d", s_failed_attempts, MAX_ATTEMPTS);
    lcd_show("SENHA INCORRETA", line2);

    if (s_failed_attempts >= MAX_ATTEMPTS) {
        enter_blocked_mode();
        return;
    }

    led_red_blink(3, 180, 100);
    vTaskDelay(pdMS_TO_TICKS(800));
    lcd_show_locked_screen();
}

// Valida a senha digitada e despacha para unlock_safe() ou deny_access().
// Limpa o buffer em qualquer caso (secure_zero) para nao deixar senha
// em RAM apos validacao.
static void evaluate_typed_password(void) {
    ESP_LOGI(TAG, "🔍 Validando senha (comparacao constant-time, %u digitos)",
             (unsigned)s_typed_length);
    if (password_equal_ct(s_typed_password, s_typed_length, CORRECT_PASSWORD)) {
        ESP_LOGI(TAG, COLOR_UNLOCK "✅ Senha CORRETA - destravando cofre" COLOR_RESET);
        unlock_safe();
    } else {
        ESP_LOGI(TAG, COLOR_ALERT "❌ Senha INCORRETA" COLOR_RESET);
        deny_access();
    }
    clear_typed_password();
}

// =============================================================================
//  API publica
// =============================================================================
// Inicializa o controlador do cofre: cria os 2 esp_timers one-shot
// (janela autorizada de 8s + periodo de bloqueio de 20s), aplica o
// estado inicial TRAVADO e loga instrucoes ao usuario. Chamada uma vez
// por app_main(), depois do wifi/event_sender e antes do tasks_init.
void safe_controller_init(void) {
    const esp_timer_create_args_t auth_args = {
        .callback        = &on_authorized_window_expired,
        .arg             = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name            = "auth_window",
        .skip_unhandled_events = false,
    };
    ESP_ERROR_CHECK(esp_timer_create(&auth_args, &s_authorized_window_timer));

    const esp_timer_create_args_t blocked_args = {
        .callback        = &on_blocked_period_expired,
        .arg             = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name            = "blocked",
        .skip_unhandled_events = false,
    };
    ESP_ERROR_CHECK(esp_timer_create(&blocked_args, &s_blocked_period_timer));

    apply_locked_state(true);
    ESP_LOGI(TAG, "Pronto. Digite a senha e pressione #");
    ESP_LOGI(TAG, "Use * para limpar e # para confirmar");
}

// Handler do evento EVT_KEY_PRESSED. Trata cada tecla conforme o estado
// atual: ignora se bloqueado; '*' tranca quando destravado ou limpa
// buffer quando travado; '#' valida a senha; digitos 0-9 vao para o
// buffer (com limites soft/hard de tamanho).
void safe_handle_key_pressed(char key) {
    if (s_is_blocked) {
        ESP_LOGI(TAG, "Tecla ignorada: bloqueado");
        return;
    }

    if (!s_is_locked) {
        if (key == '*') {
            clear_typed_password();
            s_is_authorized_window = false;
            esp_timer_stop(s_authorized_window_timer);
            apply_locked_state(true);
        }
        return;
    }

    if (key == '*') {
        clear_typed_password();
        lcd_show_password_mask(0);
        led_green_blink(2, 80, 60);
        return;
    }

    if (key == '#') {
        if (s_typed_length == 0) return;
        lcd_show("VALIDANDO...", "");
        led_green_pulse(120);
        evaluate_typed_password();
        return;
    }

    const size_t soft_limit = strlen(CORRECT_PASSWORD);
    if (key >= '0' && key <= '9' &&
        s_typed_length < soft_limit && s_typed_length < PASSWORD_MAX_LENGTH) {
        s_typed_password[s_typed_length++] = key;
        s_typed_password[s_typed_length] = '\0';
        lcd_show_password_mask(s_typed_length);
        led_green_pulse(60);
    }
}

// Handler do evento EVT_AMBIENT_LIGHT_DROPPED. So dispara alerta de
// intrusao se estamos na janela autorizada (cofre aberto) e ainda nao
// reportamos. Acende LED vermelho, atualiza LCD e envia evento HTTP
// LIGHT_DROP_INTRUSION para o backend.
void safe_handle_ambient_light_dropped(int raw_level) {
    if (!s_is_authorized_window) return;
    if (s_intrusion_already_reported) return;

    s_intrusion_already_reported = true;
    led_red(true);
    ESP_LOGI(TAG, COLOR_ALERT "🚨 LUZ BAIXA detectada (brilho=%d) com cofre aberto" COLOR_RESET, raw_level);
    lcd_show("ALERTA!", "AMBIENTE ESCURO");
    event_sender_enqueue("LIGHT_DROP_INTRUSION", raw_level);
}

// Handler do evento EVT_AUTHORIZED_WINDOW_EXPIRED (disparado pelo
// esp_timer quando os 8s da janela autorizada terminam). Tranca o cofre
// automaticamente e loga a duracao real (auditoria de precisao do timer).
void safe_handle_authorized_window_expired(void) {
    if (!s_is_authorized_window) return;
    s_is_authorized_window = false;

    s_intrusion_already_reported = false;
    led_red(false);
    apply_locked_state(true);

    uint64_t elapsed_ms = now_ms() - (s_authorized_window_started_at_us / 1000);
    ESP_LOGI(TAG, COLOR_TIMER "⏰ Janela autorizada encerrada - duracao real: %llu ms" COLOR_RESET,
             elapsed_ms);
}

// Handler do evento EVT_BLOCKED_PERIOD_ENDED (disparado pelo esp_timer
// quando os 20s do bloqueio terminam). Sai do estado bloqueado, reseta
// contador de tentativas, apaga LED vermelho e mostra tela inicial.
void safe_handle_blocked_period_ended(void) {
    if (!s_is_blocked) return;
    s_is_blocked = false;
    s_failed_attempts = 0;
    led_red(false);

    uint64_t elapsed_ms = now_ms() - (s_blocked_period_started_at_us / 1000);
    ESP_LOGI(TAG, COLOR_TIMER "⏰ Bloqueio encerrado - duracao real: %llu ms" COLOR_RESET,
             elapsed_ms);
    lcd_show_locked_screen();
}
