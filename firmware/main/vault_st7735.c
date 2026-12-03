#include "vault_st7735.h"

#include <stdlib.h>
#include <sys/cdefs.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_lcd_panel_interface.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_ops.h"

static const char *TAG = "st7735";

typedef struct {
    esp_lcd_panel_t base;
    esp_lcd_panel_io_handle_t io;
    int reset_gpio;
    bool reset_level;
    int x_gap, y_gap;
    uint8_t madctl;
} st7735_t;

typedef struct {
    uint8_t cmd;
    uint8_t len;
    uint8_t data[16];
} init_cmd_t;

/* LILYGO T-Dongle-S3 examples (st7735.c, vendor_specific_init_default). */
static const init_cmd_t s_init[] = {
    {0xB1, 3, {0x05, 0x3A, 0x3A}},                          /* FRMCTR1 */
    {0xB2, 3, {0x05, 0x3A, 0x3A}},                          /* FRMCTR2 */
    {0xB3, 6, {0x05, 0x3A, 0x3A, 0x05, 0x3A, 0x3A}},        /* FRMCTR3 */
    {0xB4, 1, {0x03}},                                      /* INVCTR */
    {0xC0, 3, {0x62, 0x02, 0x04}},                          /* PWCTR1 */
    {0xC1, 1, {0xC0}},                                      /* PWCTR2 */
    {0xC2, 2, {0x0D, 0x00}},                                /* PWCTR3 */
    {0xC3, 2, {0x8D, 0x6A}},                                /* PWCTR4 */
    {0xC4, 2, {0x8D, 0xEE}},                                /* PWCTR5 */
    {0xC5, 1, {0x0E}},                                      /* VMCTR1 */
    {0xE0, 16, {0x10, 0x0E, 0x02, 0x03, 0x0E, 0x07, 0x02, 0x07,
                0x0A, 0x12, 0x27, 0x37, 0x00, 0x0D, 0x0E, 0x10}}, /* GMCTRP1 */
    {0xE1, 16, {0x10, 0x0E, 0x03, 0x03, 0x0F, 0x06, 0x02, 0x08,
                0x0A, 0x13, 0x26, 0x36, 0x00, 0x0D, 0x0E, 0x10}}, /* GMCTRN1 */
};

static esp_err_t tx(st7735_t *p, int cmd, const void *data, size_t len)
{
    return esp_lcd_panel_io_tx_param(p->io, cmd, data, len);
}

static esp_err_t write_madctl(st7735_t *p)
{
    return tx(p, LCD_CMD_MADCTL, &p->madctl, 1);
}

static esp_err_t panel_del(esp_lcd_panel_t *panel)
{
    st7735_t *p = __containerof(panel, st7735_t, base);
    if (p->reset_gpio >= 0) gpio_reset_pin(p->reset_gpio);
    free(p);
    return ESP_OK;
}

static esp_err_t panel_reset(esp_lcd_panel_t *panel)
{
    st7735_t *p = __containerof(panel, st7735_t, base);
    if (p->reset_gpio >= 0) {
        gpio_set_level(p->reset_gpio, p->reset_level);
        vTaskDelay(pdMS_TO_TICKS(10));
        gpio_set_level(p->reset_gpio, !p->reset_level);
        vTaskDelay(pdMS_TO_TICKS(120));
    } else {
        ESP_RETURN_ON_ERROR(tx(p, LCD_CMD_SWRESET, NULL, 0), TAG, "reset");
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    return ESP_OK;
}

static esp_err_t panel_init(esp_lcd_panel_t *panel)
{
    st7735_t *p = __containerof(panel, st7735_t, base);
    ESP_RETURN_ON_ERROR(tx(p, LCD_CMD_SLPOUT, NULL, 0), TAG, "sleep out");
    vTaskDelay(pdMS_TO_TICKS(120));
    for (size_t i = 0; i < sizeof(s_init) / sizeof(s_init[0]); i++) {
        ESP_RETURN_ON_ERROR(tx(p, s_init[i].cmd, s_init[i].data, s_init[i].len), TAG, "init");
    }
    const uint8_t colmod = 0x05; /* 16 bits per pixel, RGB565 */
    ESP_RETURN_ON_ERROR(tx(p, LCD_CMD_COLMOD, &colmod, 1), TAG, "colmod");
    ESP_RETURN_ON_ERROR(write_madctl(p), TAG, "madctl");
    ESP_RETURN_ON_ERROR(tx(p, LCD_CMD_NORON, NULL, 0), TAG, "normal mode");
    vTaskDelay(pdMS_TO_TICKS(10));
    return ESP_OK;
}

static esp_err_t panel_draw_bitmap(esp_lcd_panel_t *panel, int x_start, int y_start,
                                   int x_end, int y_end, const void *color_data)
{
    st7735_t *p = __containerof(panel, st7735_t, base);
    /* The visible window sits at (x_gap, y_gap) of the controller RAM in the
     * panel's native orientation; with rows and columns exchanged, so are the
     * offsets. Mirroring keeps them because the window is centred in RAM. */
    bool swapped = p->madctl & LCD_CMD_MV_BIT;
    int xg = swapped ? p->y_gap : p->x_gap, yg = swapped ? p->x_gap : p->y_gap;
    x_start += xg; x_end += xg; y_start += yg; y_end += yg;
    uint8_t caset[4] = {(x_start >> 8) & 0xFF, x_start & 0xFF, ((x_end - 1) >> 8) & 0xFF, (x_end - 1) & 0xFF};
    uint8_t raset[4] = {(y_start >> 8) & 0xFF, y_start & 0xFF, ((y_end - 1) >> 8) & 0xFF, (y_end - 1) & 0xFF};
    ESP_RETURN_ON_ERROR(tx(p, LCD_CMD_CASET, caset, 4), TAG, "caset");
    ESP_RETURN_ON_ERROR(tx(p, LCD_CMD_RASET, raset, 4), TAG, "raset");
    size_t len = (size_t)(x_end - x_start) * (size_t)(y_end - y_start) * 2;
    return esp_lcd_panel_io_tx_color(p->io, LCD_CMD_RAMWR, color_data, len);
}

static esp_err_t panel_invert_color(esp_lcd_panel_t *panel, bool invert)
{
    st7735_t *p = __containerof(panel, st7735_t, base);
    return tx(p, invert ? LCD_CMD_INVON : LCD_CMD_INVOFF, NULL, 0);
}

static esp_err_t panel_mirror(esp_lcd_panel_t *panel, bool mirror_x, bool mirror_y)
{
    st7735_t *p = __containerof(panel, st7735_t, base);
    p->madctl = (p->madctl & ~(LCD_CMD_MX_BIT | LCD_CMD_MY_BIT)) |
                (mirror_x ? LCD_CMD_MX_BIT : 0) | (mirror_y ? LCD_CMD_MY_BIT : 0);
    return write_madctl(p);
}

static esp_err_t panel_swap_xy(esp_lcd_panel_t *panel, bool swap)
{
    st7735_t *p = __containerof(panel, st7735_t, base);
    p->madctl = (p->madctl & ~LCD_CMD_MV_BIT) | (swap ? LCD_CMD_MV_BIT : 0);
    return write_madctl(p);
}

static esp_err_t panel_set_gap(esp_lcd_panel_t *panel, int x_gap, int y_gap)
{
    st7735_t *p = __containerof(panel, st7735_t, base);
    p->x_gap = x_gap;
    p->y_gap = y_gap;
    return ESP_OK;
}

static esp_err_t panel_disp_on_off(esp_lcd_panel_t *panel, bool on)
{
    st7735_t *p = __containerof(panel, st7735_t, base);
    return tx(p, on ? LCD_CMD_DISPON : LCD_CMD_DISPOFF, NULL, 0);
}

static esp_err_t panel_sleep(esp_lcd_panel_t *panel, bool sleep)
{
    st7735_t *p = __containerof(panel, st7735_t, base);
    ESP_RETURN_ON_ERROR(tx(p, sleep ? LCD_CMD_SLPIN : LCD_CMD_SLPOUT, NULL, 0), TAG, "sleep");
    vTaskDelay(pdMS_TO_TICKS(120));
    return ESP_OK;
}

esp_err_t vault_lcd_new_panel_st7735(esp_lcd_panel_io_handle_t io,
                                     const esp_lcd_panel_dev_config_t *config,
                                     esp_lcd_panel_handle_t *ret_panel)
{
    ESP_RETURN_ON_FALSE(io && config && ret_panel, ESP_ERR_INVALID_ARG, TAG, "invalid argument");
    ESP_RETURN_ON_FALSE(config->bits_per_pixel == 16, ESP_ERR_NOT_SUPPORTED, TAG, "RGB565 only");
    st7735_t *p = calloc(1, sizeof(*p));
    ESP_RETURN_ON_FALSE(p, ESP_ERR_NO_MEM, TAG, "no memory");
    if (config->reset_gpio_num >= 0) {
        gpio_config_t rst = {.mode = GPIO_MODE_OUTPUT, .pin_bit_mask = 1ULL << config->reset_gpio_num};
        esp_err_t err = gpio_config(&rst);
        if (err != ESP_OK) {
            free(p);
            return err;
        }
    }
    p->io = io;
    p->reset_gpio = config->reset_gpio_num;
    p->reset_level = config->flags.reset_active_high;
    p->madctl = config->rgb_ele_order == LCD_RGB_ELEMENT_ORDER_BGR ? LCD_CMD_BGR_BIT : 0;
    p->base.del = panel_del;
    p->base.reset = panel_reset;
    p->base.init = panel_init;
    p->base.draw_bitmap = panel_draw_bitmap;
    p->base.invert_color = panel_invert_color;
    p->base.mirror = panel_mirror;
    p->base.swap_xy = panel_swap_xy;
    p->base.set_gap = panel_set_gap;
    p->base.disp_on_off = panel_disp_on_off;
    p->base.disp_sleep = panel_sleep;
    *ret_panel = &p->base;
    return ESP_OK;
}
