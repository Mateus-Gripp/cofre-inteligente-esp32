#pragma once

#include <stdbool.h>

// =============================================================================
//  Máquina de estados do cofre
//
//  Estados: TRAVADO -> DESTRAVADO (durante OPEN_TIME_MS) -> TRAVADO de novo.
//  Estado paralelo: BLOQUEADO por excesso de tentativas (BLOCK_TIME_MS).
//  Buffer de senha em memória estática, validação em tempo constante.
// =============================================================================

void safe_controller_init(void);

void safe_handle_key_pressed(char key);
void safe_handle_ambient_light_dropped(int raw_level);
void safe_handle_authorized_window_expired(void);
void safe_handle_blocked_period_ended(void);
