#include "esp_log.h"

#include "hardware.h"
#include "network.h"
#include "safe_controller.h"
#include "tasks.h"

static const char *TAG = "MAIN";

// Entry point do ESP-IDF (substitui o setup() do Arduino). Inicializa as
// 4 camadas em ordem e retorna - a partir dai o scheduler do FreeRTOS
// segue rodando as 4 tasks criadas em tasks_init().
void app_main(void) {
    ESP_LOGI(TAG, "=================================");
    ESP_LOGI(TAG, "  COFRE INTELIGENTE ESP32-C3");
    ESP_LOGI(TAG, "=================================");

    hardware_init();
    wifi_manager_init();
    event_sender_init();
    safe_controller_init();
    tasks_init();

    ESP_LOGI(TAG, "Bootstrap completo. Scheduler segue rodando as tasks.");
}
