#pragma once

#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_dev.h"

/* esp_lcd panel driver for the ST7735S on the LILYGO T-Dongle-S3 (0.96",
 * 80x160 visible inside the controller's 132x162 RAM, BGR, inverted).
 * The panel-init values are the ones LILYGO's own T-Dongle-S3 examples send.
 *
 * x_gap/y_gap given to esp_lcd_panel_set_gap() are the panel's native
 * (portrait) offsets; the driver swaps them itself whenever swap_xy is on,
 * so every rotation lines up without the caller changing the gap. */
esp_err_t vault_lcd_new_panel_st7735(esp_lcd_panel_io_handle_t io,
                                     const esp_lcd_panel_dev_config_t *config,
                                     esp_lcd_panel_handle_t *ret_panel);
