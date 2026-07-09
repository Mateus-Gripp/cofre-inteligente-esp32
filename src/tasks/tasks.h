#pragma once

#include <stdbool.h>
#include <stdint.h>

// =============================================================================
//  Orquestração FreeRTOS
//
//  Centraliza filas e criação de tasks. Produtores (keypad, light_monitor,
//  esp_timer callbacks) enfileiram safe_event_t. Consumidor (safe_controller
//  task) bloqueia em xQueueReceive e despacha para handler.
// =============================================================================

typedef enum {
    EVT_KEY_PRESSED,
    EVT_AMBIENT_LIGHT_DROPPED,
    EVT_AUTHORIZED_WINDOW_EXPIRED,
    EVT_BLOCKED_PERIOD_ENDED,
} safe_event_kind_t;

typedef struct {
    safe_event_kind_t kind;
    union {
        char key_char;
        int  light_level;
    } payload;
} safe_event_t;

bool enqueue_safe_event(const safe_event_t *event);
void tasks_init(void);

// -----------------------------------------------------------------------------
//  Helpers expostos para uso dos callbacks de esp_timer dentro do
//  safe_controller. Enfileiram os eventos correspondentes na safe_event_queue.
//  Ficam aqui (em vez de forward decl em safe_controller.c) porque a fila e
//  o protocolo de eventos pertencem ao modulo tasks.
// -----------------------------------------------------------------------------
bool safe_event_enqueue_authorized_window_expired(void);
bool safe_event_enqueue_blocked_period_ended(void);
