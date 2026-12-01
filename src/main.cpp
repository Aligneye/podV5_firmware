#include <Arduino.h>
#include <RTTStream.h>
#include "nrf.h"
#include "config.h"
#include "storage.h"
#include "button.h"
#include "therapy.h"
#include "training.h"
#include "calibration.h"
#include "bluetooth.h"
#include "device_time.h"
#include "motor.h"
#include "sleep.h"
#include "session_stats.h"
#include "session_log.h"
#include "rtt_debugger.h"
#include "watchdog.h"


RTTStream rtt;

static void printResetReason() {
    uint32_t reason = NRF_POWER->RESETREAS;
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"t\":\"BOOT\",\"reset_reason\":\"0x%08lX\"}", (unsigned long)reason);
    logPacket("EVT", buf);
    if (reason == 0) {
        logEvent("BOOT", "reset_flags=none");
    } else {
        logEvent("BOOT", "reset_flags=present");
    }
    NRF_POWER->RESETREAS = reason; // clear latched flags
}

void setup() {
    // Must run before RESETREAS is cleared by printResetReason().
    rtt.printf("[BOOT] RESETREAS=0x%08lX\n", (unsigned long)NRF_POWER->RESETREAS);
    const bool powerCuePlayed = powerOnGate();
    logEvent("BOOT", "aligneye_firmware_v4");
    printResetReason();
    storageSetup();
    initSessionStats();
    buttonSetup();
    therapySetup();
    trainingSetup();
    calibrationSetup();
    bluetoothSetup();
    initDeviceTime();
    sleepTimerSetup();
    watchdogStart();
    // "I'm on" cue: 3 fast beeps (same pattern as power-off). A hold-to-wake
    // already played it in powerOnGate() the moment the hold registered;
    // other boots (flash, reset, OTA) play it here.
    if (!powerCuePlayed) {
        motorBeepPattern(kPowerCueBeeps, kPowerCueOnMs, kPowerCueOffMs);
    }
}

void loop() {
    watchdogFeed();
    buttonLoop();
    motorUpdate();
    bluetoothLoop();
    calibrationLoop();
    storageLoop();
    session_log_loop();
    sessionStatsBackgroundLoop();
    sleepTimerLoop();
    rttDebuggerLoop();
    // Clock persistence must run in every mode, including Idle.
    maintainDeviceTime();
    if (currentMode == MODE_IDLE) {
        // Idle owns no base motor duty (calibration and status cues use the
        // separate calm-haptic layer). Enforce it so no stray base duty from a
        // mode that just ended can keep the motor running.
        motorSetDuty(0);
    }
    if (currentMode == MODE_IDLE || (millis() - lastModeChangeMs < lastModeChangeDelayMs)) {
        return;
    }
    therapyLoop();
    // Training first: posture motor is authoritative unless calibration idle-handler
    // applies short success/fail buzz afterward (see calibration.cpp).
    trainingLoop();
    updateSessionStats();
    maintainSessionStats();
}
