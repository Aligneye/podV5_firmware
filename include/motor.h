#pragma once

#include <Arduino.h>

void motorSetup();
void motorSetDuty(uint8_t duty);  // 0 = off, 255 = full on
void motorUpdate();                // call frequently from loop()
void motorOverrideDuty(uint8_t duty, uint16_t durationMs); // temporary priority pulse
void motorStartCalmHaptic(uint16_t durationMs = 180);
void motorCancelCalmHaptic();
// Blocking: `count` short beeps (power on/off cue). Cancels other feedback
// and leaves the motor off. Keep it short; it does not feed the watchdog.
void motorBeepPattern(uint8_t count, uint16_t onMs, uint16_t offMs);
void motorCancelFeedback();
bool motorIsActive();
bool motorOutputIsOn();
extern bool motorActive;
