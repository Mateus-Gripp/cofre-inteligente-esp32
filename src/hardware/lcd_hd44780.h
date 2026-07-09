#pragma once

#include <stddef.h>
#include <stdint.h>

// Driver para LCD 16x2 HD44780 conectado via expansor I2C PCF8574 (endereco 0x27).
// Init em 4-bit mode, com backlight permanentemente ligado.

void lcd_init(void);
void lcd_clear(void);
void lcd_set_cursor(uint8_t row, uint8_t col);
void lcd_print(const char *str);
