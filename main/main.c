#include <stdio.h>
#include <stdbool.h>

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
//LEDS BLINK FROM 50ms to 1000ms
static volatile TickType_t lastTime1 = 0;  //debounce protection
static int all_leds[] = {LED1,LED2,LED3,TEMPOLED};
volatile int g_password = 0;
//global flags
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
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>Home Page</title><style>"
"*{margin:0;padding:0;box-sizing:border-box}"
"body{background:#D4DCE2}"
".header{width:100%;padding:10px 0;background:#04254D;text-align:center}"
".header h1{color:#fff;font-size:28px}"
".btn{margin-top:.5%;background:#d041fb;width:48%;border:none;color:#fff;padding:25px 0;font-size:16px}"
"#numBox{width:100%;font-size:32px;text-align:center}"
"</style></head><body>"
"<div class='header'><h1 id='title'>Unlock the Puzzle Box</h1></div>"
"<input type='text' id='numBox' maxlength='3' readonly>"
"<div id='keypad'></div>"
"<script>"
"var MAX_DIGITS=3,b=document.getElementById('numBox'),k=document.getElementById('keypad');"
"function mk(v,f){var e=document.createElement('input');e.type='button';e.className='btn';e.value=v;e.onclick=f;k.appendChild(e)}"
"for(let i=0;i<10;i++)mk(i,()=>addDigit(i));"
"mk('Clear',clearbox);"
"mk('Send',sendRequest);"
"function addDigit(d){if(b.value.length<MAX_DIGITS)b.value+=d}"
"function clearbox(){b.value=''}"
"function sendRequest(){"
"if(b.value==='')return;"
"fetch('/send?value='+b.value)"
".then(r=>r.text())"
".then(res=>{"
"if(res==='correct'){document.getElementById('title').innerText='Answer 4 Trivia Questions'}"
"clearbox()"
"});"
"}"
"</script></body></html>";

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
        xSemaphoreGive(Step3Sem); //wake up task 3 when code == g_password
    }
}
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req,reply);
}

static void start_webserver(void) {
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t server = NULL; 
    if (httpd_start(&server, &config) == ESP_OK) {
        httpd_uri_t index_uri = { .uri = "/", .method = HTTP_GET, .handler = index_handler };
        httpd_uri_t send_uri = { .uri = "/send", .method = HTTP_GET, .handler = send_handler };

        httpd_register_uri_handler(server, &index_uri); 
        httpd_register_uri_handler(server, &send_uri);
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
    ledc_channel_config_t servo_conf = {.gpio_num = SERVOPIN, .speed_mode = LEDC_HIGH_SPEED_MODE, .channel = 0, .duty = 3277*(.6), .hpoint = 0 }; 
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

void P_STEP3(void *pvParameters) {
    if (xSemaphoreTake(Step3Sem, portMAX_DELAY) == pdTRUE) {
        vTaskDelete(NULL);    
    }
  
}


void app_main (void) 
{

    Step1Sem = xSemaphoreCreateBinary();
    Step2Sem = xSemaphoreCreateBinary();
    Step3Sem = xSemaphoreCreateBinary();
    nvs_flash_init();
    wifi_init_softap();
    start_webserver();

    int_setup();
    periphinit();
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