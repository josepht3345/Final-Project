#include <stdio.h>
#include "driver/uart_vfs.h"
#include "driver/uart.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"

//this side decrypts using a private key to decrypt the incoming message
//if the message sent == the code
//send back "correct"

static const int RX_BUF_SIZE = 128;

#define TX_PIN 17
#define RX_PIN 16
#define UART_NUM UART_NUM_2 //using RX2 TX2

 static const int Q4_ANSWER = 911;
 volatile bool g_q4_solved = false; //true when correct


void init (void) {
    const uart_config_t uart_config = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
   
    uart_param_config(UART_NUM, &uart_config);
    uart_set_pin(UART_NUM, TX_PIN, RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    uart_driver_install(UART_NUM, RX_BUF_SIZE * 2, 0,0,NULL,0);
}


static void rx_task (void *arg) {
    char line[16];
    int pos = 0; //next free slot
    uint8_t incoming; //incoming byte

    while(1) {
        if (uart_read_bytes(UART_NUM, &incoming, 1, pdMS_TO_TICKS(200)) == 1) {
            if (incoming == '\r') continue; //ignore
            
            if (incoming == '\n') {
                line[pos] = '\0'; //null terminator here finish off string
                pos = 0; //reset; 
            
            if (atoi(line) == Q4_ANSWER) {
                const char yes = 'Y';
                uart_write_bytes(UART_NUM, &yes, 1);
            }
        }
        else if (pos < (int)sizeof(line)-1) {
            line[pos++] = (char)incoming;
        }
        else {
            pos = 0; //start over
            }
        }
    }
}

void app_main(void)
{

init();
xTaskCreate(rx_task, "uart_rx_task", 1024*2, NULL, configMAX_PRIORITIES-1, NULL);
}