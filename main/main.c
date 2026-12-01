#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

//Headers for Access Point
#include <string.h>
#include <stdlib.h>
#include "esp_http_server.h"
#include "esp_mac.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif.h"


//headers for UART
#include "driver/uart_vfs.h"
#include "driver/uart.h"


#include "driver/gpio.h"
#include "rom/gpio.h"
#include "driver/ledc.h"
#include "esp_adc/adc_oneshot.h"

#include "esp_timer.h"
#include "esp_random.h"

#define SERVOPIN 15
#define S_LOCKED (3277 * (1.5))
#define S_UNLOCKED (3277 * (.6))

//cannot use ADC2 
#define ADCPIN1 ADC_CHANNEL_5 //GPIO 33
#define ADCPIN2 ADC_CHANNEL_4 //GPIO 32
#define ADCPIN3 ADC_CHANNEL_7 //GPIO 35
#define LED1 26 
#define LED2 19
#define LED3 4
#define TEMPOLED 18
#define BUTTON1 5 //needs to be interrupt //scrambles or solves step 1 
#define GPIO_INPUT_PIN_SEL (1ULL << BUTTON1)
#define ADC_MAX 4095
#define slow_blink 1000 //1000ms per toggle
#define fast_blink 50
#define threshold 100
#define release_threshold 50
#define TX_PIN 17
#define RX_PIN 16
#define UART_NUM UART_NUM_2 //using RX2 TX2
#define LOOPBACK_TEST 0
#define RSA_N 3233
#define RSA_E 23 //rsa z = 3120 GCD(3120,23) = 1



//UART BUFFER SIZE
static const int RX_BUF_SIZE = 128;

//LEDS BLINK FROM 50ms to 1000ms
static volatile TickType_t lastTime1 = 0;  //debounce protection
static int all_leds[] = {LED1,LED2,LED3,TEMPOLED};

//global flags
volatile bool g_unlocked = false; //if true -> website has been unlocked
volatile int g_password = 0;    // will == a random 3 digit number between 100-800
volatile int g_stage = 0; //4 stages 4 questions 
bool synced = false; //is task 1 synchronized? 

//SSID, PASS, and MAX Connections 
#define EXAMPLE_ESP_WIFI_SSID "Puzzle Box" //Name of the wifi or Hotspot
#define EXAMPLE_ESP_WIFI_PASS "" //password for the AP
#define EXAMPLE_MAX_STA_CONN 3
//const static char http_index_hml[]; //put html here

SemaphoreHandle_t Step1Sem;
SemaphoreHandle_t Step2Sem;
SemaphoreHandle_t Step3Sem;

adc_oneshot_unit_handle_t puzzletask1;

static const char *TAG = "wifi softAP";
//website 
static const char http_index_hml[] =
"<!DOCTYPE html><html><head><meta charset='UTF-8'>"
"<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
"<title>Home Page</title>"
"<style>"
"*{margin:0;padding:0}"
"body{background-color:#D4DCE2}"
".header{width:100%;height:55px;color:white;background-color:#04254D;padding:0;text-align:center}"
".header h1{color:white;vertical-align:center;font-size:42px}"
".btn{margin:0;margin-top:.5%;background-color:#d041fb;width:48%;border:none;color:white;padding:25px 38px;text-align:center;text-decoration:none;font-size:16px}"
"</style></head><body>"
"<div class='header'><h1 id='title'>Unlock the Puzzle Box</h1></div>"
"<div id='question'></div>"
"<div id='keypad'>"
"<input class='btn' id='btn0' type='button' value='0' onclick='addDigit(0)'>"
"<input class='btn' id='btn1' type='button' value='1' onclick='addDigit(1)'>"
"<input class='btn' id='btn2' type='button' value='2' onclick='addDigit(2)'>"
"<input class='btn' id='btn3' type='button' value='3' onclick='addDigit(3)'>"
"<input class='btn' id='btn4' type='button' value='4' onclick='addDigit(4)'>"
"<input class='btn' id='btn5' type='button' value='5' onclick='addDigit(5)'>"
"<input class='btn' id='btn6' type='button' value='6' onclick='addDigit(6)'>"
"<input class='btn' id='btn7' type='button' value='7' onclick='addDigit(7)'>"
"<input class='btn' id='btn8' type='button' value='8' onclick='addDigit(8)'>"
"<input class='btn' id='btn9' type='button' value='9' onclick='addDigit(9)'>"
"<input class='btn' id='clear' type='button' value='Clear' onclick='clearbox()'>"
"<input class='btn' id='send' type='button' value='Send' onclick='sendRequest()'>"
"<input type='text' id='numBox' maxlength='3' readonly>"
"</div>"
"<script>"
"var MAX_DIGITS=3;"
"var mode='locked';"
"var stage=0;"
"function addDigit(d){"
"var textbox=document.getElementById('numBox');"
"if(textbox.value.length>=MAX_DIGITS){return;}"
"textbox.value=textbox.value+d;"
"}"
"function clearbox(){document.getElementById('numBox').value='';}"
"function loadQuestion(){"
"fetch('/question')"
".then(function(r){return r.text();})"
".then(function(text){"
"document.getElementById('question').innerText=(text==='done')?'All Done':text;"
"});"
"}"
"function sendRequest(){"
"var boxvalue=document.getElementById('numBox').value;"
"if(boxvalue===''||mode==='done'){return;}"
"var url=(mode==='locked')?'/send?value='+boxvalue:'/answer?value='+boxvalue;"
"fetch(url)"
".then(function(r){return r.text();})"
".then(function(res){"
"if(res==='correct'){"
"if(mode==='locked'){"
"mode='trivia';"
"document.getElementById('title').innerText='Answer 4 Trivia Questions';"
"}else if(mode==='trivia'){"
"stage++;"
"if(stage===3){"
"mode='transmit';"
"document.getElementById('send').value='Transmit';"
"}"
"}else{"
"mode='done';"
"}"
"loadQuestion();"
"}"
"clearbox();"
"});"
"}"
"</script></body></html>";

static const char *questions[] = {
"How many days in a year?",
"What fictional element caused a zombie apocalypse?",
"Error [???] Not Found?",
"Never Forget?"};

static const int answers[3] = {365, 115, 404}; //4th answer transmitted over UART


static uint32_t modpow(uint32_t base, uint32_t exp, uint32_t mod) {
    uint64_t result = 1;
    uint64_t b = base % mod;
    while (exp > 0) {
        if (exp & 1) result = (result * b) % mod;
        b = (b * b) % mod; 
        exp >>= 1;
    }
    return (uint32_t) result;
}

static uint32_t encrypt_num(uint32_t num) {
    return modpow(num, RSA_E, RSA_N);
}


void uart_init (void) {
    const uart_config_t uart_config = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    uart_driver_install(UART_NUM, RX_BUF_SIZE * 2, 0,0,NULL,0);
    uart_param_config(UART_NUM, &uart_config);
    uart_set_pin(UART_NUM, TX_PIN, RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
}

static void wifi_event_handler(void* arg, esp_event_base_t event_base,
int32_t event_id, void* event_data) {
	if (event_id == WIFI_EVENT_AP_STACONNECTED){
		wifi_event_ap_staconnected_t* event = (wifi_event_ap_staconnected_t*) event_data;
		ESP_LOGI(TAG, "station " MACSTR " join, AID=%d", MAC2STR(event->mac), event->aid);
	}
	else if(event_id == WIFI_EVENT_AP_STADISCONNECTED){
		wifi_event_ap_stadisconnected_t* event = (wifi_event_ap_stadisconnected_t*) event_data;
		ESP_LOGI(TAG, "station " MACSTR " leave, AID=%d", MAC2STR(event->mac), event->aid);
	}
}

void wifi_init_softap()
{
    //esp_error_check aborts and reboots if calls fail
	ESP_ERROR_CHECK(esp_netif_init());
	    ESP_ERROR_CHECK(esp_event_loop_create_default());
	    esp_netif_create_default_wifi_ap();
        //default settings
	    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
	    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

	    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,
	                                                        ESP_EVENT_ANY_ID,
	                                                        &wifi_event_handler,
	                                                        NULL,
	                                                        NULL));
    //ESP_ERROR_CHECK(esp_wifi_init(&cfg)); //initialize esp_wifi
    //Set wifi as custom SSID, PASS, STA and WPA security
    wifi_config_t wifi_config = {
                                    .ap = {
                                    .ssid = EXAMPLE_ESP_WIFI_SSID,
                                    .ssid_len = strlen(EXAMPLE_ESP_WIFI_SSID),
                                    .password = EXAMPLE_ESP_WIFI_PASS,
                                    .max_connection = EXAMPLE_MAX_STA_CONN,
                                    .authmode = WIFI_AUTH_WPA_WPA2_PSK
                                    },
                                };
    //if theres no password -> which i wont set -> set as open 
    if (strlen(EXAMPLE_ESP_WIFI_PASS) == 0) {
        wifi_config.ap.authmode = WIFI_AUTH_OPEN; // set authenication as open
    }
    //router mode
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP)); //set wifi as access point
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi_config)); //set wifi to configuration
    ESP_ERROR_CHECK(esp_wifi_start()); //start wifi
    ESP_LOGI(TAG, "wifi_init_softap finished.SSID:%s password:%s",
    EXAMPLE_ESP_WIFI_SSID, EXAMPLE_ESP_WIFI_PASS);
}

//req is browser requests --> how we send replys 

static esp_err_t index_handler(httpd_req_t *req) {
    //render as webpage 
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, http_index_hml, HTTPD_RESP_USE_STRLEN);
}

//handler for send button
static esp_err_t send_handler(httpd_req_t *req) {
char query[32]; //recieves everything after ? 
char val[8];    //receives values
const char *reply = "wrong"; //defualt response 
//if theres a string and a value otherwise return wrong
if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
    httpd_query_key_value(query, "value", val, sizeof(val)) == ESP_OK) {
    int guess = atoi (val);

    if (g_password !=0 && guess == g_password) {
        reply = "correct";
        g_unlocked = true;
        
    }
}
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req,reply);
}

static esp_err_t answer_handler(httpd_req_t *req) {
    char query[32]; char val[8]; const char *reply = "wrong"; //default 
    if (g_unlocked && g_stage < 4 &&
        httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "value", val, sizeof(val)) == ESP_OK) {
            
            if (g_stage < 3) {

            if (atoi(val) == answers[g_stage]) {
                reply = "correct";
                g_stage++; //increments the stage if correct
            }
        }
        else {
            uart_flush_input(UART_NUM);
            char msg[16];
            uint32_t cipher = encrypt_num((uint32_t)atoi(val));
            //pushing val as a string into msg / len is length of buffer
            int len = snprintf(msg, sizeof(msg), "%lu\n", (unsigned long)cipher); 
            uart_write_bytes(UART_NUM, msg, len);

        #if LOOPBACK_TEST
            uart_wait_tx_done(UART_NUM, pdMS_TO_TICKS(100));   // let "911\n" finish sending
            uart_flush_input(UART_NUM);                        // discard the echo of our own message
            if (atoi(val) == 911) {                            // pretend to be ESP2
                uart_write_bytes(UART_NUM, "Y", 1);            // this loops back into our RX
            }
        #endif

            uint8_t c = 0; //holds response of the second ESP32
            if (uart_read_bytes(UART_NUM, &c, 1, pdMS_TO_TICKS(1500)) == 1 && c == 'Y') {
                reply = "correct";
                g_stage++;
                xSemaphoreGive(Step3Sem);
            }
            }
        }
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_sendstr(req,reply);
}

static esp_err_t question_handler(httpd_req_t *req) {
if (!g_unlocked) {
    return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "locked");

}
httpd_resp_set_type(req, "text/plain");
if (g_stage >= 4) {

    return httpd_resp_sendstr(req, "done");

    
}
    return httpd_resp_sendstr(req, questions[g_stage]);
}


static void start_webserver(void) {
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t server = NULL; 
    if (httpd_start(&server, &config) == ESP_OK) {
        httpd_uri_t index_uri = { .uri = "/", .method = HTTP_GET, .handler = index_handler };
        httpd_uri_t send_uri = { .uri = "/send", .method = HTTP_GET, .handler = send_handler };
        httpd_uri_t question_uri = {.uri = "/question", .method = HTTP_GET, .handler = question_handler };
        httpd_uri_t answer_uri = {.uri = "/answer", .method = HTTP_GET, .handler = answer_handler };
        httpd_register_uri_handler(server, &index_uri); 
        httpd_register_uri_handler(server, &send_uri);
        httpd_register_uri_handler(server, &answer_uri);
        httpd_register_uri_handler(server, &question_uri);
    }
}

static void IRAM_ATTR B_Handler (void* arg) {
    uint32_t gpio_num = (uint32_t) arg;
    TickType_t TimeNOW = xTaskGetTickCountFromISR();
    if (gpio_num == BUTTON1) {
        if ((TimeNOW - lastTime1) >= pdMS_TO_TICKS(200)) {
            lastTime1 = TimeNOW;
            BaseType_t woken = pdFALSE; 
            xSemaphoreGiveFromISR(Step1Sem, &woken); //second arg is = pdTRUE when successfully taken  
    }
    }
}

void int_setup() {
    gpio_config_t io_conf;
    io_conf.intr_type = GPIO_INTR_NEGEDGE;
    io_conf.mode = GPIO_MODE_INPUT;
    io_conf.pin_bit_mask = GPIO_INPUT_PIN_SEL;
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io_conf.pull_up_en = GPIO_INPUT_PIN_SEL;
    gpio_config(&io_conf);
    gpio_install_isr_service(0);
    gpio_isr_handler_add(BUTTON1, B_Handler, (void*) BUTTON1);
}

void periphinit (void) {
 /* //Input Set Up 
    rom_gpio_pad_select_gpio(BUTTON1);
    gpio_set_direction(BUTTON1, GPIO_MODE_INPUT);
    gpio_pullup_en(BUTTON1); 
 */   
    //LED Set Up

    for (int i = 0; i < (sizeof(all_leds)/sizeof(all_leds[0])); i++) {
        rom_gpio_pad_select_gpio(all_leds[i]); 
        gpio_set_direction(all_leds[i], GPIO_MODE_OUTPUT);
        gpio_set_level(all_leds[i], 0);
    }
   
    //using ADC1 Channels 
    adc_oneshot_unit_init_cfg_t pot_handle = {.unit_id = ADC_UNIT_1}; 
    adc_oneshot_new_unit(&pot_handle, &puzzletask1);
    
    //Channel Set Up 
    adc_oneshot_chan_cfg_t pot_channel = {.bitwidth = ADC_BITWIDTH_12, .atten = ADC_ATTEN_DB_12};
    adc_oneshot_config_channel(puzzletask1, ADCPIN1, &pot_channel);
    adc_oneshot_config_channel(puzzletask1, ADCPIN2, &pot_channel);
    adc_oneshot_config_channel(puzzletask1, ADCPIN3, &pot_channel);


    //LEDC -> PWM FOR SERVO MOTOR 
    //3 things required for a pwm channel -> Timer -> Channel -> Update Duty Cycle 
    //Timer
    ledc_timer_config_t servo_lock = {.duty_resolution = LEDC_TIMER_16_BIT, .timer_num = 0, .freq_hz = 50, .speed_mode = LEDC_HIGH_SPEED_MODE, .clk_cfg = LEDC_AUTO_CLK};
    ledc_timer_config(&servo_lock);
    //LEDC Channel
    //for duty cycle remember  -> 1/50hz = 20ms , 16 bit resolution = 2^16 = 65536 -> 0-65535, 1ms = 5% = ~3277 -> 1ms duty cycle should point the servo to the left 
    ledc_channel_config_t servo_conf = {.gpio_num = SERVOPIN, .speed_mode = LEDC_HIGH_SPEED_MODE, .channel = 0, .duty = S_LOCKED, .hpoint = 0 }; 
    // *.60 percent -> unlocked, * 1.5 percent -> locked 
    ledc_channel_config(&servo_conf);
}

int scramble_tempo (void) { //generates an interval between 50ms 150ms and 950ms 
    int scramble_value = 150 + esp_random() % 751;
    return scramble_value; 
} 

int random_num (void) {
    int random_gen = 100 + esp_random() % 800;
    return random_gen;
}
//should take a semaphore, that step 2 of the puzzle wants, but wont be released until the lights are synced
//sync the pots (complete)
void P_STEP1 (void *pvParameters) {
    int leds[3] = {LED3, LED2, LED1};
    int cap_pot1, cap_pot2, cap_pot3;
    int *pots[3] = {&cap_pot1, &cap_pot2, &cap_pot3};

    int64_t last_ms[3];
    bool LEDon[3] = {false,false,false};
    int32_t interval[3]; 
    bool locked[3] = {false, false, false}; //this checks if all three LEDs are synced up 
    //tempo 
    int target = scramble_tempo();
    int64_t temp_last_ms;
    bool tempon = false;
    //start times for each LED
    int64_t start_time = esp_timer_get_time() / 1000;
    for (int i = 0; i<3; i++) {
    last_ms[i] = start_time; 
    }
    temp_last_ms = start_time;

    while(1) {

    adc_oneshot_read(puzzletask1, ADCPIN1, &cap_pot1);
    adc_oneshot_read(puzzletask1, ADCPIN2, &cap_pot2);
    adc_oneshot_read(puzzletask1, ADCPIN3, &cap_pot3); 
    // normalize = adc/ADC_MAX, span = slow_blink - fast_blink
    int64_t current_time = esp_timer_get_time() / 1000; //64 digit current time in microseconds / 1000 = current time in ms

    //generate intervals 
    for (int i = 0; i<(sizeof(leds)/sizeof(leds[0])); i++) {
    interval[i] = slow_blink - ((int64_t)*pots[i]) * (slow_blink - fast_blink)/ADC_MAX; 
    //if within threshold - mirror tempo 

    }

    //need to check if intervals are within the threshhold since we measure 50 - 1000ms using 20ms threshhold
    for (int i = 0 ; i<(sizeof(leds)/sizeof(leds[0])); i++) {
    if (locked[i] != true && (abs(interval[i] - target) < threshold)) {
        locked[i] = true;
    }
    }

    //tempo interval and blink
    if (current_time - temp_last_ms >= target) {
        temp_last_ms += target;
        tempon = !tempon;
        gpio_set_level(TEMPOLED, tempon);
    }
//TEST POTS
 /*   if (current_time - temp_last_ms >= 200) {
        printf("%d, %d, %d\n", locked[0], locked[1], locked[2]);
    }
 */  
    //toggle led blink
    for (int j = 0; j < (sizeof(leds)/sizeof(leds[0])); j++) {
    //if within threshold -> lock on to the tempo
    if (locked[j]) {
        //assigns blink rate to tempo blink rate
        if ((abs(interval[j] - target) > release_threshold )) {
        locked[j] = false;
        }
        else { 
        last_ms[j] = temp_last_ms; 
        LEDon[j] = tempon;
        gpio_set_level(leds[j], tempon);
        }
    }
    //if unlocked -> use pot blink rate 
    else if ((current_time - last_ms[j] >= interval[j])) {
        last_ms[j] += interval[j];
        LEDon[j] = !LEDon[j]; //toggle bool for LED 
        gpio_set_level(leds[j], LEDon[j]);
    }

    }


    if(xSemaphoreTake(Step1Sem, 0) == pdTRUE) {
        if ((locked[0] == true && locked[1] == true && locked[2] == true))  {
            synced = true;
            }

        else {
            synced = false; 
             }

        }
    if (synced) {
        xSemaphoreGive(Step2Sem);
        vTaskDelete(NULL);
    }   
    vTaskDelay(1);
    }
    
}
//unlock the website (complete)
void P_STEP2 (void *pvParameters) {
    int password = random_num();
    int CODE1 = password/100;
    int CODE2 = (password%100 - password%10)/10;
    int CODE3 = password%10;
    
    //need to make a random number generator after 10 seconds
    if (xSemaphoreTake(Step2Sem,portMAX_DELAY) == pdTRUE) {
        for(int i = 0; i < (sizeof(all_leds)/ sizeof(all_leds[0])); i++) {
            gpio_set_level(all_leds[i], 0);
    }
    g_password = password;
    printf("%d, %d, %d, %d\n",password,CODE1,CODE2,CODE3);
    
    for (int i = 0; i < 3; i++) {
        vTaskDelay(1000/portTICK_PERIOD_MS);
        if(i == 0 ) {
            for (int j = 0; j < CODE1; j++) {
             vTaskDelay(500/portTICK_PERIOD_MS);
             gpio_set_level(LED1,1);
             vTaskDelay(500/portTICK_PERIOD_MS);
             gpio_set_level(LED1, 0);   
            }
        }//first 3
        if(i == 1) {
             for (int j = 0; j < CODE2; j++) {
             vTaskDelay(500/portTICK_PERIOD_MS);
             gpio_set_level(LED2,1);
             vTaskDelay(500/portTICK_PERIOD_MS);
             gpio_set_level(LED2, 0);   
            }
        } //second 3
        if(i == 2) {
             for (int j = 0; j < CODE3; j++) {
             vTaskDelay(500/portTICK_PERIOD_MS);
             gpio_set_level(LED3,1);
             vTaskDelay(500/portTICK_PERIOD_MS);
             gpio_set_level(LED3, 0);   
            }
        }//last 3
    }

    //

    vTaskDelay(10);    

    vTaskDelete(NULL);
}   

}
//trivia step (complete)
void P_STEP3(void *pvParameters) {
    if (xSemaphoreTake(Step3Sem, portMAX_DELAY) == pdTRUE) {
    printf("Made it to the last task\n");
    ledc_set_duty(LEDC_HIGH_SPEED_MODE, LEDC_CHANNEL_0, (uint32_t)S_UNLOCKED);
    ledc_update_duty(LEDC_HIGH_SPEED_MODE, 0);
        }
        vTaskDelete(NULL);    
    }
  
void app_main (void) 
{
   
    Step1Sem = xSemaphoreCreateBinary();
    Step2Sem = xSemaphoreCreateBinary();
    Step3Sem = xSemaphoreCreateBinary();
    periphinit();
    nvs_flash_init();
    wifi_init_softap();
    start_webserver();
    uart_init();
    int_setup();
  
    xTaskCreate(&P_STEP1, "Puzzle Step 1", 4096, NULL, 5, NULL);
    xTaskCreate(&P_STEP2, "Puzzle Step 2", 4096, NULL, 5, NULL);
    xTaskCreate(&P_STEP3, "Puzzle Step 3", 4096, NULL, 5, NULL);

    /**TEST ADC
    int cap_pot1, cap_pot2, cap_pot3;
    while (1) {
    adc_oneshot_read(puzzletask1, ADCPIN1, &cap_pot1);

    printf("%d\n", cap_pot1);
    printf("%d\n", cap_pot2);
    printf("%d\n", cap_pot3);
    vTaskDelay(pdMS_TO_TICKS(100));
    } **/

}