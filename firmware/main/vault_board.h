/* Board pin maps and hardware choices, selected by Kconfig (VAULT_BOARD).
 * Host test builds have no sdkconfig and get the Waveshare values. */
#pragma once

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#if defined(CONFIG_VAULT_BOARD_TDONGLE_S3)
/* LILYGO T-Dongle-S3: pins from LILYGO's wiki pin table and its
 * factory_screen / st7735 examples (github.com/Xinyuan-LilyGO/T-Dongle-S3). */
#define VAULT_BOARD_NAME            "LILYGO T-Dongle-S3"
#define VAULT_BOARD_HAS_PSRAM       0

#define VAULT_LCD_ST7735            1
#define VAULT_LCD_MOSI              3
#define VAULT_LCD_SCLK              5
#define VAULT_LCD_CS                4
#define VAULT_LCD_DC                2
#define VAULT_LCD_RST               1
#define VAULT_LCD_BL                38
#define VAULT_LCD_BL_ACTIVE_LOW     1   /* LILYGO: LCD_BK_LIGHT_ON 0 */
#define VAULT_LCD_PCLK_HZ           (20 * 1000 * 1000)
/* Landscape as LILYGO's examples draw it: 160 wide, 80 high. */
#define VAULT_LCD_HRES              160
#define VAULT_LCD_VRES              80
#define VAULT_LCD_DRAW_LINES        20
#define VAULT_DEFAULT_LCD_ROTATION  0

#define VAULT_SD_CLK                12
#define VAULT_SD_CMD                16
#define VAULT_SD_D0                 14
#define VAULT_SD_D1                 17
#define VAULT_SD_D2                 21
#define VAULT_SD_D3                 18

#define VAULT_LED_APA102            1
#define VAULT_LED_DATA_GPIO         40
#define VAULT_LED_CLOCK_GPIO        39

#else
/* Waveshare ESP32-S3-LCD-1.47 (the original board; default). */
#define VAULT_BOARD_NAME            "Waveshare ESP32-S3-LCD-1.47"
#define VAULT_BOARD_HAS_PSRAM       1

#define VAULT_LCD_ST7789            1
#define VAULT_LCD_MOSI              45
#define VAULT_LCD_SCLK              40
#define VAULT_LCD_CS                42
#define VAULT_LCD_DC                41
#define VAULT_LCD_RST               39
#define VAULT_LCD_BL                48
#define VAULT_LCD_BL_ACTIVE_LOW     0
#define VAULT_LCD_PCLK_HZ           (20 * 1000 * 1000)
#define VAULT_LCD_HRES              172
#define VAULT_LCD_VRES              320
#define VAULT_LCD_DRAW_LINES        40
#define VAULT_DEFAULT_LCD_ROTATION  180

#define VAULT_SD_CLK                14
#define VAULT_SD_CMD                15
#define VAULT_SD_D0                 16
#define VAULT_SD_D1                 18
#define VAULT_SD_D2                 17
#define VAULT_SD_D3                 21

/* Waveshare schematic: onboard WS2812B-0807 data is GPIO38. This is not the
 * 1.47B variant's LCD backlight pin map; confirm the board label. */
#define VAULT_LED_WS2812            1
#define VAULT_LED_DATA_GPIO         38
#endif
