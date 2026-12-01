#pragma once

#include <stdint.h>

typedef enum { VERIFY_REJECTED, VERIFY_CORRECT, VERIFY_UNREACHABLE } verify_result_t;

void puzzle_link_init(void);
void puzzle_show_cipher(uint32_t ciphertext);
verify_result_t puzzle_verify(uint32_t ciphertext, uint32_t key, uint32_t encrypted_answer);
void puzzle_verifier_run(void);
