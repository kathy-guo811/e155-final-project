// UART_PRINT.c
// Kathy Guo
// 11/29/2026
//
// printf over USART2 (task 2A). See UART_PRINT.h.
//
// Budget: one "P,red,ir" line is ~16 characters = 1.4 ms at 115200 baud, so
// even with the GSR line it fits easily in the 10 ms loop.

#include <stdarg.h>
#include <stdio.h>
#include "UART_PRINT.h"
#include "STM32L432KC_USART.h"

static USART_TypeDef *uart = 0;

void initUARTPrint(void) {
    uart = initUSART(USART2_ID, UART_PRINT_BAUD);
}

int uartPutchar(int c) {
    if (!uart) return c;              // not initialized yet: drop it
    if (c == '\n') sendChar(uart, '\r');   // so serial terminals start a new line
    sendChar(uart, (char) c);
    return c;
}

int uartPrintf(const char *fmt, ...) {
    char buf[128];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (n > (int) sizeof(buf) - 1) n = sizeof(buf) - 1;   // long line: cut off
    for (int i = 0; i < n; i++) uartPutchar(buf[i]);
    return n;
}
