#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    ADC_MAX = 4095,
    RSA_N = 3233,
    RSA_E = 17,
    TRIVIA_ANSWER = 32,
    JOY_SEQUENCE_LENGTH = 3,
};

typedef enum { JOY_CENTER, JOY_UP, JOY_RIGHT, JOY_DOWN, JOY_LEFT } direction_t;

uint32_t rsa_power(uint32_t base, uint32_t exponent);
bool parse_decimal(const char *text, uint32_t max, uint32_t *value);
int pot_interval_ms(int raw);
bool tempo_locked(bool was_locked, int interval_ms, int target_ms);
direction_t joystick_direction(int dx, int dy);
size_t joystick_advance(size_t index, direction_t direction);
