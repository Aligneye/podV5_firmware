#include "storage.h"
#include "calibration.h"
#include "session_log.h"
#include "therapy.h"
#include "rtt_debugger.h"
#include <RTTStream.h>
#include <string.h>
#include <stddef.h>
#include <math.h>

extern RTTStream rtt;
// Real RTT stream for flash-write timing measurements; the `rtt` macro below
// silences all other non-BLE output in this file.
static RTTStream& s_rttTiming = rtt;
static AlignRttSilencer s_nonBleRtt;
#define rtt s_nonBleRtt

#if __has_include(<InternalFileSystem.h>)
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>
using namespace Adafruit_LittleFS_Namespace;
#define PROFILE_STORE_HAS_FS 1
#else
#define PROFILE_STORE_HAS_FS 0
#endif

// ── Flash layout ───────────────────────────────────────────────────────────
// nRF52832, 512 KB flash in 4 KB (0x1000) pages:
//   0x00000-0x25FFF  MBR + SoftDevice S132
//   0x26000-...      Application image
//   ...    -0x6CFFF  Free (DFU dual-bank staging area during OTA — do not use)
//   0x6D000-0x73FFF  Internal LittleFS, 28 KB (framework-fixed; all files)
//   0x74000-0x7EFFF  Bootloader
//   0x7F000-0x7FFFF  Firmware signature
//
// Historical note: firmware up to v1.2.0 used 0x73000 as a raw NVMC settings
// page — but that address is the LAST PAGE OF THE LITTLEFS REGION, so raw
// erases there could corrupt the live filesystem and trigger a full reformat
// (total data loss). All raw-page settings code has been removed; settings
// persist via the filesystem only. Never reserve addresses inside
// framework-owned regions.
static constexpr uint32_t SETTINGS_MAGIC     = 0x414C4733UL;  // "ALG3"
static constexpr uint16_t SETTINGS_VERSION   = 7u;

struct PersistedSettings {
    uint32_t magic;
    uint16_t version;
    uint8_t  trainingDelay;
    uint8_t  trainingAngleDeg;   // 0 = never set by user -> firmware default
    float     calY;
    float     calZ;
    uint8_t            profileCount;
    uint8_t            reserved2[3];
    uint32_t           nextProfileId;
    uint32_t           defaultProfileId;
    uint32_t           activeProfileId;  // 0 = system default (real ids start at 1)
    OrientationProfile profiles[8];
    // v7: training settings last chosen in the app (TRAINING_START).
    uint8_t            trainingPrefsValid;  // 1 = fields below are set
    uint8_t            trainingAlertStyle;  // TrainingAlertStyle (0..2)
    uint8_t            trainingIntensity;   // alert PWM 0-255 (0 = muted)
    uint8_t            reserved4;
    uint32_t           trainingDelayMs;     // delayed-alert time, 500..30000
    uint32_t           crc;
};

// Settings layout written by firmware with SETTINGS_VERSION 6: identical to
// v7 minus the training-preference block. Kept only for migration.
struct PersistedSettingsV6 {
    uint32_t magic;
    uint16_t version;
    uint8_t  trainingDelay;
    uint8_t  trainingAngleDeg;
    float     calY;
    float     calZ;
    uint8_t            profileCount;
    uint8_t            reserved2[3];
    uint32_t           nextProfileId;
    uint32_t           defaultProfileId;
    uint32_t           activeProfileId;
    OrientationProfile profiles[8];
    uint32_t           crc;
};
static_assert(offsetof(PersistedSettingsV6, crc) == offsetof(PersistedSettings, trainingPrefsValid),
              "v7 must extend the v6 layout in place");

// Settings layout written by firmware versions ≤5: no activeProfileId field —
// the active selection was persisted as index+1 in reserved2[0]. Kept only so
// loadFromFlash() can migrate existing devices without wiping their profiles.
struct PersistedSettingsV5 {
    uint32_t magic;
    uint16_t version;
    uint8_t  trainingDelay;
    uint8_t  reserved;
    float     calY;
    float     calZ;
    uint8_t            profileCount;
    uint8_t            reserved2[3];
    uint32_t           nextProfileId;
    uint32_t           defaultProfileId;
    OrientationProfile profiles[8];
    uint32_t           crc;
};

static PersistedSettings g_settings = {
    SETTINGS_MAGIC,
    SETTINGS_VERSION,
    (uint8_t)TRAIN_INSTANT,
    0u,
    6.75f,
    6.75f,
    0u,
    {0, 0, 0},
    1u,
    0u,
    0u,
    {},
    0u,
    0u,
    0u,
    0u,
    0u,
    0u
};

static constexpr uint8_t ACTIVE_PROFILE_DEFAULT = 0u;
static constexpr uint8_t ACTIVE_PROFILE_MAX_STORED = 8u;
static constexpr uint32_t PROFILE_STORE_MAGIC = 0x50524631UL; // "PRF1"
static const char* PROFILE_STORE_PATH = "/profiles.dat";
static const char* PROFILE_STORE_TMP_PATH = "/profiles.tmp";
static const char* SETTINGS_FILE_PATH = "/sys_settings.dat";
static const char* SETTINGS_TMP_PATH  = "/sys_settings.tmp";

struct ProfileStore {
    uint32_t magic;
    uint8_t  profileCount;
    int8_t   activeProfileIndex;
    uint8_t  reserved[2];
    OrientationProfile profiles[8];
};

static uint32_t decodeStoredNextProfileId() {
    if (g_settings.nextProfileId == 0u) return 1u;
    return g_settings.nextProfileId;
}

static uint32_t decodeStoredDefaultProfileId() {
    return g_settings.defaultProfileId;
}

static uint32_t fnv1aCrc(const void* data, size_t len) {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    uint32_t crc = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        crc ^= bytes[i];
        crc *= 16777619u;
    }
    return crc;
}

static uint32_t computeSettingsCrc(const PersistedSettings& settings) {
    return fnv1aCrc(&settings, sizeof(PersistedSettings) - sizeof(uint32_t));
}

#if PROFILE_STORE_HAS_FS
// /profiles.dat is legacy: everything it held is a subset of the settings
// file, which is now the single source of truth. The file is only read once
// at boot to migrate devices upgrading from firmware that still wrote it
// (where it could be newer than the settings file), then deleted.
static bool readProfileStore(ProfileStore& store) {
    InternalFS.begin();
    File file = InternalFS.open(PROFILE_STORE_PATH, FILE_O_READ);
    if (!file) return false;

    const int readBytes = file.read((uint8_t*)&store, sizeof(store));
    file.close();

    if (readBytes != (int)sizeof(store)) return false;
    if (store.magic != PROFILE_STORE_MAGIC) return false;
    if (store.profileCount > 8) store.profileCount = 8;
    return true;
}
#endif

// ── Persist / load ─────────────────────────────────────────────────────────
static bool persist() {
#if PROFILE_STORE_HAS_FS
    const uint32_t t0 = millis();
    InternalFS.begin();
    File file = InternalFS.open(SETTINGS_FILE_PATH, FILE_O_WRITE);
    if (file) {
        g_settings.crc = computeSettingsCrc(g_settings);
        file.seek(0);  // FILE_O_WRITE opens positioned at end of file
        size_t written = file.write(reinterpret_cast<const uint8_t*>(&g_settings), sizeof(g_settings));
        file.truncate(sizeof(g_settings));
        file.close();
        s_rttTiming.print("[TIMING] settings persist: ");
        s_rttTiming.print(millis() - t0);
        s_rttTiming.println(" ms");
        if (written == sizeof(g_settings)) {
            rtt.println("[STORAGE] Settings persisted to FS successfully");
            return true;
        }
    }
    rtt.println("[STORAGE] WARNING: FS persist failed");
#endif

    // No raw-page fallback (see flash layout note above) — a failed settings
    // write must never escalate into losing every file on the device. RAM
    // state stays authoritative and the next successful persist (or
    // storageLoop() retry) heals flash.
    return false;
}

// Migrates a ≤v5 settings blob (active profile persisted as index+1 in
// reserved2[0]) into g_settings and re-persists in the current layout.
// `raw` must hold at least sizeof(PersistedSettingsV5) valid bytes.
static bool migrateSettingsV5(const void* raw) {
    const PersistedSettingsV5* old = static_cast<const PersistedSettingsV5*>(raw);
    if (old->magic != SETTINGS_MAGIC) return false;
    const uint32_t expectedCrc = fnv1aCrc(old, sizeof(PersistedSettingsV5) - sizeof(uint32_t));
    if (old->crc != 0u && old->crc != expectedCrc) return false;

    g_settings.magic = SETTINGS_MAGIC;
    g_settings.version = SETTINGS_VERSION;
    g_settings.trainingDelay = old->trainingDelay;
    g_settings.trainingAngleDeg = old->reserved;
    g_settings.calY = old->calY;
    g_settings.calZ = old->calZ;
    g_settings.profileCount = (old->profileCount > 8u) ? 8u : old->profileCount;
    memcpy(g_settings.reserved2, old->reserved2, sizeof(g_settings.reserved2));
    g_settings.nextProfileId = old->nextProfileId;
    g_settings.defaultProfileId = old->defaultProfileId;
    memcpy(g_settings.profiles, old->profiles, sizeof(g_settings.profiles));

    g_settings.activeProfileId = 0u;
    const uint8_t storedIdx = old->reserved2[0];
    if (storedIdx != ACTIVE_PROFILE_DEFAULT && storedIdx <= ACTIVE_PROFILE_MAX_STORED &&
        (uint8_t)(storedIdx - 1u) < g_settings.profileCount) {
        g_settings.activeProfileId = g_settings.profiles[storedIdx - 1u].id;
    }
    g_settings.reserved2[0] = 0u;  // byte no longer carries the active index
    g_settings.trainingPrefsValid = 0u;

    persist();
    logEvent("STORAGE", "settings_migrated_v6");
    return true;
}

// Migrates a v6 settings blob (no training-preference block) into g_settings.
// v7 only appends fields before the CRC, so the common prefix copies directly.
// `raw` must hold at least sizeof(PersistedSettingsV6) valid bytes.
static bool migrateSettingsV6(const void* raw) {
    const PersistedSettingsV6* old = static_cast<const PersistedSettingsV6*>(raw);
    if (old->magic != SETTINGS_MAGIC) return false;
    const uint32_t expectedCrc = fnv1aCrc(old, offsetof(PersistedSettingsV6, crc));
    if (old->crc != 0u && old->crc != expectedCrc) return false;

    memcpy(&g_settings, old, offsetof(PersistedSettingsV6, crc));
    g_settings.version = SETTINGS_VERSION;
    if (g_settings.profileCount > 8u) g_settings.profileCount = 8u;
    g_settings.trainingPrefsValid = 0u;
    g_settings.trainingAlertStyle = 0u;
    g_settings.trainingIntensity = 0u;
    g_settings.reserved4 = 0u;
    g_settings.trainingDelayMs = 0u;

    persist();
    logEvent("STORAGE", "settings_migrated_v7");
    return true;
}

static bool loadFromFlash() {
#if PROFILE_STORE_HAS_FS
    InternalFS.begin();
    File file = InternalFS.open(SETTINGS_FILE_PATH, FILE_O_READ);
    if (file) {
        PersistedSettings tempSettings;
        int readBytes = file.read(reinterpret_cast<uint8_t*>(&tempSettings), sizeof(tempSettings));
        file.close();
        if (readBytes == (int)sizeof(tempSettings) && tempSettings.magic == SETTINGS_MAGIC) {
            uint32_t expectedCrc = computeSettingsCrc(tempSettings);
            if (tempSettings.crc == 0u || tempSettings.crc == expectedCrc) {
                g_settings = tempSettings;
                rtt.println("[STORAGE] Settings loaded from FS successfully");
                return true;
            }
        }
        if (readBytes == (int)sizeof(PersistedSettingsV6) && migrateSettingsV6(&tempSettings)) {
            rtt.println("[STORAGE] Settings migrated from v6 layout");
            return true;
        }
        if (readBytes == (int)sizeof(PersistedSettingsV5) && migrateSettingsV5(&tempSettings)) {
            rtt.println("[STORAGE] Settings migrated from v5 layout");
            return true;
        }
        rtt.println("[STORAGE] Invalid settings file on FS");
    }
#endif

    return false;
}

// ── Write batching & deferred persist ──────────────────────────────────────
// A batch defers the flash write so a multi-step update (e.g. saving a new
// calibration profile + active profile id) costs one settings commit
// instead of one per setter. Setters still update g_settings immediately;
// only the flash write is deferred until the batch is committed.
//
// A deferred persist pushes the commit out of the calling code path entirely:
// it runs from storageLoop() in the main loop, so time-critical feedback
// (BLE notify, success haptic) is never blocked behind the flash write.
// Because persist() always writes the full settings struct, any later
// successful persist heals an earlier failed or pending one.
static uint8_t s_batchDepth = 0;
static bool s_batchSettingsDirty = false;
static bool s_deferredPersistPending = false;
static uint32_t s_deferredPersistDueMs = 0;
static uint8_t s_deferredPersistRetries = 0;
static uint32_t s_deferredPersistTicketCounter = 0;
static uint32_t s_deferredPersistPendingTicket = 0;
static uint32_t s_deferredPersistCompletedTicket = 0;
static uint32_t s_deferredPersistRequestedMs = 0;
static uint32_t s_deferredPersistTotalMs = 0;
static uint32_t s_deferredPersistFlashMs = 0;
static bool s_deferredPersistSucceeded = false;

static bool persistSettings() {
    if (s_batchDepth > 0) {
        s_batchSettingsDirty = true;
        return true;
    }
    return persist();
}

void storageBeginBatch() {
    s_batchDepth++;
}

bool storageCommitBatch() {
    if (s_batchDepth == 0) return true;
    if (--s_batchDepth > 0) return true;
    if (!s_batchSettingsDirty) return true;
    s_batchSettingsDirty = false;
    return persist();
}

uint32_t storageCommitBatchDeferred() {
    if (s_batchDepth == 0) return 0;
    if (--s_batchDepth > 0) return 0;
    if (!s_batchSettingsDirty) return 0;
    s_batchSettingsDirty = false;
    s_deferredPersistPending = true;
    if (++s_deferredPersistTicketCounter == 0u) {
        ++s_deferredPersistTicketCounter;
    }
    s_deferredPersistPendingTicket = s_deferredPersistTicketCounter;
    s_deferredPersistRequestedMs = millis();
    // Grace period before the flash write, sized to outlast (a) the success
    // haptic ramp (~350 ms) — the calm haptic is stepped by motorUpdate()
    // every loop, and the blocking persist would freeze it mid-buzz — and
    // (b) the post-save BLE burst (result notify, app's GET_CALIBRATION_PROFILE
    // round-trip) competing with flash ops for radio-free slots.
    s_deferredPersistDueMs = millis() + 1000u;
    s_deferredPersistRetries = 0;
    return s_deferredPersistPendingTicket;
}

void storageLoop() {
    if (!s_deferredPersistPending) return;
    if ((int32_t)(millis() - s_deferredPersistDueMs) < 0) return;
    const uint32_t flashStartedMs = millis();
    if (persist()) {
        s_deferredPersistFlashMs = millis() - flashStartedMs;
        s_deferredPersistTotalMs = millis() - s_deferredPersistRequestedMs;
        s_deferredPersistSucceeded = true;
        s_deferredPersistCompletedTicket = s_deferredPersistPendingTicket;
        s_deferredPersistPending = false;
        return;
    }
    if (++s_deferredPersistRetries >= 5u) {
        s_deferredPersistFlashMs = millis() - flashStartedMs;
        s_deferredPersistTotalMs = millis() - s_deferredPersistRequestedMs;
        s_deferredPersistSucceeded = false;
        s_deferredPersistCompletedTicket = s_deferredPersistPendingTicket;
        s_deferredPersistPending = false;
        s_rttTiming.println("[STORAGE] ERROR: deferred persist gave up after retries");
        return;
    }
    s_deferredPersistDueMs = millis() + 1000u;
}

uint32_t storageGetLatestDeferredPersistTicket() {
    return s_deferredPersistPendingTicket;
}

bool storageGetDeferredPersistResult(uint32_t ticket,
                                     bool* success,
                                     uint32_t* totalMs,
                                     uint32_t* flashMs) {
    if (ticket == 0u || s_deferredPersistCompletedTicket != ticket) return false;
    if (success) *success = s_deferredPersistSucceeded;
    if (totalMs) *totalMs = s_deferredPersistTotalMs;
    if (flashMs) *flashMs = s_deferredPersistFlashMs;
    return true;
}

// ── Public API ─────────────────────────────────────────────────────────────
void storageSetup() {
    if (loadFromFlash()) {
        char buf[80];
        snprintf(buf, sizeof(buf), "{\"t\":\"STORAGE\",\"event\":\"loaded\",\"training_delay\":%u}", (unsigned)g_settings.trainingDelay);
        logPacket("EVT", buf);
    } else {
        logEvent("STORAGE", "empty_defaults");
        persist();
    }
#if PROFILE_STORE_HAS_FS
    // One-time migration from older firmware: /profiles.dat could be newer
    // than the settings file (old code skipped the settings persist when the
    // profile store write succeeded), so merge it in, persist once, then
    // delete it. Afterwards the settings file is the single source of truth.
    ProfileStore store{};
    if (readProfileStore(store)) {
        g_settings.profileCount = store.profileCount;
        memcpy(g_settings.profiles, store.profiles, store.profileCount * sizeof(OrientationProfile));
        memset(g_settings.reserved2, 0, sizeof(g_settings.reserved2));
        g_settings.activeProfileId = 0u;
        if (store.activeProfileIndex >= 0 && store.activeProfileIndex < (int8_t)store.profileCount) {
            g_settings.activeProfileId = store.profiles[store.activeProfileIndex].id;
        }
        if (persist()) {
            InternalFS.remove(PROFILE_STORE_PATH);
            logEvent("STORAGE", "profile_store_migrated");
        }
    }
    // One-time cleanup of temp files left by older firmware's temp+rename
    // persist pattern (no longer used).
    InternalFS.remove(PROFILE_STORE_TMP_PATH);
    InternalFS.remove(SETTINGS_TMP_PATH);
#endif
    session_log_init();
}

bool saveTrainingDelay(TrainingDelay delay) {
    uint8_t d = (uint8_t)delay;
    if (d < (uint8_t)TRAIN_DELAYED || d > (uint8_t)TRAIN_INSTANT) {
        d = (uint8_t)TRAIN_INSTANT;
    }
    if (g_settings.trainingDelay == d) return true;
    g_settings.trainingDelay = d;
    return persistSettings();
}

TrainingDelay loadTrainingDelay() {
    uint8_t d = g_settings.trainingDelay;
    if (d < (uint8_t)TRAIN_DELAYED || d > (uint8_t)TRAIN_INSTANT) {
        d = (uint8_t)TRAIN_INSTANT;
    }
    return (TrainingDelay)d;
}

uint8_t storageLoadTrainingAngle() {
    return g_settings.trainingAngleDeg;
}

bool storageSaveTrainingAngle(uint8_t deg) {
    if (g_settings.trainingAngleDeg == deg) return true;
    g_settings.trainingAngleDeg = deg;
    return persistSettings();
}

// Therapy params live in reserved2[1] (intensity 1-3) and reserved2[2]
// (duration minutes); 0 = never set -> firmware defaults (Mid, 10 min).
bool storageLoadTherapyParams(uint8_t* intensity, uint8_t* durationMin) {
    const uint8_t i = g_settings.reserved2[1];
    const uint8_t d = g_settings.reserved2[2];
    if (i < 1 || i > 3 || (d != 10 && d != 20 && d != 30)) return false;
    if (intensity) *intensity = i;
    if (durationMin) *durationMin = d;
    return true;
}

bool storageSaveTherapyParams(uint8_t intensity, uint8_t durationMin) {
    if (g_settings.reserved2[1] == intensity && g_settings.reserved2[2] == durationMin) return true;
    g_settings.reserved2[1] = intensity;
    g_settings.reserved2[2] = durationMin;
    return persistSettings();
}

bool storageLoadTrainingPrefs(uint8_t* alertStyle, uint32_t* delayMs, uint8_t* intensity) {
    if (g_settings.trainingPrefsValid != 1u) return false;
    const uint8_t style = g_settings.trainingAlertStyle;
    const uint32_t delay = g_settings.trainingDelayMs;
    if (style > 2u || delay < 500u || delay > 30000u) return false;
    if (alertStyle) *alertStyle = style;
    if (delayMs) *delayMs = delay;
    if (intensity) *intensity = g_settings.trainingIntensity;
    return true;
}

bool storageSaveTrainingPrefs(uint8_t alertStyle, uint32_t delayMs, uint8_t intensity) {
    if (g_settings.trainingPrefsValid == 1u &&
        g_settings.trainingAlertStyle == alertStyle &&
        g_settings.trainingDelayMs == delayMs &&
        g_settings.trainingIntensity == intensity) {
        return true;
    }
    g_settings.trainingPrefsValid = 1u;
    g_settings.trainingAlertStyle = alertStyle;
    g_settings.trainingDelayMs = delayMs;
    g_settings.trainingIntensity = intensity;
    return persistSettings();
}

uint8_t storageLoadTherapySubMode() {
    return (uint8_t)loadTrainingDelay();
}

bool storageSaveTherapySubMode(uint8_t idx) {
    bool ok = saveTrainingDelay((TrainingDelay)idx);
    char buf[80];
    snprintf(buf, sizeof(buf), "{\"t\":\"STORAGE\",\"event\":\"save_training_delay\",\"value\":%u}", (unsigned)loadTrainingDelay());
    logPacket("EVT", buf);
    return ok;
}

bool storageLoadCalibration(float* y, float* z) {
    if (y) *y = g_settings.calY;
    if (z) *z = g_settings.calZ;
    return true;
}

bool storageSaveCalibration(float y, float z) {
    if (fabsf(y) < 0.1f && fabsf(z) < 0.1f) {
        y = 6.75f;
        z = 6.75f;
    }
    if (g_settings.calY == y && g_settings.calZ == z) return true;
    g_settings.calY = y;
    g_settings.calZ = z;
    bool ok = persistSettings();
    logEvent("STORAGE", "saved_posture_calibration");
    return ok;
}

void storageFactoryReset() {
    g_settings.trainingDelay = (uint8_t)TRAIN_INSTANT;
    g_settings.calY = 6.75f;
    g_settings.calZ = 6.75f;
    g_settings.profileCount = 0;
    memset(g_settings.reserved2, 0, sizeof(g_settings.reserved2));
    g_settings.nextProfileId = 1u;
    g_settings.defaultProfileId = 0u;
    g_settings.activeProfileId = 0u;
    memset(g_settings.profiles, 0, sizeof(g_settings.profiles));
    g_settings.trainingPrefsValid = 0u;
    g_settings.trainingAlertStyle = 0u;
    g_settings.trainingIntensity = 0u;
    g_settings.trainingDelayMs = 0u;
    persistSettings();
    logEvent("STORAGE", "factory_reset");
}

bool storageLoadProfiles(OrientationProfile* profiles, uint8_t* count) {
    if (!profiles || !count) return false;

    // Profiles live in the settings struct; any legacy /profiles.dat was
    // already merged into g_settings during storageSetup().
    *count = g_settings.profileCount;
    if (g_settings.profileCount > 8) {
        g_settings.profileCount = 8;
        *count = 8;
    }
    if (g_settings.profileCount == 0) {
        return true;
    }
    memcpy(profiles, g_settings.profiles, g_settings.profileCount * sizeof(OrientationProfile));
    return true;
}

bool storageSaveProfiles(const OrientationProfile* profiles, uint8_t count) {
    if (!profiles) return false;
    uint8_t countToSave = count;
    if (countToSave > 8) countToSave = 8;
    g_settings.profileCount = countToSave;
    memcpy(g_settings.profiles, profiles, countToSave * sizeof(OrientationProfile));

    // For backward compatibility, keep calY and calZ in sync with the first profile
    if (countToSave > 0) {
        g_settings.calY = g_settings.profiles[0].refY;
        g_settings.calZ = g_settings.profiles[0].refZ;
    }

    return persistSettings();
}

uint32_t storageLoadActiveProfileId() {
    return g_settings.activeProfileId;
}

bool storageSaveActiveProfileId(uint32_t id) {
    if (g_settings.activeProfileId == id) return true;
    g_settings.activeProfileId = id;
    return persistSettings();
}

uint32_t storageLoadDefaultProfileId() {
    return decodeStoredDefaultProfileId();
}

bool storageSaveDefaultProfileId(uint32_t id) {
    if (g_settings.defaultProfileId == id) return true;
    g_settings.defaultProfileId = id;
    return persistSettings();
}

uint32_t storageLoadNextProfileId() {
    return decodeStoredNextProfileId();
}

bool storageSaveNextProfileId(uint32_t id) {
    if (id == 0u) id = 1u;
    if (g_settings.nextProfileId == id) return true;
    g_settings.nextProfileId = id;
    return persistSettings();
}

