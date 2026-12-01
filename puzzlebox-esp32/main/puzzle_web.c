#include "sdkconfig.h"

#ifndef CONFIG_PUZZLE_VERIFIER
#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

#include "puzzle_game.h"
#include "puzzle_logic.h"

extern const char portal_html[] asm("_binary_index_html_start");

static esp_err_t serve_portal(httpd_req_t *request)
{
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, portal_html);
}

static esp_err_t serve_status(httpd_req_t *request)
{
    puzzle_status_t status = puzzle_status();
    // Feedback strings are fixed in firmware and contain no JSON metacharacters.
    char json[350];
    snprintf(json, sizeof(json),
             "{\"stage\":%u,\"seconds\":%lu,\"cipher\":%lu,\"keyN\":%u,\"keyE\":%u,"
             "\"steps\":%u,\"feedback\":\"%s\"}",
             (unsigned)status.stage, (unsigned long)status.seconds_left,
             (unsigned long)status.ciphertext, (unsigned)RSA_N, (unsigned)RSA_E,
             status.joystick_steps, status.feedback);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_sendstr(request, json);
}

static esp_err_t submit_answer(httpd_req_t *request)
{
    char body[24];
    if (request->content_len == 0 || request->content_len >= sizeof(body)) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid input length.");
    }
    size_t received = 0;
    while (received < request->content_len) {
        int count = httpd_req_recv(request, body + received, request->content_len - received);
        if (count <= 0) {
            return ESP_FAIL;
        }
        received += count;
    }
    if (memchr(body, '\0', received) != NULL) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid input.");
    }
    body[received] = '\0';
    puzzle_attempt_t attempt = { .rsa_attempt = strcmp(request->uri, "/rsa") == 0 };
    puzzle_stage_t expected_stage = attempt.rsa_attempt ? STAGE_RSA : STAGE_CODE;
    if (puzzle_status().stage != expected_stage) {
        httpd_resp_set_status(request, "409 Conflict");
        return httpd_resp_sendstr(request, "This puzzle stage is inactive.");
    }

    bool valid;
    if (attempt.rsa_attempt) {
        char *answer = strchr(body, ',');
        if (answer != NULL) {
            *answer++ = '\0';
        }
        valid = answer && parse_decimal(body, RSA_N - 1, &attempt.key) &&
                parse_decimal(answer, RSA_N - 1, &attempt.number);
    } else {
        valid = received == 3 && parse_decimal(body, 999, &attempt.number);
    }
    if (!valid) {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
                                  "Use the keypad to enter the requested numbers.");
    }
    if (!puzzle_submit(attempt)) {
        httpd_resp_set_status(request, "503 Service Unavailable");
        return httpd_resp_sendstr(request, "Keypad is busy. Try again.");
    }
    httpd_resp_set_status(request, "202 Accepted");
    return httpd_resp_sendstr(request, "Checking the submission.");
}

void puzzle_web_start(void)
{
    esp_err_t result = nvs_flash_init();
    if (result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        result = nvs_flash_init();
    }
    ESP_ERROR_CHECK(result);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_netif_create_default_wifi_ap() ? ESP_OK : ESP_FAIL);

    const wifi_init_config_t driver = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&driver));
    wifi_config_t config = {
        .ap = { .ssid = "Puzzle Box", .channel = 1,
                .max_connection = 3, .authmode = WIFI_AUTH_OPEN },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &config));
    ESP_ERROR_CHECK(esp_wifi_start());

    httpd_config_t server_config = HTTPD_DEFAULT_CONFIG();
    server_config.recv_wait_timeout = 2;
    server_config.lru_purge_enable = true;
    httpd_handle_t server;
    ESP_ERROR_CHECK(httpd_start(&server, &server_config));
    const httpd_uri_t routes[] = {
        { .uri = "/", .method = HTTP_GET, .handler = serve_portal },
        { .uri = "/status", .method = HTTP_GET, .handler = serve_status },
        { .uri = "/code", .method = HTTP_POST, .handler = submit_answer },
        { .uri = "/rsa", .method = HTTP_POST, .handler = submit_answer },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &routes[i]));
    }
}
#endif
