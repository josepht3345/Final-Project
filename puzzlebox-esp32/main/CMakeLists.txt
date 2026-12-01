idf_component_register(
    SRCS "main.c" "puzzle_logic.c" "puzzle_io.c" "puzzle_link.c" "puzzle_web.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_driver_gpio esp_driver_ledc esp_driver_i2c esp_driver_uart
                  esp_adc esp_timer esp_hw_support esp_http_server esp_wifi esp_netif
                  esp_event nvs_flash
    EMBED_TXTFILES "index.html"
)
