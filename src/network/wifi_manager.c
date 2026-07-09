#include "network.h"
#include "config.h"
#include "log_colors.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

static const char *TAG = "WIFI";
static volatile bool s_connected = false;

// Callback chamado pelo ESP-IDF a cada evento Wi-Fi/IP relevante.
// Trata 3 casos: STA_START (driver pronto -> conectar), STA_DISCONNECTED
// (caiu -> reconectar automaticamente) e STA_GOT_IP (sucesso -> marcar
// flag e logar IP). Executa na task default do event loop.
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "STA start, conectando...");
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_connected = false;
        ESP_LOGW(TAG, "Wi-Fi desconectado, tentando reconectar...");
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_connected = true;
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, COLOR_NETWORK "📶 IP obtido: " IPSTR COLOR_RESET, IP2STR(&event->ip_info.ip));
    }
}

// Pipeline completo de bootstrap do Wi-Fi: inicia NVS (com retry em caso
// de corrupcao), cria a interface STA, registra os handlers de eventos,
// configura SSID/senha e dispara a conexao. Retorna imediato - a conexao
// real acontece em background; use wifi_is_connected() para checar status.
// Chamada uma vez por app_main().
void wifi_manager_init(void) {
    // NVS - exigido por esp_wifi para guardar credenciais e PMK.
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    wifi_config_t wifi_cfg = {0};
    strncpy((char *)wifi_cfg.sta.ssid,     WIFI_SSID, sizeof(wifi_cfg.sta.ssid) - 1);
    strncpy((char *)wifi_cfg.sta.password, WIFI_PASS, sizeof(wifi_cfg.sta.password) - 1);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
}

// Retorna true se o Wi-Fi esta associado e com IP valido. A flag e
// atualizada pelos handlers de evento. Usada pelo event_sender_task
// antes de cada POST HTTP.
bool wifi_is_connected(void) {
    return s_connected;
}
