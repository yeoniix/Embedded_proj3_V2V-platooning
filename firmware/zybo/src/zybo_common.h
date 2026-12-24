#ifndef ZYBO_COMMON_H
#define ZYBO_COMMON_H
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "timers.h"
#include "proto.h"

typedef struct {
    uint8_t run, v2v, prio_inv, zone_on;   /* panel state */
    uint8_t signal, cars_on_bridge;        /* reported by Uno */
    uint8_t leader_alive, uno_alive;
    uint8_t leader_mode, leader_pct;
    uint16_t ebrake_count;
} SysState;

extern SysState g_state;                         /* protected by xStateMutex */
extern SemaphoreHandle_t xStateMutex, xI2cMutex;
extern volatile uint8_t g_bc_flags, g_bc_signal; /* beacon values (Supervisor/UnoRx only) */

/* C team: zybo_radio.c */
typedef struct { uint8_t type, len, repeat; uint8_t p[PROTO_MAX_PAYLOAD]; } TxItem;
void radio_init(void);
void radio_request(const TxItem *it, int urgent);  /* urgent=1 -> front of queue */
void radio_beacon_now(void);                       /* send beacon now on panel/signal change */

/* C team: supervisor.c - called by C team radio */
void supervisor_on_leader(const LeaderP *l);
void supervisor_on_ebrake(uint8_t src);
#define EV_BTN         (1u << 0)
#define EV_LEADER_LOST (1u << 1)
#define EV_UNO_LOST    (1u << 2)
#define EV_SIGNAL      (1u << 3)
extern TaskHandle_t hSupervisor;

/* init (called in order by InitTask in A team main.c) */
void io_init(void);            /* A: AXI GPIO, DBG pins */
void supervisor_init(void);    /* C */
void uno_link_init(void);      /* C */
void display_init(void);       /* C */
void dbg_set(int pin, int v);  /* A: DBG0/DBG1 for measurement */

/* bridge.c (12/11 stop-line control): Uno stop-line reports -> per-car STOP/RESUME */
void bridge_init(void);
void bridge_on_uno_status(const StopLineP *sl);   /* called by UnoRx (uno_link.c) */
void bridge_reset(void);                          /* called when ZONE_CMD RESET is sent */
#endif
