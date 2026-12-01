#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    STAGE_TEMPO, STAGE_LIGHT, STAGE_JOYSTICK, STAGE_FLASH, STAGE_CODE,
    STAGE_RSA, STAGE_RELEASE, STAGE_OPEN, STAGE_TIME_UP,
} puzzle_stage_t;

typedef struct {
    puzzle_stage_t stage;
    uint32_t seconds_left;
    uint32_t ciphertext;
    unsigned joystick_steps;
    const char *feedback;
} puzzle_status_t;

typedef struct {
    bool rsa_attempt;
    uint32_t number;  // LED code, or numeric answer for an RSA attempt
    uint32_t key;
} puzzle_attempt_t;

puzzle_status_t puzzle_status(void);
bool puzzle_submit(puzzle_attempt_t attempt);
void puzzle_web_start(void);
