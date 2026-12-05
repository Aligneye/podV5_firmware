#include "worn_monitor.h"
#include "bluetooth.h"
#include "button.h"
#include "calibration.h"
#include "config.h"
#include "training.h"
#include <RTTStream.h>
#include <math.h>

// Universal "not worn" auto-off.
//
// While no phone is connected, the pod powers off after kNotWornAutoOffMs
// without worn evidence. Evidence is either explicit activity (button
// gesture, calibration running, phone connected) or sustained movement:
// kWornEvidenceWindows consecutive 1 s windows that each show
//   - jitter (largest per-axis max-min of raw accel) above
//     kWornJitterThreshold, or
//   - drift of the filtered gravity vector beyond kWornAngleDeg from an
//     anchor (the anchor is then re-taken),
// and, in Idle/Training with a usable calibration, the pod stayed inside the
// plausible-orientation cone around the calibrated reference for the whole
// window. A pod tumbling in a bag or bouncing on a bus moves a lot but at a
// random orientation; a worn pod stays near its calibrated upright.
//
// The cone is skipped in Therapy (therapy can be done lying down) and when
// there is no usable calibration; then jitter + drift alone count.
// Known limitation (accepted): in Idle/Training a user lying down while
// wearing the pod is outside the cone, so the pod can auto-off after 5 min.
//
// Fail-safe: if the sensor is missing or delivers no samples, the timer is
// held reset, so a sensor fault never switches a worn pod off.

extern RTTStream rtt;

static constexpr float kRadToDeg = 180.0f / (float)M_PI;

static uint32_t s_lastEvidenceMs = 0;
static uint32_t s_windowStartMs = 0;
static uint32_t s_lastSeq = 0;
static uint8_t s_evidenceRun = 0;  // consecutive movement windows

// Current window.
static uint16_t s_winSamples = 0;
static float s_winMin[3], s_winMax[3];
static bool s_winOutOfCone = false;
static float s_lastF[3] = {0, 0, 0};  // filtered vector of the newest sample

// Drift anchor (unit vector).
static bool s_anchorValid = false;
static float s_anchor[3] = {0, 0, 0};

// Cone hysteresis state; invalid while the cone does not apply.
static bool s_coneStateValid = false;
static bool s_inCone = false;
static float s_theta = -1.0f;  // last angle to the reference, deg (-1: n/a)
static float s_coneDeg = 0.0f;

// minMag: below it the vector has no usable direction.
static bool normalize(const float in[3], float out[3], float minMag = 1.0f) {
  const float m = sqrtf(in[0] * in[0] + in[1] * in[1] + in[2] * in[2]);
  if (m < minMag) return false;
  out[0] = in[0] / m;
  out[1] = in[1] / m;
  out[2] = in[2] / m;
  return true;
}

static float angleDeg(const float a[3], const float b[3]) {
  float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  if (d > 1.0f) d = 1.0f;
  if (d < -1.0f) d = -1.0f;
  return acosf(d) * kRadToDeg;
}

static float coneHalfAngleDeg() {
  // A user slouching past their (app-configurable) bad-posture angle must
  // still count as worn.
  const float c = kBadPostureDeg + kWornConeMarginDeg;
  return c > kWornConeMinDeg ? c : kWornConeMinDeg;
}

static void resetWindow(uint32_t now) {
  s_windowStartMs = now;
  s_winSamples = 0;
  s_winOutOfCone = false;
}

static void updateCone(const float fn[3]) {
  float ref[3];
  // Unsigned 3D angle to the calibrated reference. computePostureAngle() is
  // not reused: it returns a signed forward/back angle in the sagittal plane,
  // which ignores sideways tilt.
  if (currentMode == MODE_THERAPY ||
      !trainingGetCalibratedReference(&ref[0], &ref[1], &ref[2]) ||
      !normalize(ref, ref, 0.1f)) {  // ref may be in m/s² or g
    s_coneStateValid = false;
    s_theta = -1.0f;
    return;
  }
  s_coneDeg = coneHalfAngleDeg();
  s_theta = angleDeg(fn, ref);
  if (!s_coneStateValid) {
    s_inCone = s_theta < s_coneDeg;
    s_coneStateValid = true;
  } else if (s_inCone && s_theta > s_coneDeg + kWornConeHysteresisDeg) {
    s_inCone = false;
  } else if (!s_inCone && s_theta < s_coneDeg) {
    s_inCone = true;
  }
  if (!s_inCone) {
    s_winOutOfCone = true;
  }
}

static void ingestSample(const AccelSnapshot& s) {
  const float raw[3] = {s.rawX, s.rawY, s.rawZ};
  for (int i = 0; i < 3; i++) {
    if (s_winSamples == 0 || raw[i] < s_winMin[i]) s_winMin[i] = raw[i];
    if (s_winSamples == 0 || raw[i] > s_winMax[i]) s_winMax[i] = raw[i];
  }
  s_winSamples++;
  s_lastF[0] = s.fX;
  s_lastF[1] = s.fY;
  s_lastF[2] = s.fZ;

  float fn[3];
  if (normalize(s_lastF, fn)) {  // m/s²: ~9.8 at rest, < 1 only in free fall
    updateCone(fn);
  }
}

static void logWindow(uint32_t now, float jitter, float drift, bool fault) {
#if ALIGN_RTT_WORN_LOG
  // Integers only: printf float support is not guaranteed in newlib-nano.
  char buf[200];
  snprintf(buf, sizeof(buf),
           "[WORN] jit=%d.%02d drift=%d.%d theta=%d cone=%d inCone=%c "
           "ev=%u since=%lus mode=%s ble=%c%s\n",
           (int)jitter, (int)(jitter * 100.0f) % 100, (int)drift,
           (int)(drift * 10.0f) % 10, (int)s_theta,
           s_coneStateValid ? (int)s_coneDeg : -1,
           s_coneStateValid ? (s_inCone ? 'Y' : 'N') : '-',
           (unsigned)s_evidenceRun,
           (unsigned long)((now - s_lastEvidenceMs) / 1000UL),
           modeNames[currentMode], bluetoothIsConnected() ? 'Y' : 'N',
           fault ? " SENSOR_FAULT" : "");
  rtt.print(buf);
#else
  (void)now;
  (void)jitter;
  (void)drift;
  (void)fault;
#endif
}

static void closeWindow(uint32_t now, bool sensorOk) {
  if (!sensorOk || s_winSamples == 0) {
    // Fail-safe: no data, no auto-off. Restart detection from scratch.
    s_lastEvidenceMs = now;
    s_evidenceRun = 0;
    s_anchorValid = false;
    s_coneStateValid = false;
    s_theta = -1.0f;
    logWindow(now, 0.0f, 0.0f, true);
    resetWindow(now);
    return;
  }

  float jitter = 0.0f;
  for (int i = 0; i < 3; i++) {
    const float span = s_winMax[i] - s_winMin[i];
    if (span > jitter) jitter = span;
  }

  float drift = 0.0f;
  bool drifted = false;
  float fn[3];
  if (normalize(s_lastF, fn)) {
    if (s_anchorValid) {
      drift = angleDeg(fn, s_anchor);
      drifted = drift > kWornAngleDeg;
    }
    if (!s_anchorValid || drifted) {
      s_anchorValid = true;
      s_anchor[0] = fn[0];
      s_anchor[1] = fn[1];
      s_anchor[2] = fn[2];
    }
  }

  const bool moved = jitter > kWornJitterThreshold || drifted;
  // Movement outside the cone (bag, bus) is not evidence.
  if (moved && !s_winOutOfCone) {
    if (s_evidenceRun < 255) s_evidenceRun++;
  } else {
    s_evidenceRun = 0;
  }
  if (s_evidenceRun >= kWornEvidenceWindows) {
    s_lastEvidenceMs = now;
  }

  logWindow(now, jitter, drift, false);
  resetWindow(now);
}

void wornMonitorSetup() {
  const uint32_t now = millis();
  s_lastEvidenceMs = now;
  s_evidenceRun = 0;
  s_anchorValid = false;
  s_coneStateValid = false;
  resetWindow(now);
}

void wornMonitorNoteActivity() {
  s_lastEvidenceMs = millis();
}

bool wornMonitorLoop() {
  const uint32_t now = millis();

  // In Idle nothing else reads the sensor (trainingLoop() is skipped). In
  // Training/Therapy trainingLoop() reads it later in this loop iteration;
  // polling here too would take its sample (100 Hz rate limit), so only read
  // the snapshot it left. Calibration samples on its own in any mode.
  if (currentMode == MODE_IDLE) {
    trainingPollAccelSample();
  }

  AccelSnapshot s;
  const bool sensorOk = trainingGetAccelSnapshot(&s);
  if (sensorOk && s.seq != s_lastSeq) {
    s_lastSeq = s.seq;
    ingestSample(s);
  }

  if (now - s_windowStartMs >= kWornWindowMs) {
    closeWindow(now, sensorOk);
  }

  // Rule suspended while a phone is connected (timer held reset); a running
  // calibration is explicit user activity.
  if (bluetoothIsConnected() || isCalibrating()) {
    s_lastEvidenceMs = now;
  }

  return (now - s_lastEvidenceMs) >= kNotWornAutoOffMs;
}
