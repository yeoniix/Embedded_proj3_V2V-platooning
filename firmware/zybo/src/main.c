/* main.c - A team */
#include "xil_printf.h"
#include "zybo_common.h"
void panel_test_init(void);

SysState g_state;
SemaphoreHandle_t xStateMutex, xI2cMutex;
volatile uint8_t g_bc_flags = 0, g_bc_signal = SIG_GREEN;

static void vInitTask(void *pv) {      /* priority 7: create everything, then delete itself */
    (void)pv;
    xStateMutex = xSemaphoreCreateMutex();
    xI2cMutex   = xSemaphoreCreateMutex();
    io_init();           /* A */
    panel_test_init();   /* temporary panel test (panel_test.c) */
    supervisor_init();   /* C: before radio, because radio uses hSupervisor */
    radio_init();        /* C */
    uno_link_init();     /* C */
    bridge_init();       /* C: stop-line control (12/11) */
    display_init();      /* C */
    xil_printf("chaos highway zybo up\r\n");
    vTaskDelete(NULL);
}

int main(void) {
    xTaskCreate(vInitTask, "init", 1024, NULL, 7, NULL);
    vTaskStartScheduler();
    for (;;) {}
}
