#include "network.h"
#include "config.h"
#include "log_colors.h"

#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include <string.h>
#include <inttypes.h>

static const char *TAG = "EVTSND";

#define EVENT_TYPE_MAX_LENGTH 31

typedef struct {
    char     event_type[EVENT_TYPE_MAX_LENGTH + 1];
    int      attempts;
    uint64_t uptime_ms;
} outbound_event_t;

static QueueHandle_t s_outbound_queue = NULL;

// Producer da fila de eventos HTTP. Chamada pelo safe_controller para
// notificar SAFE_OPENED, TOO_MANY_ATTEMPTS ou LIGHT_DROP_INTRUSION.
// Nao bloqueia: se a fila estiver cheia, descarta o evento e loga.
// Retorna true se o evento foi enfileirado com sucesso.
bool event_sender_enqueue(const char *event_type, int attempts) {
    if (s_outbound_queue == NULL) return false;

    outbound_event_t ev = {0};
    strncpy(ev.event_type, event_type, EVENT_TYPE_MAX_LENGTH);
    ev.event_type[EVENT_TYPE_MAX_LENGTH] = '\0';
    ev.attempts  = attempts;
    ev.uptime_ms = esp_timer_get_time() / 1000;

    ESP_LOGI(TAG, COLOR_NETWORK "📤 Enfileirando evento HTTP: %s (attempts=%d)" COLOR_RESET,
             event_type, attempts);
    if (xQueueSend(s_outbound_queue, &ev, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Fila cheia, evento descartado: %s", event_type);
        return false;
    }
    return true;
}

// Faz o POST HTTP sincrono de um evento para o backend Node.
// Monta JSON via snprintf (sem cJSON), define headers Content-Type e
// Authorization Bearer, e executa esp_http_client_perform. Bloqueia
// ate ter resposta ou timeout (HTTP_TIMEOUT_MS = 3000). Chamada apenas
// dentro da event_sender_task (consumer da fila).
static void post_event_blocking(const outbound_event_t *ev) {
    if (!wifi_is_connected()) {
        ESP_LOGW(TAG, "Sem Wi-Fi, descartando: %s", ev->event_type);
        return;
    }

    // Monta JSON via snprintf (sem cJSON).
    char body[256];
    int n = snprintf(body, sizeof(body),
        "{\"eventType\":\"%s\",\"deviceId\":\"%s\","
        "\"attempts\":%d,\"uptimeMs\":%" PRIu64 "}",
        ev->event_type, DEVICE_ID, ev->attempts, ev->uptime_ms);
    if (n < 0 || n >= (int)sizeof(body)) {
        ESP_LOGE(TAG, "Body JSON estourou o buffer (n=%d)", n);
        return;
    }

    esp_http_client_config_t cfg = {
        .url                   = BACKEND_URL,
        .method                = HTTP_METHOD_POST,
        .timeout_ms            = HTTP_TIMEOUT_MS,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        ESP_LOGE(TAG, "esp_http_client_init falhou");
        return;
    }

    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Authorization", "Bearer " API_TOKEN);
    esp_http_client_set_post_field(client, body, strlen(body));

    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        int status = esp_http_client_get_status_code(client);
        ESP_LOGI(TAG, COLOR_NETWORK "📡 POST %s status=%d" COLOR_RESET, ev->event_type, status);
    } else {
        ESP_LOGW(TAG, "POST %s falhou: %s", ev->event_type, esp_err_to_name(err));
    }
    esp_http_client_cleanup(client);
}

// Loop principal da task de envio HTTP. Bloqueia indefinidamente em
// xQueueReceive ate ter um evento na fila, entao chama
// post_event_blocking() para enviar. Single-consumer da s_outbound_queue.
static void event_sender_task(void *arg) {
    outbound_event_t ev;
    for (;;) {
        if (xQueueReceive(s_outbound_queue, &ev, portMAX_DELAY) == pdTRUE) {
            post_event_blocking(&ev);
        }
    }
}

// Cria a fila de eventos HTTP (8 slots) e da spawn na event_sender_task.
// Chamada uma vez por app_main(), depois do wifi_manager_init.
void event_sender_init(void) {
    s_outbound_queue = xQueueCreate(OUTBOUND_EVENT_QUEUE_DEPTH, sizeof(outbound_event_t));
    configASSERT(s_outbound_queue != NULL);

    xTaskCreate(event_sender_task, "evtSender", TASK_STACK_NETWORK_BYTES,
                NULL, TASK_PRIORITY_NETWORK, NULL);
}
