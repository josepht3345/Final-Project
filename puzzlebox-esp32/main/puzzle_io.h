#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"

#define LED_FIRST GPIO_NUM_26
#define LED_SECOND GPIO_NUM_19
#define LED_THIRD GPIO_NUM_4
#define LED_TEMPO GPIO_NUM_18
#define BUTTON_HIDDEN GPIO_NUM_5
#define BUTTON_JOYSTICK GPIO_NUM_23

enum {
    POT_FIRST = ADC_CHANNEL_5,   // GPIO33
    POT_SECOND = ADC_CHANNEL_4,  // GPIO32
    POT_THIRD = ADC_CHANNEL_7,   // GPIO35
    JOYSTICK_X = ADC_CHANNEL_6,  // GPIO34
    JOYSTICK_Y = ADC_CHANNEL_3,  // GPIO39
    LIGHT_SENSOR = ADC_CHANNEL_0 // GPIO36
};

void puzzle_io_init(void);
void puzzle_servo_set(bool locked);
void puzzle_buzzer_set(bool on);
bool puzzle_read_adc(adc_channel_t channel, int *raw);
void puzzle_lcd_init(void);
void puzzle_lcd_show(uint32_t ciphertext);
