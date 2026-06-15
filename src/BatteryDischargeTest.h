#ifndef BATTERY_DISCHARGE_TEST_H
#define BATTERY_DISCHARGE_TEST_H

#include "UIElements/UIElement.h"

struct LoadProfile
{
    const char *name;
    const char *description;
    uint8_t radioMask;
    uint16_t estimatedCurrentMa;
    uint16_t sampleIntervalMs;
    float stopVoltage;
    float flushVoltage;
};

class BatteryDischargeController
{
public:
    BatteryDischargeController();

    void init();
    void update();
    void moveSelection(int delta);
    bool startSelectedProfile();
    void stop(const char *reason);

    bool isRunning() const;
    bool canStart() const;
    int getSelectedProfileIndex() const;
    int getProfileCount() const;
    const LoadProfile &getSelectedProfile() const;
    const char *getStatusMessage() const;
    const char *getLogPath() const;
    uint32_t getSampleCount() const;
    unsigned long getElapsedMs() const;
    float getLastPreciseVoltage() const;
    float getLastFilteredVoltage() const;
    float getMinVoltage() const;
    float getMaxVoltage() const;
    float getGraphSample(int indexFromLeft) const;
    int getGraphSampleCount() const;
    bool isNearCutoff() const;

private:
    static const uint8_t GRAPH_CAPACITY = 96;

    void releaseLoad();
    void applyProfile(const LoadProfile &profile);
    void disableWirelessLoad();
    void updateWirelessLoad();
    bool openLogFile(const LoadProfile &profile);
    bool writeHeader(const LoadProfile &profile);
    void sampleNow(bool forceFlush);
    void flushLog();
    void closeLog();
    void pushGraphSample(float voltage);
    void setStatusMessage(const char *message);

    int selectedProfileIndex;
    bool running;
    bool nearCutoff;
    unsigned long testStartedAt;
    unsigned long lastSampleAt;
    unsigned long lastFlushAt;
    uint32_t sampleCount;
    float lastPreciseVoltage;
    float lastFilteredVoltage;
    float minVoltage;
    float maxVoltage;
    bool bleInitialized;
    bool bleAdvertising;
    bool wifiEnabled;
    bool wifiApEnabled;
    bool wifiScanEnabled;
    float graphSamples[GRAPH_CAPACITY];
    uint8_t graphHead;
    uint8_t graphCount;
    File logFile;
    std::string statusMessage;
    std::string logPath;
};

class BatteryDischargeUi : public UIElement
{
public:
    BatteryDischargeUi();

    void activate() override;
    void init() override;
    void update() override;
    void draw() override;

private:
    void handleInput();
    void drawProfileMenu();
    void drawRunScreen();
    void drawGraph(int x, int y, int width, int height);
    char readCommandKey() const;
    const char *formatVoltage(float voltage, uint8_t decimals = 3);

    BatteryDischargeController controller;
    mutable char formatBuffer[24];
};

#endif
