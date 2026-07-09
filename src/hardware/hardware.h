#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

// =============================================================================
//  Hardware Abstraction Layer (HAL) - Cofre C3
//
//  Agrupa drivers de LEDs, LCD HD44780 (via PCF8574 I2C), keypad 4x3 (varredura
//  manual), servo (LEDC 50Hz) e LDR (ADC oneshot).
// =============================================================================

// -----------------------------------------------------------------------------
//  Inicialização agregada de todo o hardware (chamada uma vez por app_main).
// -----------------------------------------------------------------------------
void hardware_init(void);

// -----------------------------------------------------------------------------
//  LEDs de status
// -----------------------------------------------------------------------------
void led_green(bool on);
void led_red(bool on);
void led_green_pulse(uint32_t duration_ms);
void led_red_blink(uint8_t times, uint32_t on_ms, uint32_t off_ms);
void led_green_blink(uint8_t times, uint32_t on_ms, uint32_t off_ms);

// -----------------------------------------------------------------------------
//  LCD - helpers de UX do cofre (wrappers do driver lcd_hd44780)
// -----------------------------------------------------------------------------
void lcd_show(const char *line1, const char *line2);
void lcd_show_locked_screen(void);
void lcd_show_password_mask(size_t typed_length);

// -----------------------------------------------------------------------------
//  Keypad 4x3 (varredura manual de GPIOs)
//  Retorna 0 se nenhuma tecla pressionada, ou o char correspondente
//  ('0'-'9', '*', '#'). Faz debounce interno (50 ms entre detecções).
// -----------------------------------------------------------------------------
void keypad_init(void);
char keypad_scan(void);

// -----------------------------------------------------------------------------
//  Servo da fechadura (LEDC timer 0, 50 Hz)
//  servo_lock = 0° (trava), servo_unlock = ~90° (abre)
// -----------------------------------------------------------------------------
void servo_init(void);
void servo_lock(void);
void servo_unlock(void);

// -----------------------------------------------------------------------------
//  LDR (ADC oneshot, ADC1_CH0 = GPIO 0)
//  Retorna brilho 0..4095 (0 = escuro, 4095 = claro maximo).
//  Aplica inversão interna porque o modulo wokwi-photoresistor tem AO
//  inversamente proporcional a lux.
// -----------------------------------------------------------------------------
void ldr_init(void);
int  ldr_read_brightness(void);
