#include "sdkconfig.h"
#include "puzzle_link.h"

#include <stdio.h>

#include "puzzle_io.h"
#include "puzzle_logic.h"

#if !defined(CONFIG_PUZZLE_CONTROLLER_UART) || defined(CONFIG_PUZZLE_BENCH_TEST)
static bool decrypt_and_check(uint32_t ciphertext, uint32_t key, uint32_t encrypted_answer)
{
    // Textbook RSA for the classroom. 61 * 53 = 3233, phi = 3120.
    // 17 * 2753 mod 3120 = 1.
    const uint32_t private_key = 2753;
    return key == private_key && ciphertext < RSA_N && encrypted_answer < RSA_N &&
           rsa_power(ciphertext, key) == TRIVIA_ANSWER &&
           rsa_power(encrypted_answer, key) == TRIVIA_ANSWER;
}
#endif

#ifndef CONFIG_PUZZLE_STANDALONE
#include <inttypes.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#define LINK_UART UART_NUM_2

static void uart_init(void)
{
    const uart_config_t config = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_param_config(LINK_UART, &config));
    ESP_ERROR_CHECK(uart_set_pin(LINK_UART, GPIO_NUM_17, GPIO_NUM_16,
                                UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(LINK_UART, 512, 0, 0, NULL, 0));
}

#if !defined(CONFIG_PUZZLE_BENCH_TEST) || defined(CONFIG_PUZZLE_VERIFIER)
typedef struct {
    char bytes[80];
    size_t used;
    bool overflow;
} line_reader_t;

// Keep partial lines across polls and drop oversized frames through the next newline.
static bool read_line(line_reader_t *line, char *out)
{
    for (;;) {
        uint8_t byte;
        if (uart_read_bytes(LINK_UART, &byte, 1, pdMS_TO_TICKS(20)) != 1) {
            return false;
        }
        if (byte == '\n') {
            bool valid = !line->overflow;
            line->bytes[line->used] = '\0';
            if (valid) {
                memcpy(out, line->bytes, line->used + 1);
            }
            line->used = 0;
            line->overflow = false;
            return valid;
        }
        if (line->used < sizeof(line->bytes) - 1) {
            line->bytes[line->used++] = (char)byte;
        } else {
            line->overflow = true;
            // Yield control to the deadline loop even if a peer sends continuous data.
            return false;
        }
    }
}
#endif
#endif

void puzzle_link_init(void)
{
#if !defined(CONFIG_PUZZLE_STANDALONE)
    uart_init();
#endif
#if defined(CONFIG_PUZZLE_CONTROLLER_UART) && defined(CONFIG_PUZZLE_BENCH_TEST)
    ESP_LOGW("bench", "Controller bench image: RSA verifier is local. Keep the latch linkage detached.");
#endif
#ifndef CONFIG_PUZZLE_CONTROLLER_UART
    puzzle_lcd_init();
#endif
}

#ifndef CONFIG_PUZZLE_VERIFIER
void puzzle_show_cipher(uint32_t ciphertext)
{
#if defined(CONFIG_PUZZLE_CONTROLLER_UART) && defined(CONFIG_PUZZLE_BENCH_TEST)
    ESP_LOGI("bench", "Ciphertext for LCD would be %" PRIu32, ciphertext);
#elif defined(CONFIG_PUZZLE_CONTROLLER_UART)
    char message[24];
    snprintf(message, sizeof(message), "C %" PRIu32 "\n", ciphertext);
    uart_write_bytes(LINK_UART, message, strlen(message));
#else
    puzzle_lcd_show(ciphertext);
#endif
}

verify_result_t puzzle_verify(uint32_t ciphertext, uint32_t key, uint32_t encrypted_answer)
{
#if defined(CONFIG_PUZZLE_CONTROLLER_UART) && !defined(CONFIG_PUZZLE_BENCH_TEST)
    uint32_t id = esp_random();
    char message[80];
    uart_flush_input(LINK_UART);
    snprintf(message, sizeof(message), "V %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32 "\n",
             id, ciphertext, key, encrypted_answer);
    if (uart_write_bytes(LINK_UART, message, strlen(message)) < 0) {
        return VERIFY_UNREACHABLE;
    }

    char response[80];
    line_reader_t reader = {0};
    const int64_t deadline = esp_timer_get_time() + 800000;
    while (esp_timer_get_time() < deadline) {
        uint32_t received_id;
        unsigned correct;
        char extra;
        if (read_line(&reader, response) &&
            sscanf(response, "R %" SCNu32 " %1u%c", &received_id, &correct, &extra) == 2 &&
            received_id == id && correct <= 1) {
            return correct ? VERIFY_CORRECT : VERIFY_REJECTED;
        }
    }
    return VERIFY_UNREACHABLE;
#else
    return decrypt_and_check(ciphertext, key, encrypted_answer)
           ? VERIFY_CORRECT : VERIFY_REJECTED;
#endif
}
#else
// Apply the same parser and RSA decision to live UART and bench vectors.
static bool verifier_message(const char *message, char *response, size_t capacity,
                             uint32_t *display_cipher)
{
    *display_cipher = RSA_N;
    uint32_t id, ciphertext, key, encrypted_answer;
    char extra;
    if (sscanf(message, "C %" SCNu32 "%c", &ciphertext, &extra) == 1 && ciphertext < RSA_N) {
        *display_cipher = ciphertext;
    } else if (sscanf(message, "V %" SCNu32 " %" SCNu32 " %" SCNu32 " %" SCNu32 "%c",
                      &id, &ciphertext, &key, &encrypted_answer, &extra) == 4) {
        bool correct = decrypt_and_check(ciphertext, key, encrypted_answer);
        snprintf(response, capacity, "R %" PRIu32 " %u\n", id, (unsigned)correct);
        *display_cipher = ciphertext;
        return true;
    }
    return false;
}

#ifdef CONFIG_PUZZLE_BENCH_TEST
static void verifier_bench(void)
{
    static const struct {
        const char *request;
        const char *expected;
    } vectors[] = {
        { "V 10 1992 2753 1992", "R 10 1\n" },
        { "V 11 1992 2752 1992", "R 11 0\n" },
        { "V 12 1992 2753 1", "R 12 0\n" },
        { "V 13 1992 2753 1992 extra", NULL },
    };
    char response[32];
    uint32_t display_cipher;
    for (size_t i = 0; i < sizeof(vectors) / sizeof(vectors[0]); ++i) {
        bool replied = verifier_message(vectors[i].request, response, sizeof(response), &display_cipher);
        bool pass = vectors[i].expected == NULL ? !replied :
                    replied && strcmp(response, vectors[i].expected) == 0;
        if (pass) {
            ESP_LOGI("bench", "Verifier vector %u PASS", (unsigned)(i + 1));
        } else {
            ESP_LOGE("bench", "Verifier vector %u FAIL", (unsigned)(i + 1));
        }
    }
    verifier_message("C 1992", response, sizeof(response), &display_cipher);
    if (display_cipher == 1992) {
        puzzle_lcd_show(display_cipher);
        ESP_LOGI("bench", "Display message PASS. LCD should show PUZZLE BOX / C = 1992");
    } else {
        ESP_LOGE("bench", "Display message FAIL");
    }

    const char probe[] = "UART2 BENCH";
    char received[80];
    line_reader_t reader = {0};
    uart_flush_input(LINK_UART);
    uart_write_bytes(LINK_UART, probe, sizeof(probe) - 1);
    uart_write_bytes(LINK_UART, "\n", 1);
    const int64_t deadline = esp_timer_get_time() + 200000;
    bool success = false;
    while (esp_timer_get_time() < deadline) {
        if (read_line(&reader, received) && strcmp(received, probe) == 0) {
            success = true;
            break;
        }
    }
    if (success) {
        ESP_LOGI("bench", "UART2 loopback PASS");
    } else {
        ESP_LOGW("bench", "UART2 loopback not seen. For this optional test, jumper TX2 to RX2 on ESP32 2 and reset.");
    }
}
#endif

void puzzle_verifier_run(void)
{
#ifdef CONFIG_PUZZLE_BENCH_TEST
    verifier_bench();
#endif
    char message[80];
    char response[32];
    line_reader_t reader = {0};
    for (;;) {
        if (read_line(&reader, message)) {
            uint32_t display_cipher;
            if (verifier_message(message, response, sizeof(response), &display_cipher)) {
                uart_write_bytes(LINK_UART, response, strlen(response));
            }
            if (display_cipher < RSA_N) {
                puzzle_lcd_show(display_cipher);
            }
        }
    }
}
#endif
