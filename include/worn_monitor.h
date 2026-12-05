#pragma once

#include <Arduino.h>

// "Not worn" auto-off decision (thresholds in config.h). Power-off itself is
// done by sleep.cpp; this module only decides when.

/** Call once in setup(): starts the 5 min not-worn timer. */
void wornMonitorSetup();
/** Call every loop iteration, in every mode (non-blocking). Returns true when
 *  the pod has gone kNotWornAutoOffMs without worn evidence while no phone is
 *  connected, i.e. it should power off now. */
bool wornMonitorLoop();
/** Explicit user activity (button gesture): counts as worn evidence. */
void wornMonitorNoteActivity();
