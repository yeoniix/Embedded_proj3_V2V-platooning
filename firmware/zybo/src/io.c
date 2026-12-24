/* io.c - A team: board buttons/switches, LEDs, DBG pins */
#include "xparameters.h"
#include "xgpio.h"
#include "zybo_common.h"

XGpio gpioPanel, gpioOut;          /* C team supervisor.c uses these via extern */
static volatile u32 ledBits, dbgBits;

/* Classic Vitis (<=2023.1) uses DEVICE_ID, new Vitis (SDT, 2023.2+) uses BASEADDR */
#ifdef XPAR_GPIO_PANEL_DEVICE_ID
  #define GPIO_PANEL_ID XPAR_GPIO_PANEL_DEVICE_ID
  #define GPIO_OUT_ID   XPAR_GPIO_OUT_DEVICE_ID
#else
  #define GPIO_PANEL_ID XPAR_GPIO_PANEL_BASEADDR
  #define GPIO_OUT_ID   XPAR_GPIO_OUT_BASEADDR
#endif

void io_init(void) {
    XGpio_Initialize(&gpioPanel, GPIO_PANEL_ID);
    XGpio_SetDataDirection(&gpioPanel, 1, 0xF);  /* ch1 buttons */
    XGpio_SetDataDirection(&gpioPanel, 2, 0xF);  /* ch2 switches */
    XGpio_Initialize(&gpioOut, GPIO_OUT_ID);
    XGpio_SetDataDirection(&gpioOut, 1, 0x0);    /* ch1 LED */
    XGpio_SetDataDirection(&gpioOut, 2, 0x0);    /* ch2 DBG */
    XGpio_DiscreteWrite(&gpioOut, 1, 0);
    XGpio_DiscreteWrite(&gpioOut, 2, 0);
}

void led_set(int i, int v) {
    if (v) ledBits |= (1u << i); else ledBits &= ~(1u << i);
    XGpio_DiscreteWrite(&gpioOut, 1, ledBits);
}

void dbg_set(int pin, int v) {
    if (v) dbgBits |= (1u << pin); else dbgBits &= ~(1u << pin);
    XGpio_DiscreteWrite(&gpioOut, 2, dbgBits);
}
