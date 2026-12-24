/* bridge.c - stop-line control (12/11). Zybo decides which car must stop at the stop line.
 *
 *  Uno D4 stop-line IR --(MSG_STOPLINE, wired)--> UnoRx --queue--> BridgeTask
 *  BridgeTask --(MSG_CAR_CMD via radio_request)--> ESP32 --ESP-NOW--> car ESP32 --> STM32
 *
 *  Arrival n (n-th car since reset) = car ID n (cars run 1,2,3 and never overtake).
 *  Admission rule (bridge capacity 2):
 *      allow = zone_on && run && uno_alive && signal == GREEN
 *              && cars_on_bridge + permits_not_yet_entered < BR_CAPACITY
 *  - allowed  -> the car passes, a "permit" is kept until the Uno reports a bridge entry
 *  - refused  -> STOP to that car only; it waits in a FIFO; when allow becomes true the
 *                head gets RESUME and a permit
 *  Reliability:
 *  - Uno reports are state-based (counters), so a lost frame is healed by the next one (200 ms)
 *  - STOP/RESUME are sent 3x with the same seq, then refreshed every 500 ms while they matter
 *  - each hold has a token; the car ignores a STOP whose token it already resumed
 *  - RESUME is never queued "urgent", so it can never overtake an older STOP for the same car
 *  - Uno lost: no new permits, held cars stay held (fail safe)
 */
#include <string.h>
#include "xil_printf.h"
#include "zybo_common.h"

void uno_send_cmd(uint8_t type, uint8_t arg);   /* uno_link.c */

#define BR_CAPACITY         2
#define BR_MAX_CAR          3
#define PERMIT_TIMEOUT_MS   5000   /* permit not used (no bridge entry) for this long -> expire */
#define REFRESH_MS          500    /* resend STOP / RESUME while they matter */
#define RESET_ACK_MS        1000   /* Uno must show a new epoch within this time after reset */
#define CMD_REPEAT          3

enum { BEV_STATUS = 1, BEV_RESET = 2 };
typedef struct { uint8_t kind; StopLineP sl; } BrEvt;

typedef struct { uint8_t car, token, resumed; TickType_t t; } Permit;

static QueueHandle_t xBrQ;
static TaskHandle_t hBridge;

/* ---- state, owned by BridgeTask only ---- */
static uint8_t synced, waitEpoch, oldEpoch, epoch;
static uint8_t lastArrivals, lastEntries, lastFlags, carAtLine;
static uint8_t held[BR_MAX_CAR], heldTok[BR_MAX_CAR + 1], nHeld;
static Permit perm[BR_MAX_CAR]; static uint8_t nPerm;
static uint8_t tokNext = 1;
static TickType_t resetSentAt, lastRefresh;

typedef struct { uint8_t run, zone, uno, sig, cars; } View;
static View view(void) {
    View v;
    xSemaphoreTake(xStateMutex, portMAX_DELAY);
    v.run = g_state.run; v.zone = g_state.zone_on; v.uno = g_state.uno_alive;
    v.sig = g_state.signal; v.cars = g_state.cars_on_bridge;
    xSemaphoreGive(xStateMutex);
    return v;
}
static int allow(const View *v) {
    return v->zone && v->run && v->uno && v->sig == SIG_GREEN &&
           (int)v->cars + nPerm < BR_CAPACITY;
}
static uint8_t new_token(void) { uint8_t t = tokNext++; if (tokNext == 0) tokNext = 1; return t; }

static void send_cmd(uint8_t car, uint8_t cmd, uint8_t token, uint8_t repeat, int urgent) {
    TxItem it = { MSG_CAR_CMD, sizeof(CarCmdP), repeat, { 0 } };
    CarCmdP c = { car, cmd, token };
    memcpy(it.p, &c, sizeof c);
    radio_request(&it, urgent);
}

static void add_permit(uint8_t car, uint8_t token, uint8_t resumed) {
    if (nPerm >= BR_MAX_CAR) { xil_printf("[bridge] permit table full\r\n"); return; }
    perm[nPerm].car = car; perm[nPerm].token = token; perm[nPerm].resumed = resumed;
    perm[nPerm].t = xTaskGetTickCount();
    nPerm++;
}
static void drop_permit(uint8_t i) {
    for (uint8_t k = i; k + 1 < nPerm; k++) perm[k] = perm[k + 1];
    nPerm--;
}

static void hold_car(uint8_t car) {
    for (uint8_t i = 0; i < nHeld; i++) if (held[i] == car) return;   /* already held */
    uint8_t tok = new_token();
    held[nHeld++] = car; heldTok[car] = tok;
    send_cmd(car, CC_STOP, tok, CMD_REPEAT, 1);                      /* STOP may jump the queue */
    xil_printf("[bridge] car %d HOLD (STOP token %d)\r\n", car, tok);
}

static void on_arrival(uint8_t car, const View *v) {
    if (!v->zone || !v->run) { xil_printf("[bridge] car %d at stop line (bridge scene off: no control)\r\n", car); return; }
    if (nHeld == 0 && allow(v)) {          /* FIFO: never let a car pass ahead of a held one */
        add_permit(car, 0, 0);
        xil_printf("[bridge] car %d PASS (bridge %d + permits %d)\r\n", car, v->cars, nPerm);
    } else {
        hold_car(car);
    }
}

static void clear_all(const char *why) {
    send_cmd(CAR_ALL, CC_RESUME, 0, CMD_REPEAT, 0);
    nHeld = 0; nPerm = 0; carAtLine = 0;
    xil_printf("[bridge] reset (%s): all holds and permits cleared\r\n", why);
}

static void on_status(const StopLineP *sl, const View *v) {
    TickType_t now = xTaskGetTickCount();
    if (waitEpoch) {
        if (synced && sl->epoch == oldEpoch) {             /* Uno has not applied the reset yet */
            if (now - resetSentAt > pdMS_TO_TICKS(RESET_ACK_MS)) {
                xil_printf("[bridge] Uno did not reset, resending ZONE RESET\r\n");
                uno_send_cmd(MSG_ZONE_CMD, ZC_RESET);
                resetSentAt = now;
            }
            return;
        }
        waitEpoch = 0; synced = 1; epoch = sl->epoch;
        lastArrivals = 0; lastEntries = 0; lastFlags = 0;
    } else if (!synced) {                                  /* first report after Zybo boot: baseline */
        synced = 1; epoch = sl->epoch;
        lastArrivals = sl->arrivals; lastEntries = sl->entries; lastFlags = sl->flags;
        xil_printf("[bridge] synced with Uno (arrivals=%d entries=%d)\r\n", sl->arrivals, sl->entries);
        return;
    } else if (sl->epoch != epoch) {                       /* Uno rebooted or reset by itself */
        xil_printf("[bridge] WARNING Uno epoch changed unexpectedly, recounting\r\n");
        epoch = sl->epoch; lastArrivals = 0; lastEntries = 0; nPerm = 0;
    }

    /* 1) bridge entries consume permits (oldest first) */
    uint8_t d = (uint8_t)(sl->entries - lastEntries);
    lastEntries = sl->entries;
    while (d--) {
        if (nPerm) { xil_printf("[bridge] car %d entered the bridge\r\n", perm[0].car); drop_permit(0); }
        else if (v->zone && v->run) xil_printf("[bridge] WARNING entry without permit\r\n");
    }

    /* 2) new arrivals at the stop line, in order */
    if (sl->arrivals < lastArrivals) lastArrivals = sl->arrivals;     /* defensive */
    while (lastArrivals < sl->arrivals) {
        uint8_t k = ++lastArrivals;
        if (k > BR_MAX_CAR) { xil_printf("[bridge] WARNING arrival #%d: more than %d cars, ignored\r\n", k, BR_MAX_CAR); continue; }
        on_arrival(k, v);
    }
    carAtLine = sl->car;

    /* 3) anomaly flags (print on change only) */
    uint8_t nf = sl->flags & (SLF_OVERFLOW | SLF_ENTRY_MISSED | SLF_UNKNOWN);
    if (nf & ~lastFlags & SLF_ENTRY_MISSED) xil_printf("[bridge] WARNING entry sensor missed the previous car\r\n");
    if (nf & ~lastFlags & SLF_UNKNOWN)      xil_printf("[bridge] WARNING something was on the stop line at reset (not counted)\r\n");
    lastFlags = nf;
}

static void periodic(const View *v) {
    TickType_t now = xTaskGetTickCount();
    if (waitEpoch) return;

    /* bridge scene switched off: let everybody go */
    if (!v->zone && (nHeld || nPerm)) { clear_all("bridge scene off"); return; }

    /* grant the head of the queue when there is room */
    while (nHeld && allow(v)) {
        uint8_t car = held[0];
        for (uint8_t i = 0; i + 1 < nHeld; i++) held[i] = held[i + 1];
        nHeld--;
        add_permit(car, heldTok[car], 1);
        send_cmd(car, CC_RESUME, heldTok[car], CMD_REPEAT, 0);       /* never urgent */
        xil_printf("[bridge] car %d RESUME (token %d)\r\n", car, heldTok[car]);
    }

    /* permits that were never used */
    for (uint8_t i = 0; i < nPerm; ) {
        if (now - perm[i].t > pdMS_TO_TICKS(PERMIT_TIMEOUT_MS)) {
            uint8_t car = perm[i].car;
            drop_permit(i);
            if (carAtLine == car && v->zone && v->run) {
                xil_printf("[bridge] WARNING car %d still at the stop line after permit, holding again\r\n", car);
                hold_car(car);
            } else {
                xil_printf("[bridge] WARNING permit of car %d expired (entry not seen)\r\n", car);
            }
        } else i++;
    }

    /* refresh STOP / RESUME so a lost radio frame does not matter */
    if (now - lastRefresh >= pdMS_TO_TICKS(REFRESH_MS)) {
        lastRefresh = now;
        for (uint8_t i = 0; i < nHeld; i++) send_cmd(held[i], CC_STOP, heldTok[held[i]], 1, 0);
        for (uint8_t i = 0; i < nPerm; i++)
            if (perm[i].resumed) send_cmd(perm[i].car, CC_RESUME, perm[i].token, 1, 0);
    }
}

static void vBridgeTask(void *pv) {            /* priority 4 */
    (void)pv;
    BrEvt e;
    for (;;) {
        int got = (xQueueReceive(xBrQ, &e, pdMS_TO_TICKS(100)) == pdTRUE);
        View v = view();
        if (got && e.kind == BEV_RESET) {
            clear_all("zone reset");
            waitEpoch = 1; oldEpoch = epoch; resetSentAt = xTaskGetTickCount();
        } else if (got && e.kind == BEV_STATUS) {
            on_status(&e.sl, &v);
        }
        periodic(&v);
    }
}

/* ---- API ---- */
void bridge_on_uno_status(const StopLineP *sl) {      /* UnoRx task */
    BrEvt e; e.kind = BEV_STATUS; e.sl = *sl;
    if (xBrQ) xQueueSend(xBrQ, &e, 0);                /* full -> drop, next report heals it */
}
void bridge_reset(void) {                              /* Supervisor, when ZONE RESET is sent */
    BrEvt e; memset(&e, 0, sizeof e); e.kind = BEV_RESET;
    if (xBrQ) xQueueSendToFront(xBrQ, &e, pdMS_TO_TICKS(10));
}
void bridge_init(void) {
    xBrQ = xQueueCreate(8, sizeof(BrEvt));
    xTaskCreate(vBridgeTask, "bridge", 1024, NULL, 4, &hBridge);
}
