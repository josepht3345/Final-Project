#include "puzzle_logic.h"

#include <stdlib.h>

uint32_t rsa_power(uint32_t base, uint32_t exponent)
{
    uint32_t result = 1;
    base %= RSA_N;
    while (exponent != 0) {
        if (exponent & 1U) {
            result = (result * base) % RSA_N;
        }
        base = (base * base) % RSA_N;
        exponent >>= 1;
    }
    return result;
}

bool parse_decimal(const char *text, uint32_t max, uint32_t *value)
{
    uint32_t number = 0;
    if (*text == '\0') {
        return false;
    }
    for (; *text != '\0'; ++text) {
        if (*text < '0' || *text > '9') {
            return false;
        }
        uint32_t digit = (uint32_t)(*text - '0');
        if (digit > max || number > (max - digit) / 10) {
            return false;
        }
        number = number * 10 + digit;
    }
    *value = number;
    return true;
}

int pot_interval_ms(int raw)
{
    return 1000 - raw * 950 / ADC_MAX;
}

bool tempo_locked(bool was_locked, int interval_ms, int target_ms)
{
    // A wider exit window keeps ADC noise from rapidly toggling the lock.
    return abs(interval_ms - target_ms) <= (was_locked ? 100 : 50);
}

direction_t joystick_direction(int dx, int dy)
{
    const int deadzone = 550;
    const int diagonal_margin = 170;
    if (abs(dx) > deadzone && abs(dx) > abs(dy) + diagonal_margin) {
        return dx > 0 ? JOY_RIGHT : JOY_LEFT;
    }
    if (abs(dy) > deadzone && abs(dy) > abs(dx) + diagonal_margin) {
        return dy < 0 ? JOY_UP : JOY_DOWN;
    }
    return JOY_CENTER;
}

size_t joystick_advance(size_t index, direction_t direction)
{
    static const direction_t solution[JOY_SEQUENCE_LENGTH] = {
        JOY_UP, JOY_RIGHT, JOY_LEFT,
    };
    if (index >= JOY_SEQUENCE_LENGTH || direction == JOY_CENTER) {
        return index;
    }
    return direction == solution[index] ? index + 1 : 0;
}
