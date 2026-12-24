/* supervisor.c - control tower brain (C team). Based on the guide's supervisor.c.
   12/11: calls bridge_reset() whenever the bridge count is reset (START, BTN2).
   Changes for testing today:
   1) Panel buttons/switches are watched by a 10 ms polling task that sends EV_BTN to the
      Supervisor with a task notification (same as the guide's ISR would, no GIC setup).
   2) SUP_TEST = 1 adds fake inputs until the radio and the Uno wiring are ready:
        - SW3 up   -> pretend the leader car is alive (LEADER every 100 ms)
        - FAKE_UNO -> pretend the Uno is alive (only while the Uno is not wired)
      Set SUP_TEST to 0 for the real system. */
#include "xparameters.h"
#include "xgpio.h"
#include "xil_printf.h"
#include "zybo_common.h"      /* must come before event_groups.h */
#include "event_groups.h"

#define SUP_TEST 1
#define FAKE_UNO 0            /* set to 0 once the Uno is wired through the level shifter */

extern XGpio gpioPanel;                          /* io.c (A) */
void led_set(int i, int v);                      /* io.c (A) */
void uno_send_cmd(uint8_t type, uint8_t arg);    /* uno_link.c (C) */

TaskHandle_t hSupervisor;
EventGroupHandle_t xSysEvents;                   /* start condition: both bits (AND) */
#define EVB_UNO_OK    (1u << 0)
#define EVB_LEADER_OK (1u << 1)
static TimerHandle_t xLeaderWd;                  /* no LEADER for 0.5 s -> lost */
static void lock(void)   { xSemaphoreTake(xStateMutex, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(xStateMutex); }

/* ---------- panel watcher: only notifies, the Supervisor does the work ---------- */
static void vPanelWatch(void *pv) {              /* priority 4, 10 ms */
    (void)pv;
    u32 last = 0xFFFFFFFF;
    for (;;) {
        u32 now = (XGpio_DiscreteRead(&gpioPanel, 1) & 0xF) |
                  ((XGpio_DiscreteRead(&gpioPanel, 2) & 0xF) << 4);
        if (now != last) { last = now; xTaskNotify(hSupervisor, EV_BTN, eSetBits); }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
static void leaderWdCb(TimerHandle_t t) { (void)t; xTaskNotify(hSupervisor, EV_LEADER_LOST, eSetBits); }

/* ---------- called by RadioRx in zybo_radio.c ---------- */
void supervisor_on_leader(const LeaderP *l) {
    xTimerReset(xLeaderWd, 0);
    xEventGroupSetBits(xSysEvents, EVB_LEADER_OK);
    lock();
    uint8_t was = g_state.leader_alive;
    g_state.leader_alive = 1; g_state.leader_mode = l->mode; g_state.leader_pct = l->pwm_pct;
    unlock();
    led_set(2, 1);
    if (!was) xil_printf("leader alive\r\n");
}

void supervisor_on_ebrake(uint8_t src) {
    lock(); g_state.ebrake_count++; unlock();
    xil_printf("EBRAKE from src=%d\r\n", src);
}

/* g_state -> beacon flags, and send a beacon right away */
static void apply_flags(void) {
    uint8_t f = 0;
    lock();
    if (g_state.run)      f |= FLAG_RUN;
    if (g_state.v2v)      f |= FLAG_V2V;
    if (g_state.prio_inv) f |= FLAG_PRIO_INVERT;
    if (g_state.zone_on)  f |= FLAG_ZONE_ON;
    unlock();
    if (f != g_bc_flags) {
        g_bc_flags = f; radio_beacon_now();
        xil_printf("flags: RUN=%d V2V=%d PRIO_INV=%d ZONE=%d\r\n",
                   !!(f & FLAG_RUN), !!(f & FLAG_V2V), !!(f & FLAG_PRIO_INVERT), !!(f & FLAG_ZONE_ON));
    }
    led_set(0, f & FLAG_RUN);
    led_set(1, (f & FLAG_V2V) != 0);
}

static void start_or_stop(void) {
    lock(); uint8_t run = g_state.run; unlock();
    if (run) { run = 0; xil_printf("STOP\r\n"); }
    else {
        EventBits_t b = xEventGroupWaitBits(xSysEvents, EVB_UNO_OK | EVB_LEADER_OK,
                                            pdFALSE, pdTRUE, pdMS_TO_TICKS(1000)); /* AND, 1 s */
        if ((b & (EVB_UNO_OK | EVB_LEADER_OK)) == (EVB_UNO_OK | EVB_LEADER_OK)) {
            run = 1;
            uno_send_cmd(MSG_ZONE_CMD, ZC_RESET);     /* bridge count back to 0 each scene */
            bridge_reset();                            /* stop-line holds/permits back to 0 */
            xil_printf("START\r\n");
        } else {
            xil_printf("start refused: uno=%d leader=%d\r\n",
                       !!(b & EVB_UNO_OK), !!(b & EVB_LEADER_OK));
        }
    }
    lock(); g_state.run = run; unlock();
}

/* ---------- Supervisor (priority 6) ---------- */
static void vSupervisorTask(void *pv) {
    (void)pv;
    u32 prevBtn = 0, prevSw = 0xFF;
    for (;;) {
        uint32_t ev = 0;
        xTaskNotifyWait(0, 0xFFFFFFFF, &ev, portMAX_DELAY);

        if (ev & EV_BTN) {
            vTaskDelay(pdMS_TO_TICKS(20));                       /* debounce */
            u32 btn = XGpio_DiscreteRead(&gpioPanel, 1) & 0xF;
            u32 sw  = XGpio_DiscreteRead(&gpioPanel, 2) & 0xF;
            u32 pressed = btn & ~prevBtn;                        /* newly pressed only */
            prevBtn = btn;

            if (pressed & 0x1) start_or_stop();                  /* BTN0 start/stop */
            if (pressed & 0x2) {                                 /* BTN1 accident */
                TxItem it = { MSG_EBRAKE, 1, 3, { EB_PANEL } };
                radio_request(&it, 1);
                xil_printf("BTN1: EBRAKE x3 requested\r\n");
            }
            if (pressed & 0x4) { uno_send_cmd(MSG_ZONE_CMD, ZC_RESET); bridge_reset(); xil_printf("BTN2: bridge reset\r\n"); }
            if (pressed & 0x8) { uno_send_cmd(MSG_ALL_RED, 0);         xil_printf("BTN3: ALL_RED\r\n"); }

            if (sw != prevSw) {                                  /* switches = position */
                uint8_t zone = (sw >> 1) & 1, zoneChanged;
                lock();
                g_state.v2v      = (sw >> 0) & 1;                /* SW0 */
                g_state.prio_inv = (sw >> 2) & 1;                /* SW2 */
                zoneChanged = (zone != g_state.zone_on);
                g_state.zone_on  = zone;                         /* SW1 */
                unlock();
                if (zoneChanged) uno_send_cmd(MSG_ZONE_CMD, zone ? ZC_ON : ZC_OFF);   /* bridge.c releases holds itself when SW1 goes down */
                prevSw = sw;
            }
            apply_flags();
        }
        if (ev & EV_LEADER_LOST) {
            lock(); g_state.leader_alive = 0; unlock();
            xEventGroupClearBits(xSysEvents, EVB_LEADER_OK);
            led_set(2, 0);
            xil_printf("leader lost\r\n");
        }
        if (ev & EV_UNO_LOST) {
            lock(); g_state.uno_alive = 0; unlock();
            xEventGroupClearBits(xSysEvents, EVB_UNO_OK);
            led_set(3, 0);
            xil_printf("uno lost\r\n");
        }
        if (ev & EV_SIGNAL) led_set(3, 1);
    }
}

#if SUP_TEST
/* fake leader (SW3 up) and fake Uno, every 100 ms */
static void vSupTest(void *pv) {
    (void)pv;
    LeaderP fake = { 45, M_COOP };
    for (;;) {
        if (XGpio_DiscreteRead(&gpioPanel, 2) & 0x8) supervisor_on_leader(&fake);
#if FAKE_UNO
        lock(); g_state.uno_alive = 1; unlock();
        xEventGroupSetBits(xSysEvents, EVB_UNO_OK);
        xTaskNotify(hSupervisor, EV_SIGNAL, eSetBits);           /* LD3 on */
#endif
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
#endif

void supervisor_init(void) {
    xSysEvents = xEventGroupCreate();
    xLeaderWd  = xTimerCreate("ldrWd", pdMS_TO_TICKS(500), pdFALSE, NULL, leaderWdCb);
    xTaskCreate(vSupervisorTask, "sup", 1024, NULL, 6, &hSupervisor);
    xTaskCreate(vPanelWatch, "panel", 512, NULL, 4, NULL);
#if SUP_TEST
    xTaskCreate(vSupTest, "suptest", 512, NULL, 2, NULL);
    xil_printf("supervisor TEST mode: SW3 up = fake leader%s\r\n", FAKE_UNO ? ", fake Uno ON" : "");
#endif
    xTaskNotify(hSupervisor, EV_BTN, eSetBits);                  /* read switch positions once */
}
