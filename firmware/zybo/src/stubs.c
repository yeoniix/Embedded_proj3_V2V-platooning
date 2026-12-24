/* stubs.c - placeholders for modules not here yet.
   They are weak, so they are ignored automatically when the real files are added. */
#include "zybo_common.h"
TaskHandle_t hSupervisor __attribute__((weak));
__attribute__((weak)) void supervisor_init(void) {}
__attribute__((weak)) void uno_link_init(void) {}
__attribute__((weak)) void display_init(void) {}
__attribute__((weak)) void radio_init(void) {}
__attribute__((weak)) void supervisor_on_leader(const LeaderP *l) { (void)l; }
__attribute__((weak)) void supervisor_on_ebrake(uint8_t s) { (void)s; }
__attribute__((weak)) void panel_test_init(void) {}   /* used if panel_test.c is deleted */
#include "event_groups.h"
EventGroupHandle_t xSysEvents __attribute__((weak));                 /* supervisor.c (C) */
__attribute__((weak)) void radio_beacon_now(void) {}                  /* zybo_radio.c (C) */
__attribute__((weak)) void uno_send_cmd(uint8_t t, uint8_t a) { (void)t; (void)a; } /* uno_link.c */
__attribute__((weak)) void radio_request(const TxItem *it, int urgent) { (void)it; (void)urgent; } /* zybo_radio.c */
__attribute__((weak)) void bridge_init(void) {}                                     /* bridge.c */
__attribute__((weak)) void bridge_reset(void) {}                                    /* bridge.c */
__attribute__((weak)) void bridge_on_uno_status(const StopLineP *sl) { (void)sl; }  /* bridge.c */
