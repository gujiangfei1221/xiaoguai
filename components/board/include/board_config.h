#pragma once

#include "driver/gpio.h"

// Audio (ES7210 + ES8311, shared I2S bus)
#define BOARD_AUDIO_SAMPLE_RATE     16000

#define BOARD_I2S_MCLK              GPIO_NUM_38
#define BOARD_I2S_BCLK              GPIO_NUM_14
#define BOARD_I2S_WS                GPIO_NUM_13
#define BOARD_I2S_DIN               GPIO_NUM_12
#define BOARD_I2S_DOUT              GPIO_NUM_45

#define BOARD_I2C_SDA               GPIO_NUM_1
#define BOARD_I2C_SCL               GPIO_NUM_2
#define BOARD_ES7210_I2C_ADDR        0x82
#define BOARD_PCA9557_I2C_ADDR      0x19
#define BOARD_PCA9557_PA_BIT        1
#define BOARD_PCA9557_LCD_RST_BIT   0

// LCD ST7789 (SPI3)
#define BOARD_LCD_WIDTH             320
#define BOARD_LCD_HEIGHT            240
#define BOARD_LCD_MOSI              GPIO_NUM_40
#define BOARD_LCD_SCLK              GPIO_NUM_41
#define BOARD_LCD_DC                GPIO_NUM_39
#define BOARD_LCD_BACKLIGHT         GPIO_NUM_42
#define BOARD_LCD_MIRROR_X          true
#define BOARD_LCD_MIRROR_Y          false
#define BOARD_LCD_SWAP_XY           true

// Input / status
#define BOARD_BOOT_BUTTON           GPIO_NUM_0
#define BOARD_STATUS_LED            GPIO_NUM_48

// Recording limits
#define BOARD_MAX_RECORD_SEC        10
