#include "tasks.h"
#include "config.h"
#include "hardware.h"
#include "log_colors.h"
#include "safe_controller.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "TASKS";

static QueueHandle_t s_safe_event_queue = NULL;

// Helper publico: enfileira um safe_event na fila central. Nao bloqueia
// (timeout 0); se a fila estiver cheia, descarta o evento e loga warning.
// Usado pelas tasks produtoras (keypad, light) e pelos helpers de timer.
bool enqueue_safe_event(const safe_event_t *event) {
    if (s_safe_event_queue == NULL) return false;
    if (xQueueSend(s_safe_event_queue, event, 0) == pdTRUE) return true;
    ESP_LOGW(TAG, "safe_event_queue cheia, evento kind=%u descartado",
             (unsigned)event->kind);
    return false;
}

// Helpers chamados pelos callbacks dos esp_timer em safe_controller.c.
// Os names são exóticos pra deixar claro que pertencem ao protocolo entre
// safe_controller (declara forward) e tasks (define).
// Chamado pelo callback do esp_timer da janela autorizada (8s). Enfileira
// EVT_AUTHORIZED_WINDOW_EXPIRED para a controller task processar.
bool safe_event_enqueue_authorized_window_expired(void) {
    safe_event_t ev = { .kind = EVT_AUTHORIZED_WINDOW_EXPIRED };
    return enqueue_safe_event(&ev);
}

// Chamado pelo callback do esp_timer do periodo de bloqueio (20s). Enfileira
// EVT_BLOCKED_PERIOD_ENDED para liberar nova tentativa.
bool safe_event_enqueue_blocked_period_ended(void) {
    safe_event_t ev = { .kind = EVT_BLOCKED_PERIOD_ENDED };
    return enqueue_safe_event(&ev);
}

// -----------------------------------------------------------------------------
//  TASKS
// -----------------------------------------------------------------------------
// Task de POLLING do keypad. Roda em loop infinito chamando keypad_scan()
// a cada 20 ms; se uma tecla for detectada, enfileira EVT_KEY_PRESSED.
// Prioridade 2 (media). Stack 2 KB.
static void task_keypad_poller(void *arg) {
    (void)arg;
    for (;;) {
        char k = keypad_scan();
        if (k != 0) {
            ESP_LOGI("KEY", COLOR_KEY "🔑 tecla '%c' detectada (polling)" COLOR_RESET, k);
            safe_event_t ev = { .kind = EVT_KEY_PRESSED, .payload.key_char = k };
            enqueue_safe_event(&ev);
        }
        vTaskDelay(pdMS_TO_TICKS(KEYPAD_POLL_PERIOD_MS));
    }
}

// Task de POLLING do sensor de luz LDR. Roda em loop infinito amostrando
// o ADC a cada 500 ms. Aplica edge-trigger: so enfileira evento na
// TRANSICAO CLARO->ESCURO (justificativa abaixo). Prioridade 1 (baixa).
static void task_light_monitor(void *arg) {
    (void)arg;
    bool was_dark = false;
    for (;;) {
        int brightness = ldr_read_brightness();
        bool is_dark = brightness < LIGHT_DARK_THRESHOLD;

        if (is_dark != was_dark) {
            ESP_LOGI("LIGHT", COLOR_LIGHT "💡 %s -> %s  brilho=%d/4095" COLOR_RESET,
                     was_dark ? "ESCURO" : "CLARO",
                     is_dark  ? "ESCURO" : "CLARO", brightness);
        }

        // Edge-trigger: dispara só na transição CLARO -> ESCURO.
        //
        // Por que edge-trigger e não level-trigger: se publicássemos a cada
        // amostra escura (a cada LIGHT_SAMPLE_INTERVAL_MS = 500 ms), em uma
        // janela autorizada de 8 s emitiríamos 16 eventos AMBIENT_LIGHT_DROPPED
        // redundantes. O safe_controller usa intrusion_already_reported para
        // suprimir POSTs duplicados, então só faria filtro a posteriori — pior
        // que filtrar na origem. Edge-trigger transforma "estado contínuo" em
        // "transição", o que é exatamente o que a state machine consome.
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

// Task CONSUMER da fila central. Bloqueia em xQueueReceive (sem CPU)
// ate ter um evento; despacha cada um para o handler do safe_controller.
// Como e o unico consumer e tambem o unico writer do estado do cofre,
// nao precisa de mutex (single-writer pattern). Prioridade 3 (alta).
static void task_safe_controller(void *arg) {
    (void)arg;
    safe_event_t ev;
    for (;;) {
        if (xQueueReceive(s_safe_event_queue, &ev, portMAX_DELAY) != pdTRUE) continue;

        switch (ev.kind) {
            case EVT_KEY_PRESSED:
                ESP_LOGI(TAG, COLOR_EVENT "📥 [EVT_KEY_PRESSED] desempilhado: tecla '%c'" COLOR_RESET,
                         ev.payload.key_char);
                safe_handle_key_pressed(ev.payload.key_char);
                break;
            case EVT_AMBIENT_LIGHT_DROPPED:
                ESP_LOGI(TAG, COLOR_EVENT "📥 [EVT_AMBIENT_LIGHT_DROPPED] desempilhado: brilho=%d" COLOR_RESET,
                         ev.payload.light_level);
                safe_handle_ambient_light_dropped(ev.payload.light_level);
                break;
            case EVT_AUTHORIZED_WINDOW_EXPIRED:
                ESP_LOGI(TAG, COLOR_TIMER "⏱  [EVT_AUTHORIZED_WINDOW_EXPIRED] timer 8s disparou" COLOR_RESET);
                safe_handle_authorized_window_expired();
                break;
            case EVT_BLOCKED_PERIOD_ENDED:
                ESP_LOGI(TAG, COLOR_TIMER "⏱  [EVT_BLOCKED_PERIOD_ENDED] timer 20s disparou" COLOR_RESET);
                safe_handle_blocked_period_ended();
                break;
        }
    }
}

// -----------------------------------------------------------------------------
//  Bootstrap
//
//  Spawn de 3 tasks. A reconexao Wi-Fi NAO precisa de task supervisora porque
//  o handler de WIFI_EVENT_STA_DISCONNECTED em wifi_manager.c ja chama
//  esp_wifi_connect() automaticamente. Eliminamos task_wifi_supervisor por
//  ser dead weight (so logava).
//
//  Task event_sender_task ja foi spawn em event_sender_init() (network).
// -----------------------------------------------------------------------------
// Cria a fila central de eventos do cofre (16 slots) e da spawn em 3
// tasks: keypad poller, light monitor e safe controller. Chamada uma
// vez por app_main(), depois de safe_controller_init().
void tasks_init(void) {
    s_safe_event_queue = xQueueCreate(SAFE_EVENT_QUEUE_DEPTH, sizeof(safe_event_t));
    configASSERT(s_safe_event_queue != NULL);

    xTaskCreate(task_keypad_poller,    "keypad",    TASK_STACK_KEYPAD_BYTES,
                NULL, TASK_PRIORITY_KEYPAD,     NULL);
    xTaskCreate(task_light_monitor,    "lightMon",  TASK_STACK_LIGHT_BYTES,
                NULL, TASK_PRIORITY_LIGHT,      NULL);
    xTaskCreate(task_safe_controller,  "safeCtrl",  TASK_STACK_CONTROLLER_BYTES,
                NULL, TASK_PRIORITY_CONTROLLER, NULL);
}
