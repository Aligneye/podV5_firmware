#pragma once

#include <Arduino.h>
#include <RTTStream.h>
#include "config.h"

void trainingSetup();
void trainingLoop();

void trainingStart();
void trainingStop();

/** Call when user sets upright reference from accelerometer (Y,Z in m/s²). */
void setPostureOrigin(float y, float z);
void setPostureOrigin3D(float x, float y, float z);

void initPostureSensor(bool quick = false);
bool updatePostureAngle();

/** Read LIS3DH + LPF for calibration (any mode). Returns false if sensor missing. */
bool trainingSampleAccelForCalibration(void);
void trainingGetFilteredAccel(float* outY, float* outZ);

/** Latest accel sample for the not-worn monitor (m/s²). seq increments per sample. */
struct AccelSnapshot {
    uint32_t seq;
    float rawX, rawY, rawZ;   // unfiltered
    float fX, fY, fZ;         // low-pass filtered (alpha 0.1)
};
/** False when the sensor is not initialised (or not yet sampled). */
bool trainingGetAccelSnapshot(AccelSnapshot* out);
/** Read one sample if due (100 Hz rate limit; extra calls return false).
 *  Only for modes where trainingLoop() does not run (Idle). */
bool trainingPollAccelSample(void);
/** Active calibration profile's reference vector; false if none usable. */
bool trainingGetCalibratedReference(float* outX, float* outY, float* outZ);
void sleepPostureSensor();
void wakePostureSensor();
bool isDeviceMoving();
extern bool isTrainingMotorAlertActive;

bool     isTrainingSessionActive();
uint32_t getTrainingSessionNumber();
uint32_t getTrainingSessionDurationSec();
uint32_t getTrainingSessionBadPostureCount();
uint32_t getDeviceStepCount();

extern float rawX, rawY, rawZ;
extern float Y_ORIGIN, Z_ORIGIN;
extern float currentAngle;
extern bool  isBadPosture;
extern bool  sensorInitialized;
extern float kBadPostureDeg;
// App-facing posture label: "BAD POSTURE" (forward lean, buzzes),
// "LEANING BACK" (backward lean past the same angle, never buzzes),
// otherwise "GOOD POSTURE".
const char* postureLabelForAngle(float angle);
extern uint32_t trainingDelayedAlertMs;
// Raw alert PWM (0 = muted, 255 = full duty); independent of therapy levels.
constexpr uint8_t TRAINING_DEFAULT_INTENSITY = 140;
extern uint8_t trainingIntensity;
extern bool  s_bootProfileDetectionDone;

/** Short text for RTT / BLE (no Arduino String). */
extern char orientationText[16];
extern char directionText[16];
extern char postureText[96];
