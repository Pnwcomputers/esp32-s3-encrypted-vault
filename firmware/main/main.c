#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/sdmmc_host.h"
#include "sdmmc_cmd.h"
#include "esp_vfs_fat.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tinyusb_cdc_acm.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"
#include "status_led.h"
#include "vault_msc.h"
#include "vault_board.h"
#if VAULT_LCD_ST7735
#include "vault_st7735.h"
#endif
#include "vault_config.h"
#include "vault_storage.h"
#include "vault_web.h"
#include "vault_ble.h"
#include "vault_runtime.h"
#include "cdc_protocol.h"
#include "driver/ledc.h"

static const char *TAG = "vault_main";

/* Pins for the board chosen in Kconfig: see vault_board.h. */
#define LCD_MOSI  VAULT_LCD_MOSI
#define LCD_SCLK  VAULT_LCD_SCLK
#define LCD_CS    VAULT_LCD_CS
#define LCD_DC    VAULT_LCD_DC
#define LCD_RST   VAULT_LCD_RST
#define LCD_BL    VAULT_LCD_BL

#define SD_CLK    VAULT_SD_CLK
#define SD_CMD    VAULT_SD_CMD
#define SD_D0     VAULT_SD_D0
#define SD_D1     VAULT_SD_D1
#define SD_D2     VAULT_SD_D2
#define SD_D3     VAULT_SD_D3

static esp_lcd_panel_io_handle_t io_handle = NULL;
static esp_lcd_panel_handle_t panel_handle = NULL;
static lv_obj_t *ui_status_label = NULL;
static lv_obj_t *ui_prompt_label = NULL;
static lv_obj_t *ui_wifi_qr = NULL; /* Join-Wi-Fi QR code (portrait Waveshare screen) */
static bool s_qr_shown;
static vault_config_t s_boot_cfg;

#if !VAULT_LCD_ST7735 && LV_USE_QRCODE
/* Wi-Fi join string for phone cameras: WIFI:T:WPA;S:<ssid>;P:<pass>;; with
 * \ ; , : " escaped (the format's special characters). */
static void wifi_qr_text(char *out, size_t size) {
    size_t n = 0;
    const char *parts[] = {"WIFI:T:WPA;S:", s_boot_cfg.wifi_ssid, ";P:", s_boot_cfg.wifi_pass,
                           s_boot_cfg.wifi_hidden ? ";H:true;;" : ";;"};
    for (size_t p = 0; p < sizeof(parts) / sizeof(parts[0]); p++) {
        bool escape = p == 1 || p == 3;
        for (const char *c = parts[p]; *c && n + 2 < size; c++) {
            if (escape && strchr("\\;,:\"", *c)) out[n++] = '\\';
            out[n++] = *c;
        }
    }
    out[n] = 0;
}
#endif

/* Shows the join QR code under a short prompt, or hides it and centers the
 * prompt again. Only the portrait Waveshare layout has room for it. */
static void show_wifi_qr(bool show) {
    if (!ui_wifi_qr || show == s_qr_shown) return;
    lvgl_port_lock(0);
    if (show) {
        lv_obj_set_hidden(ui_wifi_qr, false);
        lv_obj_align(ui_prompt_label, LV_ALIGN_TOP_MID, 0, 48);
    } else {
        lv_obj_set_hidden(ui_wifi_qr, true);
        lv_obj_align(ui_prompt_label, LV_ALIGN_CENTER, 0, 10);
    }
    lvgl_port_unlock();
    s_qr_shown = show;
}

static void display_status(const char *status, const char *detail) {
    lvgl_port_lock(0);
    lv_label_set_text(ui_status_label, status);
    lv_label_set_text(ui_prompt_label, detail);
    lvgl_port_unlock();
}

static void usb_progress(const char *op, const char *filename, uint32_t current, uint32_t total) {
    char detail[192];
    snprintf(detail, sizeof(detail), "%s\n%lu / %lu chunks", filename,
             (unsigned long)current, (unsigned long)total);
    display_status(op, detail);
}

void wifi_init_softap(void) {
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    wifi_config_t wifi_config = {0};
    memcpy(wifi_config.ap.ssid, s_boot_cfg.wifi_ssid, strlen(s_boot_cfg.wifi_ssid));
    memcpy(wifi_config.ap.password, s_boot_cfg.wifi_pass, strlen(s_boot_cfg.wifi_pass));
    wifi_config.ap.ssid_len = strlen(s_boot_cfg.wifi_ssid);
    wifi_config.ap.channel = s_boot_cfg.wifi_channel;
    wifi_config.ap.ssid_hidden = s_boot_cfg.wifi_hidden;
    wifi_config.ap.max_connection = 2;
    wifi_config.ap.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "Wi-Fi SoftAP active. SSID:%s", s_boot_cfg.wifi_ssid);
}

void init_lcd(void) {
    ESP_LOGI(TAG, "Initializing LCD hardware...");
    gpio_config_t bk_gpio_config = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = (1ULL << LCD_BL)
    };
    gpio_config(&bk_gpio_config);

    spi_bus_config_t buscfg = {
        .sclk_io_num = LCD_SCLK,
        .mosi_io_num = LCD_MOSI,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = VAULT_LCD_HRES * VAULT_LCD_VRES * 2 + 8
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num = LCD_DC,
        .cs_gpio_num = LCD_CS,
        .pclk_hz = VAULT_LCD_PCLK_HZ,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_config, &io_handle));

#if VAULT_LCD_ST7735
    /* T-Dongle-S3 panel: BGR, 80x160 at column 26, row 1 of the ST7735 RAM. */
    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(vault_lcd_new_panel_st7735(io_handle, &panel_config, &panel_handle));

    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));

    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel_handle, 26, 1));
#else
    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io_handle, &panel_config, &panel_handle));

    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));

    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel_handle, 34, 0));
#endif
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel_handle, true));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle, true));

    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0, .freq_hz = 5000, .clk_cfg = LEDC_AUTO_CLK
    };
    const ledc_channel_config_t channel = {
        .gpio_num = LCD_BL, .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0, .timer_sel = LEDC_TIMER_0,
        .duty = (1023U * s_boot_cfg.lcd_brightness) / 100U,
        /* T-Dongle-S3 backlight is on when its pin is low. */
        .flags = { .output_invert = VAULT_LCD_BL_ACTIVE_LOW }
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer));
    ESP_ERROR_CHECK(ledc_channel_config(&channel));
}

static bool has_oem_name(const uint8_t *sector, const char *name) {
    return sector[510] == 0x55 && sector[511] == 0xAA && memcmp(sector + 3, name, 8) == 0;
}

/* Read-only look at the card after a failed mount so the user is told why.
 * The failed mount already released the host, so bring it up briefly here. */
static const char *sd_probe_filesystem(const sdmmc_slot_config_t *slot_config) {
    const char *reason = "SD card has no readable FAT32 filesystem; reformat it as FAT32";
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_card_t *card = calloc(1, sizeof(*card));
    uint8_t *sector = heap_caps_malloc(512, MALLOC_CAP_DMA);
    if (!card || !sector || sdmmc_host_init() != ESP_OK) goto out;
    if (sdmmc_host_init_slot(host.slot, slot_config) == ESP_OK && sdmmc_card_init(&host, card) == ESP_OK &&
        sdmmc_read_sectors(card, sector, 0, 1) == ESP_OK) {
        /* Sector 0 is either a volume boot record (no partition table) or an
         * MBR whose first entry points at one; GPT cards keep the generic text. */
        if (!has_oem_name(sector, "EXFAT   ") && !has_oem_name(sector, "NTFS    ") &&
            sector[510] == 0x55 && sector[511] == 0xAA && sector[450] != 0x00 && sector[450] != 0xEE) {
            uint32_t lba = sector[454] | (sector[455] << 8) | (sector[456] << 16) | ((uint32_t)sector[457] << 24);
            if (lba == 0 || sdmmc_read_sectors(card, sector, lba, 1) != ESP_OK) memset(sector, 0, 512);
        }
        if (has_oem_name(sector, "EXFAT   ")) reason = "SD card is exFAT; reformat it as FAT32";
        else if (has_oem_name(sector, "NTFS    ")) reason = "SD card is NTFS; reformat it as FAT32";
    }
    sdmmc_host_deinit();
out:
    ESP_LOGE(TAG, "%s", reason);
    free(sector);
    free(card);
    return reason;
}

esp_err_t init_sd_card(void) {
    ESP_LOGI(TAG, "Initializing SD Card...");
    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false, .max_files = 5, .allocation_unit_size = 16 * 1024
    };
    sdmmc_card_t *card;
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    
    sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
    slot_config.width = 4; slot_config.clk = SD_CLK; slot_config.cmd = SD_CMD;
    slot_config.d0 = SD_D0; slot_config.d1 = SD_D1; slot_config.d2 = SD_D2; slot_config.d3 = SD_D3;

    /* 40 MHz high-speed bus; fall back to the 20 MHz default if the card or
     * wiring doesn't come up at that speed. */
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    esp_err_t ret = esp_vfs_fat_sdmmc_mount("/sdcard", &host, &slot_config, &mount_config, &card);
    if (ret != ESP_OK && ret != ESP_FAIL) {
        ESP_LOGW(TAG, "SD high-speed init failed (%s); retrying at default speed.", esp_err_to_name(ret));
        host.max_freq_khz = SDMMC_FREQ_DEFAULT;
        ret = esp_vfs_fat_sdmmc_mount("/sdcard", &host, &slot_config, &mount_config, &card);
    }
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SD mount failed (%s).", esp_err_to_name(ret));
        /* ESP_FAIL means the card answered but FATFS found no FAT volume. */
        vault_storage_set_unavailable_reason(ret == ESP_FAIL ? sd_probe_filesystem(&slot_config) :
            "SD card not detected; reseat it and restart");
    } else {
        ESP_LOGI(TAG, "SD card mounted at %d kHz, %u-bit bus", card->real_freq_khz,
                 (unsigned)card->host.get_bus_width(card->host.slot));
    }
    return ret;
}

void init_ui(void) {
    ESP_LOGI(TAG, "Initializing LVGL engine...");
    const lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_ERROR_CHECK(lvgl_port_init(&lvgl_cfg));

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io_handle,
        .panel_handle = panel_handle,
        .buffer_size = VAULT_LCD_HRES * VAULT_LCD_DRAW_LINES,
        .double_buffer = false,
        .hres = VAULT_LCD_HRES,
        .vres = VAULT_LCD_VRES,
        .monochrome = false,
        .color_format = LV_COLOR_FORMAT_RGB565,
#if VAULT_LCD_ST7735
        /* The ST7735 is portrait in RAM; LILYGO's landscape orientation. */
        .rotation = { .swap_xy = true, .mirror_x = false, .mirror_y = true },
#endif
        .flags = { 
            .buff_dma = true,
#if VAULT_LCD_ST7735
            /* The ST7735 takes RGB565 high byte first. */
            .swap_bytes = true,
#endif
            .full_refresh = false
        }
    };
    
    lvgl_port_lock(0);

    lv_display_t *disp = lvgl_port_add_disp(&disp_cfg);
    if (!disp) { lvgl_port_unlock(); abort(); }

    // 180° rotation setting
    lv_display_set_rotation(disp, (lv_display_rotation_t)(s_boot_cfg.lcd_rotation / 90));

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), LV_PART_MAIN);

    ui_status_label = lv_label_create(scr);
    lv_label_set_text(ui_status_label, "PAIRING MODE");
    lv_obj_set_style_text_color(ui_status_label, lv_color_hex(0xFF8800), LV_PART_MAIN);
#if VAULT_LCD_ST7735
    /* 160x80: status line at the top, up to four small lines under it. */
    lv_obj_align(ui_status_label, LV_ALIGN_TOP_MID, 0, 1);
#else
    lv_obj_align(ui_status_label, LV_ALIGN_TOP_MID, 0, 20);
#endif

    ui_prompt_label = lv_label_create(scr);
    lv_label_set_text(ui_prompt_label, "Starting...");
#if VAULT_LCD_ST7735
    lv_obj_set_width(ui_prompt_label, lv_display_get_horizontal_resolution(disp) - 4);
    lv_obj_set_style_text_font(ui_prompt_label, &lv_font_montserrat_12, LV_PART_MAIN);
#else
    lv_obj_set_width(ui_prompt_label, 156);
#endif
    lv_obj_set_style_text_align(ui_prompt_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_color(ui_prompt_label, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
#if VAULT_LCD_ST7735
    lv_obj_align(ui_prompt_label, LV_ALIGN_TOP_MID, 0, 18);
#else
    lv_obj_align(ui_prompt_label, LV_ALIGN_CENTER, 0, 10);
#endif

#if !VAULT_LCD_ST7735 && LV_USE_QRCODE
    /* Scan to join the vault's Wi-Fi: black on white with a quiet zone, so
     * phone cameras find it against the black screen. */
    if (!s_boot_cfg.lcd_hide_wifi && s_boot_cfg.lcd_rotation % 180 == 0) {
        char qr[160];
        wifi_qr_text(qr, sizeof(qr));
        ui_wifi_qr = lv_qrcode_create(scr);
        lv_qrcode_set_size(ui_wifi_qr, 136);
        lv_qrcode_set_dark_color(ui_wifi_qr, lv_color_hex(0x000000));
        lv_qrcode_set_light_color(ui_wifi_qr, lv_color_hex(0xFFFFFF));
        lv_qrcode_set_quiet_zone(ui_wifi_qr, true);
        if (lv_qrcode_update(ui_wifi_qr, qr, strlen(qr)) != LV_RESULT_OK) {
            lv_obj_delete(ui_wifi_qr);
            ui_wifi_qr = NULL;
        } else {
            lv_obj_align(ui_wifi_qr, LV_ALIGN_BOTTOM_MID, 0, -14);
            lv_obj_set_hidden(ui_wifi_qr, true);
        }
        memset(qr, 0, sizeof(qr));
    }
#endif

    lvgl_port_unlock();
}

void app_main(void) {
    ESP_LOGI(TAG, "Booting ESP32 Vault on %s...", VAULT_BOARD_NAME);
    esp_err_t ret = nvs_flash_init();
    /* Never erase persistent security state on an initialization error.
     * Blank supported NVS initializes normally; incompatible or damaged NVS
     * needs explicit service. No storage, radio or USB service is started. */
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "NVS initialization failed (%d); services disabled", (int)ret);
        return;
    }

    /* Check retry state before configuration initialization can write defaults. */
    ret = vault_runtime_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Authentication state unavailable (%d); services disabled", (int)ret);
        return;
    }
    ret = vault_config_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Configuration unavailable (%d); services disabled", (int)ret);
        return;
    }
    vault_config_get(&s_boot_cfg);
    (void)vault_status_led_init();
    vault_status_led_set_mode(s_boot_cfg.led_mode);
    init_lcd();
    init_ui();
    bool sd_ok = init_sd_card() == ESP_OK;
    if (sd_ok && vault_storage_init() != ESP_OK) {
        sd_ok = false;
        vault_storage_set_unavailable_reason("SD card is read-only or full; vault folders could not be created");
    }
    vault_storage_set_ready(sd_ok);
    wifi_init_softap();
    vault_web_set_display_cb(display_status);
    ESP_ERROR_CHECK(vault_web_start());
    cdc_protocol_set_ui_callback(usb_progress);
    if (s_boot_cfg.usb_enabled) ESP_ERROR_CHECK(cdc_protocol_init());
    /* Bluetooth is off unless turned on in the device settings: no radio
     * listening for an unlock method that is not used. */
    bool ble_on = false;
    if (!s_boot_cfg.ble_enabled) ESP_LOGI(TAG, "Bluetooth unlock is off (device settings)");
    else if (vault_ble_start() != ESP_OK) ESP_LOGW(TAG, "Bluetooth unlock unavailable");
    else ble_on = true;
    if (!sd_ok) vault_status_led_set_state(VAULT_LED_RECOVERY_ERROR);
    else vault_status_led_set_state(VAULT_LED_LOCKED);

    for (;;) {
        vault_runtime_enter();
        vault_runtime_poll();
        uint32_t total = 0, free_mb = 0, count = 0;
        vault_storage_get_stats(&total, &free_mb, &count);
        bool unlocked = vault_storage_is_unlocked();
        vault_led_drive_t led_drive = !unlocked ? VAULT_LED_DRIVE_NONE :
            vault_msc_busy() ? VAULT_LED_DRIVE_CREATING :
            !vault_msc_exported() ? VAULT_LED_DRIVE_NONE :
            vault_msc_read_only() ? VAULT_LED_DRIVE_READ_ONLY : VAULT_LED_DRIVE_READY;
        vault_runtime_leave();
        vault_status_led_set_drive(led_drive);
        /* Advertise only while locked: nothing to unlock otherwise. */
        if (ble_on) vault_ble_set_discoverable(!unlocked);
        /* While locked, the screen shows how to join the vault's Wi-Fi
         * (unless hidden in settings): network, password and, on the
         * portrait Waveshare screen, a QR code. */
        bool join_info = sd_ok && !unlocked && !s_boot_cfg.lcd_hide_wifi;
        /* Rendering can wait for LVGL/LCD work. USB must not wait for the
         * display while enumerating or serving filesystem requests. */
        char detail[256];
#if VAULT_LCD_ST7735
        /* Four short lines fit under the status line on the 160x80 screen. */
        if (join_info) snprintf(detail, sizeof(detail), "%s\n%s\n192.168.4.1\n%lu / %lu MB free",
                                s_boot_cfg.wifi_ssid, s_boot_cfg.wifi_pass,
                                (unsigned long)free_mb, (unsigned long)total);
        else if (sd_ok) snprintf(detail, sizeof(detail), "%s\n192.168.4.1\n%lu / %lu MB free\n%lu files",
                            s_boot_cfg.wifi_ssid, (unsigned long)free_mb,
                            (unsigned long)total, (unsigned long)count);
        else snprintf(detail, sizeof(detail), "%s", vault_storage_unavailable_reason());
#else
        if (join_info && ui_wifi_qr) snprintf(detail, sizeof(detail), "Wi-Fi: %s\n%s\nhttp://192.168.4.1",
                                              s_boot_cfg.wifi_ssid, s_boot_cfg.wifi_pass);
        else if (join_info) snprintf(detail, sizeof(detail), "Wi-Fi: %s\n%s\nhttp://192.168.4.1\n\n%lu / %lu MB free",
                                     s_boot_cfg.wifi_ssid, s_boot_cfg.wifi_pass,
                                     (unsigned long)free_mb, (unsigned long)total);
        else snprintf(detail, sizeof(detail), "%s\nhttp://192.168.4.1\n\n%lu / %lu MB free\n%lu files%s%s",
                 s_boot_cfg.wifi_ssid, (unsigned long)free_mb,
                 (unsigned long)total, (unsigned long)count,
                 sd_ok ? "" : "\n", sd_ok ? "" : vault_storage_unavailable_reason());
#endif
        int32_t passkey = vault_ble_passkey();
        vault_status_led_set_pairing(passkey >= 0);
        if (passkey >= 0) {
#if VAULT_LCD_ST7735
            snprintf(detail, sizeof(detail), "Enter on Android\n%06ld", (long)passkey);
#else
            snprintf(detail, sizeof(detail), "Enter on Android\n\n%06ld", (long)passkey);
#endif
            show_wifi_qr(false);
            display_status("BLUETOOTH PAIRING", detail);
        } else {
            show_wifi_qr(join_info);
            display_status(unlocked ? "VAULT UNLOCKED" : "VAULT LOCKED", detail);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
