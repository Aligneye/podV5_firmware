#pragma once

// Hardware watchdog (nRF52 WDT). If loop() stops running — e.g. an I2C read
// that never completes — the chip resets instead of leaving the motor PWM
// running at its last duty until the battery dies.
//
// Once started the WDT cannot be stopped until reset. The AlignEye bootloader
// (Adafruit 0.9.1) feeds a running WDT, so OTA DFU after enterOTADfu() and the
// soft reset after a factory reset are safe. The WDT is paused while a
// debugger halts the CPU, and does not run in System OFF.
void watchdogStart();
void watchdogFeed();
