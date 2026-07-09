#pragma once

// =============================================================================
//  Codigos ANSI de cor para logs no monitor serial
//
//  O ESP_LOGI ja colore o cabecalho "I (timestamp)" em verde por default.
//  Estes macros adicionam cor INTERNA na mensagem para diferenciar categorias
//  de evento no flow do cofre - util para a defesa (cada cor sinaliza uma
//  parte do sistema).
//
//  Exemplo de uso:
//      ESP_LOGI(TAG, COLOR_KEY "tecla '%c' detectada" COLOR_RESET, k);
//
//  O Wokwi serial monitor (e a maioria dos terminais modernos) renderiza
//  esses codigos como cor real.
// =============================================================================

// Cores base ANSI
#define COLOR_RESET   "\033[0m"
#define COLOR_RED     "\033[31m"
#define COLOR_GREEN   "\033[32m"
#define COLOR_YELLOW  "\033[33m"
#define COLOR_BLUE    "\033[34m"
#define COLOR_MAGENTA "\033[35m"
#define COLOR_CYAN    "\033[36m"
#define COLOR_WHITE   "\033[37m"

// Versoes em negrito (mais destaque)
#define COLOR_BOLD_RED     "\033[1;31m"
#define COLOR_BOLD_GREEN   "\033[1;32m"
#define COLOR_BOLD_YELLOW  "\033[1;33m"
#define COLOR_BOLD_BLUE    "\033[1;34m"
#define COLOR_BOLD_MAGENTA "\033[1;35m"
#define COLOR_BOLD_CYAN    "\033[1;36m"

// =============================================================================
//  Cores semanticas - cada categoria do cofre tem sua cor
// =============================================================================
#define COLOR_KEY        COLOR_CYAN          // polling do keypad (tecla detectada)
#define COLOR_EVENT      COLOR_YELLOW        // evento desempilhado da fila
#define COLOR_TIMER      COLOR_MAGENTA       // timer armado / disparado
#define COLOR_UNLOCK     COLOR_BOLD_GREEN    // senha correta / DESTRAVADO
#define COLOR_LOCK       COLOR_GREEN         // TRAVADO
#define COLOR_ALERT      COLOR_BOLD_RED      // alarme (intrusao, bloqueio, senha errada)
#define COLOR_NETWORK    COLOR_BLUE          // Wi-Fi + HTTP
#define COLOR_LIGHT      COLOR_BOLD_YELLOW   // LDR / sensor de luz
