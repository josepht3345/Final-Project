#include "sdkconfig.h"

#include "puzzle_link.h"

#ifdef CONFIG_PUZZLE_VERIFIER
void app_main(void)
{
    puzzle_link_init();
    puzzle_verifier_run();
}
#else
#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "puzzle_game.h"
#include "puzzle_io.h"
#include "puzzle_logic.h"

enum {
    GAME_SECONDS = 480, POLL_MS = 20, DEBOUNCE_MS = 150,
    LIGHT_RISE = 450, LIGHT_HOLD_MS = 500,
    ALERT_WRONG = 1,
};

static const char *TAG = "puzzle";
static const gpio_num_t leds[] = { LED_FIRST, LED_SECOND, LED_THIRD };
static const adc_channel_t pots[] = { POT_THIRD, POT_SECOND, POT_FIRST };

static SemaphoreHandle_t game_mutex;
static SemaphoreHandle_t hidden_press;
static SemaphoreHandle_t joystick_press;
static SemaphoreHandle_t unlock_sem;
static QueueHandle_t attempts;
static TaskHandle_t alarm_task_handle;

static puzzle_status_t status = { .stage = STAGE_TEMPO, .feedback = "" };
static int64_t deadline_ms;
static uint32_t led_code;
static uint32_t cipher;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static uint32_t seconds_remaining(void)
{
    int64_t remaining_ms = deadline_ms - now_ms();
    return remaining_ms > 0 ? (uint32_t)((remaining_ms + 999) / 1000) : 0;
}

static void lock_game(void)
{
    xSemaphoreTake(game_mutex, portMAX_DELAY);
    if (status.stage < STAGE_OPEN && now_ms() >= deadline_ms) {
        status.stage = STAGE_TIME_UP;
        status.feedback = "Time expired. Reset the ESP32 to start again.";
    }
}

static void unlock_game(void)
{
    xSemaphoreGive(game_mutex);
}

puzzle_status_t puzzle_status(void)
{
    lock_game();
    puzzle_status_t copy = status;
    if (copy.stage < STAGE_OPEN) {
        copy.seconds_left = seconds_remaining();
    }
    unlock_game();
    return copy;
}

bool puzzle_submit(puzzle_attempt_t attempt)
{
    return xQueueSend(attempts, &attempt, 0) == pdTRUE;
}

static void advance(puzzle_stage_t from, puzzle_stage_t to, const char *feedback)
{
    lock_game();
    if (status.stage == from) {
        status.stage = to;
        status.feedback = feedback;
    }
    unlock_game();
}

static void clear_leds(void)
{
    gpio_set_level(LED_TEMPO, 0);
    for (size_t i = 0; i < 3; ++i) {
        gpio_set_level(leds[i], 0);
    }
}

static void IRAM_ATTR input_isr(void *arg)
{
    gpio_num_t pin = (gpio_num_t)(uintptr_t)arg;
    BaseType_t woken = pdFALSE;
    // One pending edge per switch, coalesced until the puzzle task reads it.
    xSemaphoreGiveFromISR(pin == BUTTON_HIDDEN ? hidden_press : joystick_press, &woken);
    if (woken) {
        portYIELD_FROM_ISR();
    }
}

static void init_interrupts(void)
{
    const gpio_config_t buttons = {
        .pin_bit_mask = (1ULL << BUTTON_HIDDEN) | (1ULL << BUTTON_JOYSTICK),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&buttons));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(BUTTON_HIDDEN, input_isr,
                                        (void *)(uintptr_t)BUTTON_HIDDEN));
    ESP_ERROR_CHECK(gpio_isr_handler_add(BUTTON_JOYSTICK, input_isr,
                                        (void *)(uintptr_t)BUTTON_JOYSTICK));
}

static void alarm_task(void *arg)
{
    bool sounding = false;
    for (;;) {
        TickType_t timeout = sounding ? pdMS_TO_TICKS(240) : portMAX_DELAY;
        if (xTaskNotifyWait(0, UINT32_MAX, NULL, timeout) != pdTRUE) {
            puzzle_buzzer_set(false);
            sounding = false;
            continue;
        }
        puzzle_buzzer_set(true);
        sounding = true;
    }
}

static void servo_task(void *arg)
{
    for (;;) {
        xSemaphoreTake(unlock_sem, portMAX_DELAY);
        lock_game();
        if (status.stage == STAGE_RELEASE) {
            puzzle_servo_set(false);
            status.seconds_left = seconds_remaining();
            status.stage = STAGE_OPEN;
            status.feedback = "Verified. The servo has been commanded to unlock.";
        }
        unlock_game();
    }
}

static void code_task(void *arg)
{
    puzzle_attempt_t attempt;
    for (;;) {
        xQueueReceive(attempts, &attempt, portMAX_DELAY);
        lock_game();
        bool code_stage = status.stage == STAGE_CODE && !attempt.rsa_attempt;
        bool rsa_stage = status.stage == STAGE_RSA && attempt.rsa_attempt;
        bool show_cipher = false;
        if (code_stage) {
            if (attempt.number == led_code) {
                status.stage = STAGE_RSA;
                status.ciphertext = cipher;
                status.feedback = "LED code accepted.";
                show_cipher = true;
            } else {
                status.feedback = "Wrong LED code. Press the hidden button to replay it.";
            }
        }
        unlock_game();

        if (show_cipher) {
            puzzle_show_cipher(cipher);
        } else if (code_stage) {
            xTaskNotify(alarm_task_handle, ALERT_WRONG, eSetBits);
        }
        if (!rsa_stage) {
            continue;
        }

        uint32_t encrypted_answer = rsa_power(attempt.number, RSA_E);
        verify_result_t result = puzzle_verify(cipher, attempt.key, encrypted_answer);
        lock_game();
        if (status.stage == STAGE_RSA) {
            if (result == VERIFY_CORRECT) {
                status.stage = STAGE_RELEASE;
                status.feedback = "RSA verified. Releasing the latch.";
                xSemaphoreGive(unlock_sem);
            } else if (result == VERIFY_UNREACHABLE) {
                status.feedback = "Verifier did not reply. Check power and crossed UART wiring.";
            } else {
                status.feedback = "Wrong private exponent or answer. Try again.";
                xTaskNotify(alarm_task_handle, ALERT_WRONG, eSetBits);
            }
        }
        unlock_game();
    }
}

static int sample_baseline(adc_channel_t channel, int fallback)
{
    int sum = 0;
    unsigned count = 0;
    for (unsigned i = 0; i < 12; ++i) {
        int raw;
        if (puzzle_read_adc(channel, &raw)) {
            sum += raw;
            ++count;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return count ? sum / (int)count : fallback;
}

static bool pressed(SemaphoreHandle_t button, int64_t *last, int64_t time)
{
    if (xSemaphoreTake(button, 0) != pdTRUE || time - *last < DEBOUNCE_MS) {
        return false;
    }
    *last = time;
    return true;
}

typedef struct {
    int target_ms;
    int64_t tempo_next;
    bool tempo_on;
    int64_t next[3];
    bool on[3];
    bool matched[3];
} tempo_t;

static void scramble_tempo(tempo_t *tempo, int64_t time)
{
    int target;
    do {
        target = 150 + esp_random() % 751;
    } while (target == tempo->target_ms);
    *tempo = (tempo_t) { .target_ms = target, .tempo_next = time + target };
    clear_leds();
}

static bool update_tempo(tempo_t *tempo, int64_t time)
{
#ifdef CONFIG_PUZZLE_BENCH_TEST
    static int64_t next_log_ms;
    const bool log_sample = time >= next_log_ms;
    int samples[3] = { -1, -1, -1 };
    int intervals[3] = { -1, -1, -1 };
#endif
    if (time >= tempo->tempo_next) {
        tempo->tempo_next += tempo->target_ms;
        tempo->tempo_on = !tempo->tempo_on;
        gpio_set_level(LED_TEMPO, tempo->tempo_on);
    }

    bool all_matched = true;
    for (size_t i = 0; i < 3; ++i) {
        int raw;
        if (!puzzle_read_adc(pots[i], &raw)) {
            all_matched = false;
            continue;
        }
        int interval = pot_interval_ms(raw);
#ifdef CONFIG_PUZZLE_BENCH_TEST
        samples[i] = raw;
        intervals[i] = interval;
#endif
        tempo->matched[i] = tempo_locked(tempo->matched[i], interval, tempo->target_ms);
        if (tempo->matched[i]) {
            tempo->next[i] = time + interval;
            tempo->on[i] = tempo->tempo_on;
        } else if (time >= tempo->next[i]) {
            tempo->next[i] = time + interval;
            tempo->on[i] = !tempo->on[i];
        }
        gpio_set_level(leds[i], tempo->on[i]);
        all_matched = all_matched && tempo->matched[i];
    }
#ifdef CONFIG_PUZZLE_BENCH_TEST
    if (log_sample) {
        ESP_LOGI("bench", "LED 1/2/3 ADC: %d/%d/%d, toggle ms: %d/%d/%d, reference: %d ms",
                 samples[0], samples[1], samples[2],
                 intervals[0], intervals[1], intervals[2], tempo->target_ms);
        next_log_ms = time + 1000;
    }
#endif
    return all_matched;
}

static void flash_code(void)
{
    const uint32_t digits[] = { led_code / 100, led_code / 10 % 10, led_code % 10 };
    for (size_t i = 0; i < 3; ++i) {
        vTaskDelay(pdMS_TO_TICKS(500));
        for (uint32_t count = 0; count < digits[i]; ++count) {
            if (puzzle_status().stage != STAGE_FLASH) {
                return;
            }
            gpio_set_level(leds[i], 1);
            vTaskDelay(pdMS_TO_TICKS(220));
            gpio_set_level(leds[i], 0);
            vTaskDelay(pdMS_TO_TICKS(220));
        }
    }
    // Ignore button edges accumulated during playback.
    xSemaphoreTake(hidden_press, 0);
    advance(STAGE_FLASH, STAGE_CODE, "Enter the three LED counts in order.");
}

static void puzzle_task(void *arg)
{
    const int center_x = sample_baseline(JOYSTICK_X, 2048);
    const int center_y = sample_baseline(JOYSTICK_Y, 2048);
    const int ambient = sample_baseline(LIGHT_SENSOR, 1200);
    const int light_target = ambient + LIGHT_RISE;
    ESP_LOGI(TAG, "ADC baseline X=%d Y=%d light=%d, light target=%d",
             center_x, center_y, ambient, light_target);
    if (light_target > ADC_MAX) {
        ESP_LOGW(TAG, "Cover the light sensor and reset to recalibrate below saturation");
    }

    tempo_t tempo = {0};
    scramble_tempo(&tempo, now_ms());
    int64_t light_since = -1;
    int64_t last_hidden = -DEBOUNCE_MS;
    int64_t last_joystick = -DEBOUNCE_MS;
    size_t joystick_steps = 0;

    for (;;) {
        int64_t time = now_ms();
        bool hidden = pressed(hidden_press, &last_hidden, time);
        bool joystick = pressed(joystick_press, &last_joystick, time);
        switch (puzzle_status().stage) {
        case STAGE_TEMPO: {
            bool matched = update_tempo(&tempo, time);
            if (hidden && matched) {
                clear_leds();
                advance(STAGE_TEMPO, STAGE_LIGHT, "All three LEDs matched.");
            } else if (hidden) {
                scramble_tempo(&tempo, time);
                advance(STAGE_TEMPO, STAGE_TEMPO, "LEDs weren't synced. New tempo.");
                xTaskNotify(alarm_task_handle, ALERT_WRONG, eSetBits);
            }
            break;
        }
        case STAGE_LIGHT: {
            int light;
            if (!puzzle_read_adc(LIGHT_SENSOR, &light) || light < light_target) {
                light_since = -1;
            } else if (light_since < 0) {
                light_since = time;
            } else if (time - light_since >= LIGHT_HOLD_MS) {
                advance(STAGE_LIGHT, STAGE_JOYSTICK, "Light clue accepted.");
            }
            break;
        }
        case STAGE_JOYSTICK: {
            if (!joystick) {
                break;
            }
            int x, y;
            if (!puzzle_read_adc(JOYSTICK_X, &x) || !puzzle_read_adc(JOYSTICK_Y, &y)) {
                break;
            }
            int dx = x - center_x;
            int dy = y - center_y;
#ifdef CONFIG_PUZZLE_INVERT_X
            dx = -dx;
#endif
#ifdef CONFIG_PUZZLE_INVERT_Y
            dy = -dy;
#endif
            direction_t direction = joystick_direction(dx, dy);
            size_t previous = joystick_steps;
            joystick_steps = joystick_advance(joystick_steps, direction);
            lock_game();
            if (status.stage == STAGE_JOYSTICK) {
                status.joystick_steps = joystick_steps;
                if (joystick_steps == JOY_SEQUENCE_LENGTH) {
                    status.stage = STAGE_FLASH;
                    status.feedback = "Sequence accepted. Watch the three LEDs.";
                } else if (direction == JOY_CENTER) {
                    status.feedback = "Tilt the stick clearly in one direction and click.";
                } else if (joystick_steps <= previous) {
                    status.feedback = "Wrong direction. Start the sequence again.";
                    xTaskNotify(alarm_task_handle, ALERT_WRONG, eSetBits);
                } else {
                    status.feedback = "Direction accepted.";
                }
            }
            unlock_game();
            break;
        }
        case STAGE_FLASH:
            flash_code();
            break;
        case STAGE_CODE:
            if (hidden) {
                advance(STAGE_CODE, STAGE_FLASH, "Replaying the LED code.");
            }
            break;
        case STAGE_OPEN:
        case STAGE_TIME_UP:
            clear_leds();
            vTaskDelete(NULL);
            return;
        case STAGE_RSA:
        case STAGE_RELEASE:
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}

void app_main(void)
{
    puzzle_io_init();
    puzzle_link_init();
    puzzle_show_cipher(0);
    game_mutex = xSemaphoreCreateMutex();
    hidden_press = xSemaphoreCreateBinary();
    joystick_press = xSemaphoreCreateBinary();
    unlock_sem = xSemaphoreCreateBinary();
    attempts = xQueueCreate(3, sizeof(puzzle_attempt_t));
    ESP_ERROR_CHECK(game_mutex && hidden_press && joystick_press && unlock_sem && attempts
                    ? ESP_OK : ESP_ERR_NO_MEM);

    // Nonzero digits are distinguishable as flashes without a separate zero signal.
    led_code = 0;
    for (int i = 0; i < 3; ++i) {
        led_code = led_code * 10 + 1 + esp_random() % 9;
    }
    cipher = rsa_power(TRIVIA_ANSWER, RSA_E);
    deadline_ms = now_ms() + 1000 * GAME_SECONDS;
    ESP_ERROR_CHECK(xTaskCreate(alarm_task, "buzzer", 3072, NULL, 8, &alarm_task_handle)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    init_interrupts();
    ESP_ERROR_CHECK(xTaskCreate(code_task, "code and RSA", 4096, NULL, 7, NULL)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(servo_task, "servo latch", 3072, NULL, 6, NULL)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(puzzle_task, "physical puzzles", 4096, NULL, 5, NULL)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    puzzle_web_start();
}
#endif
