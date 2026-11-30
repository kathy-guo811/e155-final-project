// UART_PRINT.h
// Kathy Guo
// 11/29/2026
//
// printf over USART2 so a laptop can read the data stream (task 2A).
//
// On the Nucleo-L432KC, USART2 (PA2 TX, PA15 RX) is wired to the ST-LINK,
// so the data shows up on the same USB cable as a virtual COM port:
//   macOS /dev/tty.usbmodem*, Linux /dev/ttyACM*, Windows COMx
// Settings: 115200 baud, 8N1.
//
// Plain printf in SEGGER Embedded Studio goes to the debug terminal, which is
// too slow for 100 lines/s and can't be read by a Python script. main.c maps
// printf/putchar to the functions below when PRINT_TO_UART is 1.

#ifndef UART_PRINT_H
#define UART_PRINT_H

#define UART_PRINT_BAUD 115200

void initUARTPrint(void);
int  uartPrintf(const char *fmt, ...);
int  uartPutchar(int c);

#endif
