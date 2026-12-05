#pragma once

#include <Arduino.h>
#include <RTTStream.h>
#include "config.h"

struct CalibrationProfile {
    uint32_t id;
    char name[24];
    float refX;
    float refY;
    float refZ;
    uint32_t createdAtEpoch;
    uint16_t sampleCount;
    float stabilityScore;
    uint8_t valid;
    uint8_t reserved[3];
};

using OrientationProfile = CalibrationProfile;

bool addCalibrationProfile(const char* name);
bool addNextCalibrationProfile();
bool deleteCalibrationProfileById(uint32_t id);
bool renameCalibrationProfileById(uint32_t id, const char* name);
void clearCalibrationProfiles();
uint8_t getProfileCount();
const OrientationProfile* getProfile(uint8_t index);
const OrientationProfile* getProfileById(uint32_t id);
int getProfileIndexById(uint32_t id);
uint32_t getProfileIdByIndex(uint8_t index);

int getActiveProfileIndex();
const OrientationProfile* getActiveProfile();
bool selectCalibrationProfile(uint8_t index);
bool selectCalibrationProfileById(uint32_t id);
void selectDefaultCalibrationProfile();
bool detectCurrentOrientationProfile();
void setProfileDefaultById(uint32_t id);
uint32_t getDefaultProfileId();

void updateActiveProfileReference(float refX, float refY, float refZ);
void addOrUpdateProfile0(float refX, float refY, float refZ);
void initProfiles();

float getLastCalibratedX();
float getLastCalibratedY();
float getLastCalibratedZ();
bool isLastCalibrationValid();
uint16_t getLastCalibrationQuality();   // 0-100 score of the last successful calibration
uint16_t getLastCalibrationSamples();   // samples that passed outlier rejection
void setPendingCalibrationName(const char* name);

void initCalibration();
void handleCalibration();
void requestCalibrationStart();
void requestCalibrationCancel();
void startCalibration();
void cancelCalibration();

const char* getCalibrationResult();
bool        isCalibrating();
uint32_t    getCalibrationElapsedMs();
uint32_t    getCalibrationTotalMs();
const char* getCalibrationPhase();

void calibrationSetup();
void calibrationLoop();
void calibrationRequestStart();
void calibrationRequestCancel();
void calibrationStart();
void calibrationStop();
bool calibrationIsActive();
extern bool isCalibrationRunning;
bool calibrationMotorActive();
