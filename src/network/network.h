#pragma once

#include <stdbool.h>

// =============================================================================
//  Camada de comunicação
//
//  Inicialização do stack Wi-Fi e envio assincrono de eventos via HTTP POST.
// =============================================================================

// -----------------------------------------------------------------------------
//  Wi-Fi - inicializa NVS + esp_netif + esp_wifi + dispara conexão.
// -----------------------------------------------------------------------------
void wifi_manager_init(void);
bool wifi_is_connected(void);

// -----------------------------------------------------------------------------
//  Event sender - enfileira evento para envio HTTP assincrono.
// -----------------------------------------------------------------------------
void event_sender_init(void);
bool event_sender_enqueue(const char *event_type, int attempts);
