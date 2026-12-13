#include "status_led.h"

#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "portmacro.h"
#include "vault_board.h"
#if VAULT_LED_APA102
#include "driver/gpio.h"
#else
#include "led_strip.h"
#endif

/* LED pins come from vault_board.h: a WS2812 on the Waveshare board, an
 * APA102 (data + clock) on the T-Dongle-S3. */
#define VAULT_RGB_GPIO          VAULT_LED_DATA_GPIO
#define VAULT_RGB_LED_COUNT     1
#define VAULT_LED_TASK_STACK    3072
#define VAULT_LED_TASK_PRIORITY 3
#define VAULT_LED_TICK_MS       25
#define VAULT_LED_MAX_BRIGHTNESS 40U

static const char *TAG = "vault_status_led";
static portMUX_TYPE s_state_mux = portMUX_INITIALIZER_UNLOCKED;
static vault_led_state_t s_state = VAULT_LED_LOCKED;
static uint32_t s_generation;
static vault_led_mode_t s_mode;
static bool s_initialized;
static uint8_t s_last_red = 0xFF, s_last_green = 0xFF, s_last_blue = 0xFF;
static vault_led_drive_t s_drive;
static bool s_pairing;
/* Written by the USB task without a lock: a torn update only shifts one
 * flicker by a tick. */
static volatile TickType_t s_activity_tick;
static volatile uint8_t s_activity_kind; /* 0 none, 1 read, 2 write */

#define VAULT_LED_BOOT_SWEEP_MS   1500U
#define VAULT_LED_ACTIVITY_MS     160U

/* Hues on a 0..1535 wheel: red 0, yellow 256, green 512, cyan 768, blue 1024,
 * magenta 1280. */
#define HUE_RED     0U
#define HUE_ORANGE  96U
#define HUE_AMBER   170U
#define HUE_GREEN   512U
#define HUE_CYAN    768U
#define HUE_BLUE    1024U
#define HUE_MAGENTA 1280U

static void hue_rgb(uint32_t hue, uint8_t value, uint8_t *red, uint8_t *green, uint8_t *blue)
{
    hue %= 1536U;
    uint32_t f = hue % 256U, up = value * f / 255U, down = value * (255U - f) / 255U;
    switch (hue / 256U) {
    case 0: *red = value; *green = (uint8_t)up; *blue = 0; break;
    case 1: *red = (uint8_t)down; *green = value; *blue = 0; break;
    case 2: *red = 0; *green = value; *blue = (uint8_t)up; break;
    case 3: *red = 0; *green = (uint8_t)down; *blue = value; break;
    case 4: *red = (uint8_t)up; *green = 0; *blue = value; break;
    default: *red = value; *green = 0; *blue = (uint8_t)down; break;
    }
}

/* Hue drifting back and forth between two points of the wheel. */
static uint32_t drift(uint32_t elapsed_ms, uint32_t period_ms, uint32_t from, uint32_t to)
{
    uint32_t phase = elapsed_ms % period_ms, half = period_ms / 2U;
    uint32_t distance = (phase <= half) ? phase : (period_ms - phase);
    return from + (to - from) * distance / half;
}

static uint8_t breathe(uint32_t elapsed_ms, uint32_t period_ms,
                       uint8_t low, uint8_t high)
{
    uint32_t phase = elapsed_ms % period_ms;
    uint32_t half = period_ms / 2U;
    uint32_t distance = (phase <= half) ? phase : (period_ms - phase);
    return (uint8_t)(low + ((uint32_t)(high - low) * distance) / half);
}

#if VAULT_LED_APA102
/* APA102 driven by bit-banging its two pins: start frame, one LED frame
 * (0xE0 | 5-bit global brightness, then blue, green, red), end frame.
 * One LED takes about 100 clock edges, so no SPI peripheral is needed. */
static bool s_led_ready;

static void apa102_byte(uint8_t value)
{
    for (int bit = 7; bit >= 0; bit--) {
        gpio_set_level(VAULT_LED_DATA_GPIO, (value >> bit) & 1);
        gpio_set_level(VAULT_LED_CLOCK_GPIO, 1);
        gpio_set_level(VAULT_LED_CLOCK_GPIO, 0);
    }
}

static esp_err_t led_hw_init(void)
{
    const gpio_config_t pins = {
        .pin_bit_mask = (1ULL << VAULT_LED_DATA_GPIO) | (1ULL << VAULT_LED_CLOCK_GPIO),
        .mode = GPIO_MODE_OUTPUT,
    };
    esp_err_t err = gpio_config(&pins);
    if (err != ESP_OK) return err;
    gpio_set_level(VAULT_LED_CLOCK_GPIO, 0);
    s_led_ready = true;
    return ESP_OK;
}

static bool led_hw_ready(void) { return s_led_ready; }

static esp_err_t led_hw_write(uint8_t red, uint8_t green, uint8_t blue)
{
    for (int i = 0; i < 4; i++) apa102_byte(0x00);
    apa102_byte(0xE0 | 31);
    apa102_byte(blue);
    apa102_byte(green);
    apa102_byte(red);
    for (int i = 0; i < 4; i++) apa102_byte(0xFF);
    return ESP_OK;
}
#else
static led_strip_handle_t s_strip;

static esp_err_t led_hw_init(void)
{
    const led_strip_config_t strip_config = {
        .strip_gpio_num = VAULT_RGB_GPIO,
        .max_leds = VAULT_RGB_LED_COUNT,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        .flags = { .invert_out = false },
    };
    const led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .mem_block_symbols = 64,
        .flags = { .with_dma = false },
    };
    esp_err_t err = led_strip_new_rmt_device(&strip_config, &rmt_config, &s_strip);
    if (err != ESP_OK) s_strip = NULL;
    return err;
}

static bool led_hw_ready(void) { return s_strip != NULL; }

static esp_err_t led_hw_write(uint8_t red, uint8_t green, uint8_t blue)
{
    if (red == 0 && green == 0 && blue == 0) return led_strip_clear(s_strip);
    esp_err_t err = led_strip_set_pixel(s_strip, 0, red, green, blue);
    return err == ESP_OK ? led_strip_refresh(s_strip) : err;
}
#endif

static void set_rgb(uint8_t red, uint8_t green, uint8_t blue)
{
    if (!led_hw_ready()) {
        return;
    }
    /* Avoid repeatedly refreshing an unchanged color (especially steady states). */
    if (red == s_last_red && green == s_last_green && blue == s_last_blue) {
        return;
    }
    /* Keep brightness deliberately low for a small onboard indicator LED. */
    if (red > VAULT_LED_MAX_BRIGHTNESS) red = VAULT_LED_MAX_BRIGHTNESS;
    if (green > VAULT_LED_MAX_BRIGHTNESS) green = VAULT_LED_MAX_BRIGHTNESS;
    if (blue > VAULT_LED_MAX_BRIGHTNESS) blue = VAULT_LED_MAX_BRIGHTNESS;
    if (led_hw_write(red, green, blue) == ESP_OK) {
        s_last_red = red; s_last_green = green; s_last_blue = blue;
    }
}

static void render_pattern(vault_led_state_t state, vault_led_drive_t drive, uint32_t elapsed_ms,
                           uint8_t *red, uint8_t *green, uint8_t *blue,
                           bool *auto_transition, vault_led_state_t *next_state)
{
    *red = *green = *blue = 0;
    *auto_transition = false;
    *next_state = state;

    switch (state) {
    case VAULT_LED_LOCKED:
        /* Slow breathing that drifts between blue and violet. */
        hue_rgb(drift(elapsed_ms, 9000, HUE_BLUE, HUE_BLUE + 190U),
                breathe(elapsed_ms, 1800, 3, 22), red, green, blue);
        break;
    case VAULT_LED_PIN_ENTRY:
        hue_rgb(drift(elapsed_ms, 3000, HUE_ORANGE, HUE_AMBER + 40U),
                breathe(elapsed_ms, 1200, 14, 30), red, green, blue);
        break;
    case VAULT_LED_AUTH_SUCCESS:
        /* Two fast trips round the color wheel, then settle on green. */
        if (elapsed_ms < 700) hue_rgb(elapsed_ms * 1536U / 350U, 36, red, green, blue);
        else *green = 36;
        if (elapsed_ms >= 900) {
            *auto_transition = true;
            *next_state = VAULT_LED_UNLOCKED;
        }
        break;
    case VAULT_LED_AUTH_FAILURE:
        /* Three short red flashes, then return to PIN entry. */
        if (elapsed_ms < 600 && elapsed_ms % 200U < 110U) {
            *red = 38;
        }
        if (elapsed_ms >= 800) {
            *auto_transition = true;
            *next_state = VAULT_LED_PIN_ENTRY;
        }
        break;
    case VAULT_LED_UNLOCKED:
        switch (drive) {
        case VAULT_LED_DRIVE_CREATING:
            /* Quick yellow-to-orange pulse while the new drive is prepared. */
            hue_rgb(drift(elapsed_ms, 700, HUE_ORANGE, 256U),
                    breathe(elapsed_ms, 500, 8, 32), red, green, blue);
            break;
        case VAULT_LED_DRIVE_READY:
            /* Drive mounted: aqua drifting between cyan and sky blue. */
            hue_rgb(drift(elapsed_ms, 8000, HUE_CYAN - 60U, HUE_CYAN + 130U),
                    breathe(elapsed_ms, 2600, 6, 24), red, green, blue);
            break;
        case VAULT_LED_DRIVE_READ_ONLY:
            /* As mounted, with a short amber blink every three seconds. */
            if (elapsed_ms % 3000U < 160U) hue_rgb(HUE_AMBER, 32, red, green, blue);
            else hue_rgb(drift(elapsed_ms, 8000, HUE_CYAN - 60U, HUE_CYAN + 130U),
                         breathe(elapsed_ms, 2600, 6, 24), red, green, blue);
            break;
        default:
            /* Unlocked, no drive: green drifting between lime and teal. */
            hue_rgb(drift(elapsed_ms, 10000, HUE_GREEN - 90U, HUE_GREEN + 150U),
                    breathe(elapsed_ms, 2200, 4, 22), red, green, blue);
            break;
        }
        break;
    case VAULT_LED_TRANSFER:
        /* Fast pulse sweeping between violet and pink. */
        hue_rgb(drift(elapsed_ms, 1400, HUE_MAGENTA - 150U, HUE_MAGENTA + 150U),
                breathe(elapsed_ms, 600, 10, 32), red, green, blue);
        break;
    case VAULT_LED_TRANSFER_COMPLETE:
        /* Two green blinks. */
        if (elapsed_ms < 180 || (elapsed_ms >= 320 && elapsed_ms < 520)) *green = 38;
        if (elapsed_ms >= 700) {
            *auto_transition = true;
            *next_state = VAULT_LED_UNLOCKED;
        }
        break;
    case VAULT_LED_RECOVERY_ERROR: {
        /* Repeating triple white flash; remains until explicitly cleared. */
        uint32_t phase = elapsed_ms % 1600U;
        if (phase < 120U || (phase >= 240U && phase < 360U) ||
            (phase >= 480U && phase < 600U)) {
            *red = *green = *blue = 28;
        }
        break;
    }
    default:
        /* Unknown state fails closed visually. */
        *red = *green = *blue = 28;
        break;
    }
}

static void status_led_task(void *arg)
{
    (void)arg;
    vault_led_state_t active_state = VAULT_LED_LOCKED;
    uint32_t active_generation = UINT32_MAX;
    TickType_t state_started = xTaskGetTickCount();
    const TickType_t task_started = state_started;

    for (;;) {
        vault_led_state_t requested_state;
        uint32_t requested_generation;
        portENTER_CRITICAL(&s_state_mux);
        requested_state = s_state;
        requested_generation = s_generation;
        vault_led_drive_t drive = s_drive;
        bool pairing = s_pairing;
        portEXIT_CRITICAL(&s_state_mux);

        if (requested_generation != active_generation) {
            active_generation = requested_generation;
            active_state = requested_state;
            state_started = xTaskGetTickCount();
        }

        uint32_t elapsed_ms = (uint32_t)((xTaskGetTickCount() - state_started) * portTICK_PERIOD_MS);
        uint8_t red, green, blue;
        bool auto_transition;
        vault_led_state_t next_state;
        render_pattern(active_state, drive, elapsed_ms, &red, &green, &blue,
                       &auto_transition, &next_state);
        TickType_t now = xTaskGetTickCount();
        uint32_t uptime_ms = (uint32_t)((now - task_started) * portTICK_PERIOD_MS);
        uint8_t activity = s_activity_kind;
        if (uptime_ms < VAULT_LED_BOOT_SWEEP_MS) {
            /* Power-on: one sweep round the color wheel. */
            hue_rgb(uptime_ms * 1536U / VAULT_LED_BOOT_SWEEP_MS, 30, &red, &green, &blue);
        } else if (active_state == VAULT_LED_RECOVERY_ERROR) {
            /* Nothing is drawn over a fault. */
        } else if (pairing) {
            /* Bluetooth pairing: alternate blue and white. */
            if (uptime_ms % 500U < 250U) { red = 0; green = 0; blue = 34; }
            else red = green = blue = 22;
        } else if (activity &&
                   (uint32_t)((now - s_activity_tick) * portTICK_PERIOD_MS) < VAULT_LED_ACTIVITY_MS) {
            /* Drive activity flicker: white-cyan for reads, orange for writes. */
            if (uptime_ms % 100U < 50U) {
                if (activity == 2) hue_rgb(HUE_ORANGE - 40U, 40, &red, &green, &blue);
                else { red = 14; green = 38; blue = 40; }
            }
        }
        portENTER_CRITICAL(&s_state_mux);
        vault_led_mode_t mode = s_mode;
        portEXIT_CRITICAL(&s_state_mux);
        if (mode == VAULT_LED_MODE_STEALTH) red = green = blue = 0;
        else if (mode == VAULT_LED_MODE_DIM) { red /= 4; green /= 4; blue /= 4; }
        set_rgb(red, green, blue);

        if (auto_transition) {
            portENTER_CRITICAL(&s_state_mux);
            if (s_generation == active_generation && s_state == active_state) {
                s_state = next_state;
                ++s_generation;
            }
            portEXIT_CRITICAL(&s_state_mux);
        }
        vTaskDelay(pdMS_TO_TICKS(VAULT_LED_TICK_MS));
    }
}

esp_err_t vault_status_led_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    esp_err_t err = led_hw_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Could not initialize RGB LED: %s", esp_err_to_name(err));
        return err;
    }

    s_initialized = true;
    err = xTaskCreate(status_led_task, "vault_led", VAULT_LED_TASK_STACK,
                      NULL, VAULT_LED_TASK_PRIORITY, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
    if (err != ESP_OK) {
        s_initialized = false;
        (void)led_hw_write(0, 0, 0);
        ESP_LOGE(TAG, "Could not create status LED task");
        return err;
    }
    vault_status_led_set_state(VAULT_LED_LOCKED);
    ESP_LOGI(TAG, "Status LED initialized on GPIO%d", VAULT_RGB_GPIO);
    return ESP_OK;
}

void vault_status_led_set_state(vault_led_state_t state)
{
    if (state < VAULT_LED_LOCKED || state > VAULT_LED_RECOVERY_ERROR) {
        state = VAULT_LED_RECOVERY_ERROR;
    }
    portENTER_CRITICAL(&s_state_mux);
    /* Security/recovery faults are latched; ordinary progress cannot hide them. */
    if (s_state != VAULT_LED_RECOVERY_ERROR || state == VAULT_LED_RECOVERY_ERROR) {
        s_state = state;
        ++s_generation;
    }
    portEXIT_CRITICAL(&s_state_mux);
}

void vault_status_led_clear_recovery_fault(vault_led_state_t next_state)
{
    if (next_state < VAULT_LED_LOCKED || next_state >= VAULT_LED_RECOVERY_ERROR) {
        next_state = VAULT_LED_LOCKED;
    }
    portENTER_CRITICAL(&s_state_mux);
    if (s_state == VAULT_LED_RECOVERY_ERROR) {
        s_state = next_state;
        ++s_generation;
    }
    portEXIT_CRITICAL(&s_state_mux);
}

void vault_status_led_set_mode(vault_led_mode_t mode) {
    portENTER_CRITICAL(&s_state_mux);
    s_mode = mode;
    portEXIT_CRITICAL(&s_state_mux);
}

void vault_status_led_set_drive(vault_led_drive_t drive) {
    if (drive < VAULT_LED_DRIVE_NONE || drive > VAULT_LED_DRIVE_READ_ONLY) drive = VAULT_LED_DRIVE_NONE;
    portENTER_CRITICAL(&s_state_mux);
    s_drive = drive;
    portEXIT_CRITICAL(&s_state_mux);
}

void vault_status_led_set_pairing(bool pairing) {
    portENTER_CRITICAL(&s_state_mux);
    s_pairing = pairing;
    portEXIT_CRITICAL(&s_state_mux);
}

void vault_status_led_activity(bool write) {
    s_activity_tick = xTaskGetTickCount();
    s_activity_kind = write ? 2 : 1;
}
