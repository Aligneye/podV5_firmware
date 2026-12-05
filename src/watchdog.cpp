#include "watchdog.h"
#include "nrf.h"

// Generous enough for the slowest legitimate main-loop stall (a LittleFS
// compaction while a BLE link competes for flash time takes a few seconds).
static constexpr uint32_t kWatchdogTimeoutSec = 8u;

void watchdogStart() {
    if (NRF_WDT->RUNSTATUS & WDT_RUNSTATUS_RUNSTATUS_Msk) {
        // Already running (survives soft reset). CONFIG/CRV are locked while
        // running, so just feed it.
        watchdogFeed();
        return;
    }
    // Keep counting while the CPU sleeps: a hang that leaves loop() blocked
    // on a semaphore puts the CPU to sleep, and must still trigger a reset.
    NRF_WDT->CONFIG = (WDT_CONFIG_HALT_Pause << WDT_CONFIG_HALT_Pos) |
                      (WDT_CONFIG_SLEEP_Run << WDT_CONFIG_SLEEP_Pos);
    NRF_WDT->CRV = kWatchdogTimeoutSec * 32768u;  // 32.768 kHz LFCLK ticks
    NRF_WDT->RREN = WDT_RREN_RR0_Msk;
    NRF_WDT->TASKS_START = 1;
}

void watchdogFeed() {
    NRF_WDT->RR[0] = WDT_RR_RR_Reload;
}
