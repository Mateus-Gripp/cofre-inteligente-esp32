#include "lcd_hd44780.h"
#include "config.h"

#include "driver/i2c_master.h"
#include "esp_rom_sys.h"     // esp_rom_delay_us
#include "freertos/FreeRTOS.h"

#define LCD_I2C_ADDR    0x27
#define LCD_I2C_FREQ_HZ 100000

// Bits do PCF8574 (mapeamento padrao do backpack generico HD44780-I2C)
#define LCD_BIT_RS   0x01
#define LCD_BIT_RW   0x02
#define LCD_BIT_EN   0x04
#define LCD_BIT_BL   0x08     // Backlight

// Comandos do HD44780
#define LCD_CMD_CLEAR        0x01
#define LCD_CMD_RETURN_HOME  0x02
#define LCD_CMD_ENTRY_MODE   0x06    // increment, no shift
#define LCD_CMD_DISPLAY_ON   0x0C    // display on, cursor off, blink off
#define LCD_CMD_FUNCTION_SET 0x28    // 4-bit, 2 lines, 5x8 font

static i2c_master_dev_handle_t s_lcd_dev = NULL;

// Envia 1 byte cru via I2C para o PCF8574, que repassa em paralelo para
// os pinos de controle e dado do HD44780.
static void lcd_send_raw(uint8_t byte) {
    i2c_master_transmit(s_lcd_dev, &byte, 1, pdMS_TO_TICKS(50));
}

// Envia 4 bits (nibble) ao HD44780 no modo 4-bit, com o bit RS controlando
// se eh comando (RS=0) ou dado (RS=1). Faz o pulso EN HIGH->LOW que
// latcheia os bits no controlador (borda de descida).
static void lcd_send_nibble(uint8_t nibble, uint8_t rs_bit) {
    // nibble nos bits 7-4; rs_bit em bit 0 (LCD_BIT_RS) ou 0; backlight sempre on.
    uint8_t data = (nibble & 0xF0) | LCD_BIT_BL | rs_bit;
    lcd_send_raw(data | LCD_BIT_EN);    // pulso EN HIGH
    esp_rom_delay_us(1);
    lcd_send_raw(data);                  // pulso EN LOW (borda de descida latcheia)
    esp_rom_delay_us(50);                // delay entre envios
}

// Envia 1 byte ao HD44780 em 2 nibbles (alto primeiro, baixo depois),
// porque estamos em modo 4-bit. Camada base do send_command/send_data.
static void lcd_send_byte(uint8_t byte, uint8_t rs_bit) {
    lcd_send_nibble(byte & 0xF0, rs_bit);
    lcd_send_nibble((byte << 4) & 0xF0, rs_bit);
}

// Envia um comando HD44780 (clear, set cursor, function set, etc).
static void lcd_send_command(uint8_t cmd) { lcd_send_byte(cmd, 0); }
// Envia um caractere ASCII para mostrar no display (RS=1).
static void lcd_send_data(uint8_t data)   { lcd_send_byte(data, LCD_BIT_RS); }

// Inicializa o LCD: configura barramento I2C, registra o device em 0x27
// e executa a sequencia rigida de init 4-bit do HD44780 (datasheet pag 46).
// Chamada uma vez por hardware_init().
void lcd_init(void) {
    // 1) Bus master I2C
    i2c_master_bus_config_t bus_cfg = {
        .clk_source                   = I2C_CLK_SRC_DEFAULT,
        .i2c_port                     = I2C_NUM_0,
        .scl_io_num                   = I2C_SCL_PIN,
        .sda_io_num                   = I2C_SDA_PIN,
        .glitch_ignore_cnt            = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));

    // 2) Device handle (LCD no endereco 0x27)
    i2c_device_config_t dev_cfg = {
        .scl_speed_hz   = LCD_I2C_FREQ_HZ,
        .device_address = LCD_I2C_ADDR,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &dev_cfg, &s_lcd_dev));

    // 3) Sequencia de init do HD44780 em modo 4-bit (datasheet pag 46)
    esp_rom_delay_us(50000);              // 50 ms apos power-on

    lcd_send_nibble(0x30, 0); esp_rom_delay_us(4500);
    lcd_send_nibble(0x30, 0); esp_rom_delay_us(150);
    lcd_send_nibble(0x30, 0); esp_rom_delay_us(150);
    lcd_send_nibble(0x20, 0); esp_rom_delay_us(150);   // switch para 4-bit

    lcd_send_command(LCD_CMD_FUNCTION_SET);
    lcd_send_command(LCD_CMD_DISPLAY_ON);
    lcd_send_command(LCD_CMD_CLEAR); esp_rom_delay_us(2000);
    lcd_send_command(LCD_CMD_ENTRY_MODE);
}

// Limpa o display inteiro e volta o cursor para (0,0). Aguarda 2 ms
// porque o clear do HD44780 e lento (~1.5 ms tipico).
void lcd_clear(void) {
    lcd_send_command(LCD_CMD_CLEAR);
    esp_rom_delay_us(2000);
}

// Posiciona o cursor em (row, col). row=0 ou 1 (LCD de 2 linhas);
// col=0..15 (display de 16 colunas). Proximo lcd_print escreve a partir
// dessa posicao.
void lcd_set_cursor(uint8_t row, uint8_t col) {
    // Linha 0 comeca em 0x00, linha 1 em 0x40 (offset interno do HD44780).
    uint8_t addr = (row == 0 ? 0x00 : 0x40) + col;
    lcd_send_command(0x80 | addr);
}

// Imprime uma string ASCII no LCD a partir do cursor atual. Cada
// caractere consome 1 posicao; nao faz word-wrap nem trunca - se passar
// dos 16 cols, o HD44780 escreve em memoria fora da janela visivel.
void lcd_print(const char *str) {
    while (*str) {
        lcd_send_data((uint8_t)*str++);
    }
}
