// UART_PRINT.h
// Kathy Guo
// 11/29/2026
//
// printf over USART2 so a laptop can read the data (task 2A).
// USART2 (PA2 TX, PA15 RX) goes through the ST-LINK, so it shows up as a
// serial port on the same USB cable. 115200 baud, 8N1.
// main.c sends printf here when PRINT_TO_UART is 1 (SEGGER's debug terminal
// is too slow for 100 lines/s).

#ifndef UART_PRINT_H
#define UART_PRINT_H

#define UART_PRINT_BAUD 115200

void initUARTPrint(void);
int  uartPrintf(const char *fmt, ...);
int  uartPutchar(int c);

#endif
