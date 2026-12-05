#pragma once

// ============================================================
//  AlignEye Firmware V4 — Board Pin Configuration
//  Custom nRF52832 PCB
// ============================================================

// ── Button ────────────────────────────────────────────────
#define PIN_BUTTON      11   // P0.11 → Arduino 11

// ── RGB LED ───────────────────────────────────────────────
#define PIN_LED_RED     13   // P0.13 → Arduino 13
#define PIN_LED_GREEN   14   // P0.14 → Arduino 14
#define PIN_LED_BLUE    15   // P0.15 → Arduino 15s

// ── Motor ─────────────────────────────────────────────────
#define PIN_MOTOR       17   // P0.17 → Arduino 17

// ── I2C — LIS3DH Accelerometer ────────────────────────────
#define PIN_I2C_SDA     26   // SDA → P0.26
#define PIN_I2C_SCL     27   // SCL → P0.27

// ── Reset ─────────────────────────────────────────────────
// P0.21 → hardware reset, not used in firmware

// ── Battery ADC ───────────────────────────────────────────
#define PIN_BATTERY_ADC A0   // BATPER → P0.02/AIN0

// ── Button timing (ms) ────────────────────────────────────
#define DEBOUNCE_MS         30
#define DOUBLE_CLICK_GAP_MS 200
#define HOLD_MS             1000
#define MODE_SWITCH_DELAY_MS    100UL
#define SUBMODE_SWITCH_DELAY_MS 250UL

// Power on/off cue: fast beeps played at boot and just before System OFF.
static constexpr uint8_t  kPowerCueBeeps = 3;
static constexpr uint16_t kPowerCueOnMs  = 80;   // beep length
static constexpr uint16_t kPowerCueOffMs = 80;   // gap between beeps

// ── Vibration intensity (PWM 0-255) ───────────────────────
#define VIB_INTENSITY_LOW   160
#define VIB_INTENSITY_MID   200
#define VIB_INTENSITY_HIGH  230
#define VIB_INTENSITY_MAX   255

// ── Posture calibration (same defaults as ESP32 reference) ─────────────────
#define CALIB_THRESHOLD   2.0f
#define CALIB_MIN_SAMPLES 25

// ── Therapy durations (ms) ────────────────────────────────
#define THERAPY_DURATION_5_MIN   300000UL
#define THERAPY_DURATION_10_MIN  600000UL
#define THERAPY_DURATION_20_MIN  1200000UL
#define THERAPY_DURATION_30_MIN  1800000UL
#define THERAPY_PATTERN_MS       60000UL   // each pattern runs 1 min (10/20/30 min = 10/20/30 patterns)
#define LEGACY_THERAPY_PATTERN_MS 120000UL  // v1.4 sessions used 2 min patterns (legacy log migration)

// ── Bluetooth (App compatibility) ──────────────────────────
#define BLE_SERVICE_UUID        "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
#define BLE_CHARACTERISTIC_UUID "beb5483e-36e1-4688-b7f5-ea07361b26a8"
#define BLE_DEVICE_NAME         "align pod"

// Manufacturer Specific Data begins with a Bluetooth SIG company identifier.
// 0xFFFF is suitable for development; replace it with Aligneye's assigned
// identifier before production if one is available.
#ifndef BLE_COMPANY_IDENTIFIER
#define BLE_COMPANY_IDENTIFIER 0xFFFFu
#endif

// Connection-setup compatibility test profile.
// Keep optional local DLE/PHY procedures out of the initial connection.
// The phone may still initiate either procedure, which the SoftDevice handles.
#ifndef BLE_REQUEST_DATA_LENGTH_ON_CONNECT
#define BLE_REQUEST_DATA_LENGTH_ON_CONNECT 0
#endif
#ifndef BLE_REQUEST_PHY_ON_CONNECT
#define BLE_REQUEST_PHY_ON_CONNECT         0
#endif
#ifndef BLE_PREFERRED_SUPERVISION_TIMEOUT_MS
#define BLE_PREFERRED_SUPERVISION_TIMEOUT_MS 5000UL
#endif
#ifndef BLE_CONNECTION_HAPTIC_ENABLED
#define BLE_CONNECTION_HAPTIC_ENABLED      1
#endif

// Pairing is deliberately time-bounded.  Outside this window an unowned pod
// stays non-connectable, and an owned pod accepts only its stored BLE owner.
#ifndef BLE_PAIRING_WINDOW_MS
#define BLE_PAIRING_WINDOW_MS               300000UL  // 5 min
#endif
#ifndef BLE_SECURITY_TIMEOUT_MS
#define BLE_SECURITY_TIMEOUT_MS             10000UL
#endif
#ifndef BLE_OWNER_CLAIM_TIMEOUT_MS
#define BLE_OWNER_CLAIM_TIMEOUT_MS          5000UL
#endif

// ── Session sync over BLE ──────────────────────────────────
// Sessions per FETCH_SESSIONS transfer window. The app repeats FETCH until
// SESS_HDR reports n=0, so this only bounds RAM (window copies) per round.
#define SYNC_MAX_WINDOW          40
// Refuse to stream below this ATT MTU: sync packets are sized to fit a
// single notification so a failed notify() can be retried atomically.
// 140 = smallest 4-pair S_EV chunk (~137 B payload) + 3 B ATT header.
#define SYNC_MIN_MTU             140
#define SYNC_ACK_TIMEOUT_MS      10000UL
// Connection interval requests in 1.25 ms units (phone may decline).
#define SYNC_FAST_CONN_INTERVAL  12   // 15 ms while a transfer is active
#define SYNC_IDLE_CONN_INTERVAL  24   // 30 ms restored after the transfer

// ── RTT logging ─────────────────────────────────────────────────────────────
#ifndef ALIGN_RTT_JSON_LOG
#define ALIGN_RTT_JSON_LOG       0
#endif

#ifndef ALIGN_RTT_BLE_RX_LOG
#define ALIGN_RTT_BLE_RX_LOG     0
#endif

#ifndef ALIGN_RTT_STATUS_LOG
#define ALIGN_RTT_STATUS_LOG     0
#endif

#ifndef ALIGN_RTT_STATUS_INTERVAL_MS
#define ALIGN_RTT_STATUS_INTERVAL_MS 1000UL
#endif

#ifndef ALIGN_RTT_SENSOR_LOG
#define ALIGN_RTT_SENSOR_LOG     0
#endif

#ifndef ALIGN_RTT_CALIB_VERBOSE
#define ALIGN_RTT_CALIB_VERBOSE  0
#endif

#ifndef ALIGN_RTT_THERAPY_VERBOSE
#define ALIGN_RTT_THERAPY_VERBOSE 0
#endif

#ifndef ALIGN_RTT_SESSION_VERBOSE
#define ALIGN_RTT_SESSION_VERBOSE 0
#endif

#ifndef ALIGN_RTT_SYNC_LOG
#define ALIGN_RTT_SYNC_LOG 0
#endif

// ── Therapy patterns ──────────────────────────────────────
// Five rhythmically distinct, evidence-informed patterns (rationale and
// sources: docs/therapy_patterns.md). IDs are what the app receives (`seq`,
// `pid`) and what session records store. They start at 16 so they never
// collide with the retired v1.4 pattern IDs 0-13 in old session history.
// Never renumber or reuse an ID; add new patterns at the end.
enum TherapyPattern {
    PATTERN_ID_BASE        = 16,
    PATTERN_BREATH_PACER   = 16,  // 10 s swell: paced breathing at 6 breaths/min
    PATTERN_CALM_HEARTBEAT = 17,  // lub-dub, slowing 66 -> 54 beats/min
    PATTERN_RELIEF_PULSE   = 18,  // strong 3 s bursts, 1 s rest
    PATTERN_RHYTHMIC_TAP   = 19,  // 8 quick taps, 2 s rest
    PATTERN_RISING_PULSE   = 20,  // 5 pulses getting stronger, 2 s rest
    PATTERN_ID_END
};
static constexpr int PATTERN_COUNT = PATTERN_ID_END - PATTERN_ID_BASE;
