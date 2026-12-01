#include "sdkconfig.h"
#include "puzzle_io.h"

#include <stdio.h>

#include "driver/ledc.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifndef CONFIG_PUZZLE_VERIFIER
enum { SERVO_PIN = GPIO_NUM_15, BUZZER_PIN = GPIO_NUM_27 };
static adc_oneshot_unit_handle_t adc;

void puzzle_io_init(void)
{
    const gpio_config_t outputs = {
        .pin_bit_mask = (1ULL << LED_FIRST) | (1ULL << LED_SECOND) |
                        (1ULL << LED_THIRD) | (1ULL << LED_TEMPO) |
                        (1ULL << BUZZER_PIN),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&outputs));
    puzzle_buzzer_set(false);
    const adc_oneshot_unit_init_cfg_t unit = { .unit_id = ADC_UNIT_1 };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit, &adc));
    const adc_oneshot_chan_cfg_t channel = {
        .bitwidth = ADC_BITWIDTH_12,
        .atten = ADC_ATTEN_DB_12,
    };
    const adc_channel_t channels[] = {
        POT_FIRST, POT_SECOND, POT_THIRD, JOYSTICK_X, JOYSTICK_Y, LIGHT_SENSOR,
    };
    for (size_t i = 0; i < sizeof(channels) / sizeof(channels[0]); ++i) {
        ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, channels[i], &channel));
    }

    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_HIGH_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_16_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 50,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer));
    const ledc_channel_config_t servo = {
        .gpio_num = SERVO_PIN,
        .speed_mode = LEDC_HIGH_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = (1500U * 65536U) / 20000U,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&servo));
}

void puzzle_servo_set(bool locked)
{
    const uint32_t pulse_us = locked ? 1500 : 600;
    const uint32_t duty = pulse_us * 65536U / 20000U;
    // The alarm task owns this channel and updates the duty without fading.
    ESP_ERROR_CHECK(ledc_set_duty(LEDC_HIGH_SPEED_MODE, LEDC_CHANNEL_0, duty));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_HIGH_SPEED_MODE, LEDC_CHANNEL_0));
}

void puzzle_buzzer_set(bool on)
{
    gpio_set_level(BUZZER_PIN, on);
}

bool puzzle_read_adc(adc_channel_t channel, int *raw)
{
    int sum = 0;
    for (int i = 0; i < 4; ++i) {
        int sample;
        if (adc_oneshot_read(adc, channel, &sample) != ESP_OK) {
            return false;
        }
        sum += sample;
    }
    *raw = sum / 4;
    return true;
}
#endif

#ifndef CONFIG_PUZZLE_CONTROLLER_UART
#include "esp_rom_sys.h"
#ifdef CONFIG_PUZZLE_LCD_I2C
#include "driver/i2c_master.h"
#endif

static bool lcd_ready;
static const char *LCD_TAG = "cipher_lcd";

#ifdef CONFIG_PUZZLE_LCD_I2C
static i2c_master_dev_handle_t lcd;

static esp_err_t lcd_nibble(uint8_t nibble, bool data)
{
    // Common PCF8574 backpack mapping P7..P4=D7..D4, P3=backlight,
    // P2=enable, P1=R/W (held low), P0=register select.
    uint8_t pins = (nibble << 4) | 0x08 | data;
    const uint8_t pulse[] = { pins, pins | 0x04, pins };
    return i2c_master_transmit(lcd, pulse, sizeof(pulse), 25);
}

static esp_err_t lcd_bus_init(void)
{
    const i2c_master_bus_config_t config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = GPIO_NUM_21,
        .scl_io_num = GPIO_NUM_22,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
    };
    i2c_master_bus_handle_t bus;
    esp_err_t result = i2c_new_master_bus(&config, &bus);
    if (result != ESP_OK) {
        ESP_LOGW(LCD_TAG, "I2C unavailable: %s", esp_err_to_name(result));
        return result;
    }
    result = i2c_master_probe(bus, CONFIG_PUZZLE_LCD_ADDRESS, 25);
    if (result != ESP_OK) {
        ESP_LOGW(LCD_TAG, "LCD absent at 0x%02X. Ciphertext is available in the portal.",
                 CONFIG_PUZZLE_LCD_ADDRESS);
        i2c_del_master_bus(bus);
        return result;
    }
    const i2c_device_config_t device = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = CONFIG_PUZZLE_LCD_ADDRESS,
        .scl_speed_hz = 100000,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &device, &lcd));
    return ESP_OK;
}

#else
// LCD RW is tied to ground. All LCD bus signals travel from the ESP32 to the panel.
#define LCD_RS GPIO_NUM_21
#define LCD_EN GPIO_NUM_22
#ifdef CONFIG_PUZZLE_VERIFIER
static const gpio_num_t lcd_data[] = { GPIO_NUM_14, GPIO_NUM_25, GPIO_NUM_26, GPIO_NUM_19 };
#else
static const gpio_num_t lcd_data[] = { GPIO_NUM_14, GPIO_NUM_25, GPIO_NUM_16, GPIO_NUM_17 };
#endif

static esp_err_t lcd_bus_init(void)
{
    gpio_config_t config = {
        .pin_bit_mask = (1ULL << LCD_RS) | (1ULL << LCD_EN),
        .mode = GPIO_MODE_OUTPUT,
    };
    for (size_t bit = 0; bit < sizeof(lcd_data) / sizeof(lcd_data[0]); ++bit) {
        config.pin_bit_mask |= 1ULL << lcd_data[bit];
    }
    esp_err_t result = gpio_config(&config);
    if (result == ESP_OK) {
        result = gpio_set_level(LCD_EN, 0);
    }
    return result;
}

static esp_err_t lcd_nibble(uint8_t nibble, bool data)
{
    gpio_set_level(LCD_RS, data);
    for (size_t bit = 0; bit < sizeof(lcd_data) / sizeof(lcd_data[0]); ++bit) {
        gpio_set_level(lcd_data[bit], (nibble >> bit) & 1U);
    }
    esp_rom_delay_us(1);
    gpio_set_level(LCD_EN, 1);
    esp_rom_delay_us(1);
    gpio_set_level(LCD_EN, 0);
    return ESP_OK;
}
#endif

static esp_err_t lcd_byte(uint8_t value, bool data)
{
    esp_err_t result = lcd_nibble(value >> 4, data);
    if (result != ESP_OK) {
        return result;
    }
    result = lcd_nibble(value & 0x0f, data);
    // Write-only operation uses fixed execution delays in place of busy-flag reads.
    esp_rom_delay_us(!data && (value == 0x01 || value == 0x02) ? 2000 : 50);
    return result;
}

static esp_err_t lcd_write_line(uint8_t addr, const char *line)
{
    esp_err_t result = lcd_byte(addr, false);
    for (size_t i = 0; i < 16 && result == ESP_OK; ++i) {
        char letter = *line == '\0' ? ' ' : *line++;
        result = lcd_byte((uint8_t)letter, true);
    }
    return result;
}

void puzzle_lcd_init(void)
{
    esp_err_t result = lcd_bus_init();
    if (result != ESP_OK) {
        ESP_LOGW(LCD_TAG, "LCD bus unavailable: %s", esp_err_to_name(result));
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(50));
    const uint8_t init_nibbles[] = { 3, 3, 3, 2 };
    for (size_t i = 0; i < sizeof(init_nibbles) && result == ESP_OK; ++i) {
        result = lcd_nibble(init_nibbles[i], false);
        esp_rom_delay_us(5000);
    }
    const uint8_t init_commands[] = { 0x28, 0x08, 0x01, 0x06, 0x0c };
    for (size_t i = 0; i < sizeof(init_commands) && result == ESP_OK; ++i) {
        result = lcd_byte(init_commands[i], false);
    }
    lcd_ready = result == ESP_OK;
    if (lcd_ready) {
        puzzle_lcd_show(0);
    } else {
        ESP_LOGW(LCD_TAG, "LCD initialization failed: %s", esp_err_to_name(result));
    }
}

void puzzle_lcd_show(uint32_t ciphertext)
{
    if (!lcd_ready) {
        return;
    }
    char line[17] = "Solve hardware";
    if (ciphertext != 0) {
        snprintf(line, sizeof(line), "C = %lu", (unsigned long)ciphertext);
    }
    if (lcd_write_line(0x80, "PUZZLE BOX") != ESP_OK ||
        lcd_write_line(0xc0, line) != ESP_OK) {
        ESP_LOGW(LCD_TAG, "LCD write failed");
    }
}
#endif
