// UART_PRINT.h
// Kathy Guo
// 11/29/2026
//
// printf over USART2 so a laptop can read the data (task 2A).
// main.c sends printf here when PRINT_TO_UART is 1 

#ifndef UART_PRINT_H
#define UART_PRINT_H

#define UART_PRINT_BAUD 115200

void initUARTPrint(void);
int  uartPrintf(const char *fmt, ...);
int  uartPutchar(int c);

#endif
