#include "therapy.h"
#include "button.h"
#include "bluetooth.h"
#include "calibration.h"
#include "motor.h"
#include "session_stats.h"
#include "storage.h"
#include "rtt_debugger.h"
#include <math.h>
#include "nrf_soc.h"

extern RTTStream rtt;
static AlignRttSilencer s_nonBleRtt;
#define rtt s_nonBleRtt

static const char* PATTERN_NAMES[PATTERN_COUNT] = {
    "Breath Pacer", "Calm Heartbeat", "Relief Pulse", "Rhythmic Tap", "Rising Pulse"
};

static inline bool isValidPatternId(int id) {
    return id >= PATTERN_ID_BASE && id < PATTERN_ID_END;
}

static const char* patternName(int id) {
    return isValidPatternId(id) ? PATTERN_NAMES[id - PATTERN_ID_BASE] : "Unknown";
}

static TherapyState therapyState = THERAPY_IDLE;
static unsigned long therapyStartMs = 0;
static unsigned long therapyDurationMs = THERAPY_DURATION_10_MIN;
static unsigned long patternStartMs = 0;
static unsigned long lastTickMs = 0;
static bool patternsInitialized = false;
static uint32_t therapySessionId = 0;
bool isTherapyRunning = false;


#define MAX_THERAPY_PATTERNS 30
static int patternSequence[MAX_THERAPY_PATTERNS];
static int totalPatterns = 0;
int currentPatternIndex = 0;
TrainingDelay currentTrainingDelay = TRAIN_INSTANT;
unsigned long therapyDuration = THERAPY_DURATION_10_MIN;

uint16_t getTherapyTotalPatternCount() {
    return (uint16_t)totalPatterns;
}

uint16_t getTherapyUniquePatternCount() {
    bool seen[PATTERN_COUNT] = {false};
    uint16_t unique = 0;
    for (int i = 0; i < totalPatterns; i++) {
        int p = patternSequence[i];
        if (isValidPatternId(p) && !seen[p - PATTERN_ID_BASE]) {
            seen[p - PATTERN_ID_BASE] = true;
            unique++;
        }
    }
    return unique;
}

int getTherapyPatternSequence(uint8_t* out, uint8_t maxLen) {
    if (out == nullptr || maxLen == 0) return 0;
    int n = (totalPatterns < (int)maxLen) ? totalPatterns : (int)maxLen;
    for (int i = 0; i < n; i++) {
        out[i] = (uint8_t)patternSequence[i];
    }
    return n;
}

// Takes a pattern ID (16+), as stored in session records.
const char* getPatternNameByIndex(int idx) {
    return patternName(idx);
}

// ── Random pattern selection ───────────────────────────────────────────────
// Every slot, including the first, is drawn from a shuffled "deck" of all
// patterns with equal chance, so no pattern repeats until all of them have
// played. With 5 patterns: 10 min plays each once; 20/30 min reshuffle and
// play each 2/3 times, never the same pattern twice in a row.
static constexpr int kDeckSize = PATTERN_COUNT;       // all patterns
static uint8_t s_deck[kDeckSize];
static int s_deckPos = kDeckSize;                     // empty: shuffle on first draw
static unsigned long s_seqDurationMs = 0;             // duration the sequence was built for

static void seedPatternRandom() {
    // random() is never seeded otherwise, so it gave the same picks after
    // every boot. Mix the SoftDevice hardware RNG (when it has bytes) with
    // timing and the chip's unique id.
    uint32_t seed = micros() ^ (millis() << 16) ^ NRF_FICR->DEVICEID[0];
    uint8_t sdEnabled = 0;
    if (sd_softdevice_is_enabled(&sdEnabled) == NRF_SUCCESS && sdEnabled) {
        uint8_t available = 0;
        uint32_t hw = 0;
        if (sd_rand_application_bytes_available_get(&available) == NRF_SUCCESS &&
            available >= sizeof(hw) &&
            sd_rand_application_vector_get((uint8_t*)&hw, sizeof(hw)) == NRF_SUCCESS) {
            seed ^= hw;
        }
    }
    randomSeed(seed ? seed : 0x5EEDu);
}

static void shuffleDeck(int avoidFirst) {
    for (int i = 0; i < kDeckSize; i++) {
        s_deck[i] = (uint8_t)(PATTERN_ID_BASE + i);
    }
    for (int i = kDeckSize - 1; i > 0; i--) {
        const int j = (int)random(0, i + 1);
        const uint8_t tmp = s_deck[i];
        s_deck[i] = s_deck[j];
        s_deck[j] = tmp;
    }
    // Never the same pattern back-to-back across a reshuffle.
    if ((int)s_deck[0] == avoidFirst) {
        const uint8_t tmp = s_deck[0];
        s_deck[0] = s_deck[kDeckSize - 1];
        s_deck[kDeckSize - 1] = tmp;
    }
    s_deckPos = 0;
}

static int drawPattern(int previous) {
    if (s_deckPos >= kDeckSize) {
        shuffleDeck(previous);
    }
    return s_deck[s_deckPos++];
}

static int patternCountForDuration(unsigned long durationMs) {
    int n = (int)((durationMs + THERAPY_PATTERN_MS - 1) / THERAPY_PATTERN_MS);
    if (n > MAX_THERAPY_PATTERNS) n = MAX_THERAPY_PATTERNS;
    if (n <= 0) n = 1;
    return n;
}

static void initializePatternSequence() {
    patternsInitialized = true;
    currentPatternIndex = 0;
    s_seqDurationMs = therapyDurationMs;

    totalPatterns = patternCountForDuration(therapyDurationMs);  // 10/20/30 min -> 5/10/15

    seedPatternRandom();
    s_deckPos = kDeckSize;  // fresh deck for every session
    for (int i = 0; i < totalPatterns; i++) {
        patternSequence[i] = drawPattern(i > 0 ? patternSequence[i - 1] : -1);
    }

    rtt.print("Pattern sequence initialized: ");
    rtt.print(totalPatterns);
    rtt.println(" patterns");

    for (int i = 0; i < totalPatterns; i++) {
        rtt.print("  Pattern ");
        rtt.print(i + 1);
        rtt.print(": ");
        rtt.println(patternName(patternSequence[i]));
    }
}

static void printTick(unsigned long now) {
    if (now - lastTickMs < 1000UL) return;
    lastTickMs = now;

    rtt.print("[Therapy] ");
    rtt.print((now - therapyStartMs) / 1000UL);
    rtt.print("s | Pattern ");
    rtt.print(currentPatternIndex + 1);
    rtt.print("/");
    rtt.print(totalPatterns);
    rtt.print(" [");
    rtt.print(therapyGetCurrentPatternName());
    rtt.print("] next: ");
    rtt.println(therapyGetNextPatternName());
}

// ── Patterns ───────────────────────────────────────────────────────────────
// `e` = ms since this pattern started (each runs THERAPY_PATTERN_MS = 2 min).
// Design rules (docs/therapy_patterns.md):
//  * Every pattern has a pause within a few seconds. Constant vibration makes
//    the skin adapt within ~1.5-2 min and the sensation fades; that is why
//    the old steady ramps all felt the same.
//  * Each pattern has a different rhythm, so they feel different from one
//    another (an ERM motor cannot change frequency independently of strength).
//  * "On" levels stay high; motor.cpp also keeps a minimum felt duty at Low.

// Smoothstep 0..peak over `span` ms (zero slope at both ends).
static uint8_t smoothRamp(uint32_t pos, uint32_t span, uint8_t peak) {
    if (pos >= span) return peak;
    const float x = (float)pos / (float)span;
    return (uint8_t)(peak * x * x * (3.0f - 2.0f * x));
}

// Paced breathing at 0.1 Hz (6 breaths/min): 5 s rising swell = breathe in,
// 5 s falling swell = breathe out.
static void patternBreathPacer(unsigned long e) {
    const uint32_t c = e % 10000UL;
    motorSetDuty(c < 5000UL ? smoothRamp(c, 5000UL, 235)
                            : smoothRamp(10000UL - c, 5000UL, 235));
}

// Heartbeat-like double tap ("lub-dub") slowing from 66 to 54 beats/min over
// the 2 minutes: a slow tactile heartbeat lowered stress responses
// (Azevedo et al., 2017).
static void patternCalmHeartbeat(unsigned long e) {
    const float t = (float)(e < THERAPY_PATTERN_MS ? e : THERAPY_PATTERN_MS);
    const float span = (float)THERAPY_PATTERN_MS;
    // Beats elapsed = integral of bpm(t)/60000, bpm(t) = 66 - 12 * t/span.
    const float beats = (66.0f * t - 6.0f * t * t / span) / 60000.0f;
    const float bpm = 66.0f - 12.0f * t / span;
    const float posMs = (beats - floorf(beats)) * (60000.0f / bpm);
    if (posMs < 110.0f) motorSetDuty(255);                       // lub
    else if (posMs >= 260.0f && posMs < 360.0f) motorSetDuty(190);  // dub
    else motorSetDuty(0);
}

// Strong 3 s bursts with 1 s rest. Strong, high-frequency vibration engages
// touch (A-beta) fibres that damp pain signals at the spinal cord ("gate
// control"); the rest keeps the skin from adapting.
static void patternReliefPulse(unsigned long e) {
    motorSetDuty((e % 4000UL) < 3000UL ? 255 : 0);
}

// 8 quick taps (120 ms on / 230 ms off, ~3 per second), then 2 s rest:
// percussive, massage-like texture.
static void patternRhythmicTap(unsigned long e) {
    const uint32_t c = e % 4800UL;  // 8 x 350 ms + 2000 ms rest
    motorSetDuty((c < 2800UL && (c % 350UL) < 120UL) ? 255 : 0);
}

// 5 pulses of rising strength (300 ms on / 300 ms off), then 2 s rest:
// the changing strength stays noticeable and works as an activating cue.
static void patternRisingPulse(unsigned long e) {
    static const uint8_t kSteps[5] = {150, 180, 210, 235, 255};
    const uint32_t c = e % 5000UL;  // 5 x 600 ms + 2000 ms rest
    if (c < 3000UL && (c % 600UL) < 300UL) {
        motorSetDuty(kSteps[c / 600UL]);
    } else {
        motorSetDuty(0);
    }
}

static void executePattern(int id, unsigned long e) {
    switch (id) {
        case PATTERN_BREATH_PACER:   patternBreathPacer(e); break;
        case PATTERN_CALM_HEARTBEAT: patternCalmHeartbeat(e); break;
        case PATTERN_RELIEF_PULSE:   patternReliefPulse(e); break;
        case PATTERN_RHYTHMIC_TAP:   patternRhythmicTap(e); break;
        case PATTERN_RISING_PULSE:   patternRisingPulse(e); break;
        default: motorSetDuty(0); break;
    }
}

extern int therapyIntensityLevel;
extern uint8_t therapySubModeIndex;

void therapySaveParams() {
    storageBeginBatch();
    storageSaveTherapyParams((uint8_t)therapyIntensityLevel,
                             (uint8_t)(therapyDuration / 60000UL));
    storageCommitBatchDeferred();
}

void therapySetup() {
    uint8_t savedIntensity = 0, savedMin = 0;
    if (storageLoadTherapyParams(&savedIntensity, &savedMin)) {
        therapyIntensityLevel = savedIntensity;
        therapySetDurationMinutes(savedMin);
        therapySubModeIndex = (savedMin == 10) ? 0 : (savedMin == 20) ? 1 : 2;
    }
    motorSetup();
    therapyState = THERAPY_IDLE;
    patternsInitialized = false;
    isTherapyRunning = false;
}

void therapyEnsurePatternsInitialized() {
    if (!patternsInitialized) {
        therapyDurationMs = therapyDuration;
        initializePatternSequence();
    }
}

void therapySetDurationMinutes(uint32_t durationMin) {
    if (durationMin != 10 && durationMin != 20 && durationMin != 30) return;
    therapyDuration = durationMin * 60000UL;
    therapyDurationMs = therapyDuration;
    if (therapyState == THERAPY_RUNNING) {
        // Keep the patterns already played/planned; draw only the new slots.
        const int previousCount = totalPatterns;
        totalPatterns = patternCountForDuration(therapyDurationMs);
        for (int i = previousCount; i < totalPatterns; ++i) {
            patternSequence[i] = drawPattern(i > 0 ? patternSequence[i - 1] : -1);
        }
        s_seqDurationMs = therapyDurationMs;
    }
}

void therapyStart() {
    // Repeated start commands may update intensity/duration during the same session.
    if (therapyState == THERAPY_RUNNING) return;

    therapySessionId++;
    if (therapySessionId == 0) {
        therapySessionId = 1;
    }
    therapyDurationMs = therapyDuration;
    therapyStartMs = millis();
    patternStartMs = therapyStartMs;
    lastTickMs = therapyStartMs;
    therapyState = THERAPY_RUNNING;
    isTherapyRunning = true;
    currentPatternIndex = 0;
    // Reuse a plan the app already fetched (GET_THERAPY_PLAN before start)
    // so the app shows what actually plays; otherwise pick a new random one.
    if (!patternsInitialized || s_seqDurationMs != therapyDurationMs) {
        initializePatternSequence();
    }
    rtt.print("Therapy: starting — sub-mode ");
    rtt.print((int)therapySubModeIndex);
    rtt.print(" (");
    rtt.print((unsigned long)(therapyDurationMs / 60000UL));
    rtt.println(" min session)");
    // Immediate, unmistakable start cue (priority pulse; scaled by intensity).
    // Before any session bookkeeping so nothing can delay it.
    motorOverrideDuty(255, 300);
    onTherapyStarted();
}

void therapyStop(bool returnToIdle) {
    therapyState = THERAPY_IDLE;
    isTherapyRunning = false;
    patternsInitialized = false;
    motorSetDuty(0);
    motorUpdate();
    onTherapyEnded();
    if (returnToIdle) {
        rtt.println("Therapy: session complete — switching to Idle mode");
        setDeviceMode(MODE_IDLE);
    }
}

void therapyLoop() {
    if (isCalibrating()) {
        return;
    }
    if (currentMode != MODE_THERAPY) {
        if (therapyState == THERAPY_RUNNING) {
            therapyStop(false);
        }
        return;
    }
    if (therapyState != THERAPY_RUNNING) return;

    unsigned long now = millis();
    unsigned long totalElapsed = now - therapyStartMs;

    if (totalElapsed >= therapyDurationMs) {
        notifyTherapyComplete(totalElapsed / 1000UL);
        therapyStop();
        return;
    }

    if (!patternsInitialized) {
        initializePatternSequence();
        patternStartMs = now;
    }

    unsigned long patternElapsed = now - patternStartMs;
    if (patternElapsed >= THERAPY_PATTERN_MS) {
        currentPatternIndex++;
        patternStartMs = now;
        patternElapsed = 0;

        if (currentPatternIndex >= totalPatterns) {
            notifyTherapyComplete((now - therapyStartMs) / 1000UL);
            therapyStop();
            return;
        }

        rtt.print("Switching to pattern ");
        rtt.print(currentPatternIndex + 1);
        rtt.print(": ");
        rtt.println(therapyGetCurrentPatternName());
    }

    printTick(now);
    executePattern(patternSequence[currentPatternIndex], patternElapsed);
}

bool therapyIsRunning() {
    return isTherapyRunning && currentMode == MODE_THERAPY && therapyState == THERAPY_RUNNING;
}

unsigned long therapyGetElapsedMs() {
    if (therapyState != THERAPY_RUNNING || currentMode != MODE_THERAPY) return 0;
    return millis() - therapyStartMs;
}

unsigned long therapyGetRemainingMs() {
    if (therapyState != THERAPY_RUNNING || currentMode != MODE_THERAPY) return 0;
    unsigned long elapsed = millis() - therapyStartMs;
    if (elapsed >= therapyDurationMs) return 0;
    return therapyDurationMs - elapsed;
}

const char* therapyGetCurrentPatternName() {
    if (!patternsInitialized || currentPatternIndex >= totalPatterns) return "Unknown";
    return patternName(patternSequence[currentPatternIndex]);
}

const char* therapyGetNextPatternName() {
    if (!patternsInitialized || currentPatternIndex + 1 >= totalPatterns) return "Complete";
    return patternName(patternSequence[currentPatternIndex + 1]);
}

unsigned long therapyGetElapsedSeconds() {
    return therapyGetElapsedMs() / 1000UL;
}

unsigned long therapyGetRemainingSeconds() {
    return therapyGetRemainingMs() / 1000UL;
}

unsigned long therapyGetTotalDurationSeconds() {
    if (!therapyIsRunning()) return 0;
    return therapyDurationMs / 1000UL;
}

unsigned long therapyGetPatternElapsedSeconds() {
    if (!therapyIsRunning()) return 0;
    return (millis() - patternStartMs) / 1000UL;
}

unsigned long therapyGetPatternRemainingSeconds() {
    if (!therapyIsRunning()) return 0;
    unsigned long elapsed = millis() - patternStartMs;
    if (elapsed >= THERAPY_PATTERN_MS) return 0;
    return (THERAPY_PATTERN_MS - elapsed) / 1000UL;
}

uint8_t therapyGetCurrentPatternIndex() {
    if (!therapyIsRunning() || currentPatternIndex < 0 || currentPatternIndex >= totalPatterns) {
        return 0;
    }
    return (uint8_t)(currentPatternIndex + 1); // 1-based for app
}

uint8_t therapyGetCurrentPatternId() {
    if (!therapyIsRunning() ||
        !patternsInitialized ||
        currentPatternIndex < 0 ||
        currentPatternIndex >= totalPatterns) {
        return 255;
    }
    return (uint8_t)patternSequence[currentPatternIndex];
}

uint8_t therapyGetTotalPatternCount() {
    return (uint8_t)totalPatterns;
}

uint32_t therapyGetSessionId() {
    return therapySessionId;
}

