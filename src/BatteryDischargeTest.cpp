#include "BatteryDischargeTest.h"

#include "Utils/Keyboard.h"
#include "Utils/Util.h"
#include <NimBLEDevice.h>
#include <WiFi.h>

namespace
{
constexpr uint8_t RADIO_BLE = 0x01;
constexpr uint8_t RADIO_WIFI_AP = 0x02;
constexpr uint8_t RADIO_WIFI_SCAN = 0x04;
constexpr unsigned long LOG_FLUSH_INTERVAL_MS = 1000;
constexpr unsigned long IDLE_SAMPLE_INTERVAL_MS = 500;
constexpr unsigned long WIFI_SCAN_RESTART_MS = 1500;
constexpr char LOG_DIRECTORY[] = "/discharge";
constexpr char WIFI_AP_SSID[] = "SCI-CALC-DISCHARGE";

const LoadProfile LOAD_PROFILES[] = {
    {"Idle", "No radio load", 0x00, 110, 250, 2.80f, 3.10f},
    {"BLE", "BLE advertising", RADIO_BLE, 130, 150, 2.80f, 3.10f},
    {"WiFi", "WiFi AP + scan", RADIO_WIFI_AP | RADIO_WIFI_SCAN, 190, 80, 2.80f, 3.12f},
    {"Combo", "BLE + WiFi", RADIO_BLE | RADIO_WIFI_AP | RADIO_WIFI_SCAN, 190, 40, 2.90f, 3.18f},
};

constexpr int LOAD_PROFILE_COUNT = sizeof(LOAD_PROFILES) / sizeof(LOAD_PROFILES[0]);

unsigned long saturatingElapsed(unsigned long startAt)
{
    const unsigned long now = millis();
    return now >= startAt ? now - startAt : 0;
}

String twoDigit(uint32_t value)
{
    char buffer[8];
    snprintf(buffer, sizeof(buffer), "%02lu", static_cast<unsigned long>(value));
    return String(buffer);
}
}

BatteryDischargeController::BatteryDischargeController()
    : selectedProfileIndex(0),
      running(false),
      nearCutoff(false),
      testStartedAt(0),
      lastSampleAt(0),
      lastFlushAt(0),
      sampleCount(0),
      lastPreciseVoltage(0.0f),
      lastFilteredVoltage(0.0f),
      minVoltage(0.0f),
      maxVoltage(0.0f),
      bleInitialized(false),
      bleAdvertising(false),
      wifiEnabled(false),
      wifiApEnabled(false),
      wifiScanEnabled(false),
      graphHead(0),
      graphCount(0),
      statusMessage("Ready"),
      logPath("")
{
    for (uint8_t i = 0; i < GRAPH_CAPACITY; ++i)
    {
        graphSamples[i] = 0.0f;
    }
}

void BatteryDischargeController::init()
{
    WiFi.mode(WIFI_OFF);
    WiFi.disconnect(true, true);
    disableWirelessLoad();
}

void BatteryDischargeController::update()
{
    if (running)
    {
        const LoadProfile &profile = LOAD_PROFILES[selectedProfileIndex];
        const unsigned long now = millis();

        updateWirelessLoad();

        if (now - lastSampleAt >= profile.sampleIntervalMs)
        {
            sampleNow(false);
        }
        if (now - lastFlushAt >= LOG_FLUSH_INTERVAL_MS)
        {
            flushLog();
        }
        return;
    }

    const unsigned long now = millis();
    if (now - lastSampleAt >= IDLE_SAMPLE_INTERVAL_MS)
    {
        lastPreciseVoltage = getBatteryVoltagePrecise(32);
        lastFilteredVoltage = getBatteryVoltage();
        lastSampleAt = now;
        pushGraphSample(lastPreciseVoltage);
    }
}

void BatteryDischargeController::moveSelection(int delta)
{
    if (running)
    {
        return;
    }

    selectedProfileIndex += delta;
    if (selectedProfileIndex < 0)
    {
        selectedProfileIndex = LOAD_PROFILE_COUNT - 1;
    }
    else if (selectedProfileIndex >= LOAD_PROFILE_COUNT)
    {
        selectedProfileIndex = 0;
    }
}

bool BatteryDischargeController::startSelectedProfile()
{
    if (running)
    {
        return true;
    }

    const LoadProfile &profile = LOAD_PROFILES[selectedProfileIndex];
    if (!sdAvailable)
    {
        setStatusMessage("SD unavailable");
        return false;
    }

    if (!openLogFile(profile))
    {
        setStatusMessage("Open log failed");
        return false;
    }

    resetBatteryVoltageFilter();
    sampleCount = 0;
    graphHead = 0;
    graphCount = 0;
    nearCutoff = false;
    minVoltage = 999.0f;
    maxVoltage = 0.0f;
    testStartedAt = millis();
    lastSampleAt = 0;
    lastFlushAt = 0;
    running = true;
    applyProfile(profile);

    if (!writeHeader(profile))
    {
        stop("Header write fail");
        return false;
    }

    sampleNow(true);
    setStatusMessage("Running");
    return true;
}

void BatteryDischargeController::stop(const char *reason)
{
    if (!running && !logFile)
    {
        setStatusMessage(reason);
        return;
    }

    releaseLoad();
    if (logFile)
    {
        const unsigned long elapsed = getElapsedMs();
        const char *stopReason = reason == nullptr ? "stopped" : reason;
        logFile.printf("# stop_ms=%lu,reason=%s,last_v=%.4f,samples=%lu\n",
                       elapsed,
                       stopReason,
                       lastPreciseVoltage,
                       static_cast<unsigned long>(sampleCount));
        flushLog();
        closeLog();
    }

    running = false;
    nearCutoff = false;
    setStatusMessage(reason == nullptr ? "Stopped" : reason);
}

bool BatteryDischargeController::isRunning() const
{
    return running;
}

bool BatteryDischargeController::canStart() const
{
    return !running && sdAvailable;
}

int BatteryDischargeController::getSelectedProfileIndex() const
{
    return selectedProfileIndex;
}

int BatteryDischargeController::getProfileCount() const
{
    return LOAD_PROFILE_COUNT;
}

const LoadProfile &BatteryDischargeController::getSelectedProfile() const
{
    return LOAD_PROFILES[selectedProfileIndex];
}

const char *BatteryDischargeController::getStatusMessage() const
{
    return statusMessage.c_str();
}

const char *BatteryDischargeController::getLogPath() const
{
    return logPath.c_str();
}

uint32_t BatteryDischargeController::getSampleCount() const
{
    return sampleCount;
}

unsigned long BatteryDischargeController::getElapsedMs() const
{
    return saturatingElapsed(testStartedAt);
}

float BatteryDischargeController::getLastPreciseVoltage() const
{
    return lastPreciseVoltage;
}

float BatteryDischargeController::getLastFilteredVoltage() const
{
    return lastFilteredVoltage;
}

float BatteryDischargeController::getMinVoltage() const
{
    return minVoltage <= maxVoltage ? minVoltage : lastPreciseVoltage;
}

float BatteryDischargeController::getMaxVoltage() const
{
    return maxVoltage >= minVoltage ? maxVoltage : lastPreciseVoltage;
}

float BatteryDischargeController::getGraphSample(int indexFromLeft) const
{
    if (graphCount == 0 || indexFromLeft < 0 || indexFromLeft >= graphCount)
    {
        return 0.0f;
    }

    const uint8_t start = graphCount == GRAPH_CAPACITY ? graphHead : 0;
    const uint8_t index = (start + indexFromLeft) % GRAPH_CAPACITY;
    return graphSamples[index];
}

int BatteryDischargeController::getGraphSampleCount() const
{
    return graphCount;
}

bool BatteryDischargeController::isNearCutoff() const
{
    return nearCutoff;
}

void BatteryDischargeController::releaseLoad()
{
    disableWirelessLoad();
}

void BatteryDischargeController::applyProfile(const LoadProfile &profile)
{
    disableWirelessLoad();

    if ((profile.radioMask & (RADIO_WIFI_AP | RADIO_WIFI_SCAN)) != 0)
    {
        WiFi.persistent(false);
        WiFi.disconnect(true, true);
        WiFi.mode(WIFI_AP_STA);
        wifiEnabled = true;
    }

    if ((profile.radioMask & RADIO_WIFI_AP) != 0)
    {
        WiFi.softAP(WIFI_AP_SSID);
        wifiApEnabled = true;
    }

    if ((profile.radioMask & RADIO_WIFI_SCAN) != 0)
    {
        WiFi.scanDelete();
        WiFi.scanNetworks(true, true, false, 120);
        wifiScanEnabled = true;
    }

    if ((profile.radioMask & RADIO_BLE) != 0)
    {
        if (!bleInitialized)
        {
            bleKeyboard.begin();
            bleInitialized = true;
        }
        NimBLEDevice::startAdvertising();
        bleAdvertising = true;
    }
}

void BatteryDischargeController::disableWirelessLoad()
{
    if (wifiScanEnabled)
    {
        WiFi.scanDelete();
        wifiScanEnabled = false;
    }

    if (wifiApEnabled)
    {
        WiFi.softAPdisconnect(true);
        wifiApEnabled = false;
    }

    if (wifiEnabled)
    {
        WiFi.disconnect(true, true);
        WiFi.mode(WIFI_OFF);
        wifiEnabled = false;
    }

    if (bleInitialized && bleAdvertising)
    {
        NimBLEDevice::stopAdvertising();
        bleAdvertising = false;
    }
}

void BatteryDischargeController::updateWirelessLoad()
{
    const LoadProfile &profile = LOAD_PROFILES[selectedProfileIndex];

    if ((profile.radioMask & RADIO_BLE) != 0 && bleInitialized)
    {
        bleKeyboard.setBatteryLevel(getBatteryLevel());
        if (!bleAdvertising)
        {
            NimBLEDevice::startAdvertising();
            bleAdvertising = true;
        }
    }

    if ((profile.radioMask & RADIO_WIFI_SCAN) != 0)
    {
        const int16_t state = WiFi.scanComplete();
        if (state >= 0)
        {
            WiFi.scanDelete();
            WiFi.scanNetworks(true, true, false, 120);
        }
        else if (state == WIFI_SCAN_FAILED && millis() - lastSampleAt >= WIFI_SCAN_RESTART_MS)
        {
            WiFi.scanDelete();
            WiFi.scanNetworks(true, true, false, 120);
        }
    }
}

bool BatteryDischargeController::openLogFile(const LoadProfile &profile)
{
    if (!SD.exists(LOG_DIRECTORY) && !SD.mkdir(LOG_DIRECTORY))
    {
        return false;
    }

    for (uint16_t index = 1; index < 10000; ++index)
    {
        String path = String(LOG_DIRECTORY) + "/" + profile.name + "_" + twoDigit(index / 100) + twoDigit(index % 100) + ".csv";
        if (!SD.exists(path))
        {
            logFile = SD.open(path, FILE_WRITE);
            if (logFile)
            {
                logPath = path.c_str();
                return true;
            }
            return false;
        }
    }
    return false;
}

bool BatteryDischargeController::writeHeader(const LoadProfile &profile)
{
    if (!logFile)
    {
        return false;
    }

    logFile.printf("# profile=%s,desc=%s,est_current_ma=%u,interval_ms=%u,stop_v=%.3f,flush_v=%.3f\n",
                   profile.name,
                   profile.description,
                   profile.estimatedCurrentMa,
                   profile.sampleIntervalMs,
                   profile.stopVoltage,
                   profile.flushVoltage);
    logFile.println("sample,elapsed_ms,voltage_precise,voltage_filtered");
    flushLog();
    return true;
}

void BatteryDischargeController::sampleNow(bool forceFlush)
{
    if (!running || !logFile)
    {
        return;
    }

    const LoadProfile &profile = LOAD_PROFILES[selectedProfileIndex];
    const unsigned long elapsed = getElapsedMs();
    lastPreciseVoltage = getBatteryVoltagePrecise(32);
    lastFilteredVoltage = getBatteryVoltage();
    minVoltage = sampleCount == 0 ? lastPreciseVoltage : min(minVoltage, lastPreciseVoltage);
    maxVoltage = sampleCount == 0 ? lastPreciseVoltage : max(maxVoltage, lastPreciseVoltage);
    pushGraphSample(lastPreciseVoltage);

    logFile.printf("%lu,%lu,%.4f,%.4f\n",
                   static_cast<unsigned long>(sampleCount),
                   elapsed,
                   lastPreciseVoltage,
                   lastFilteredVoltage);
    sampleCount++;
    lastSampleAt = millis();

    if (forceFlush || sampleCount <= 10 || sampleCount % 10 == 0)
    {
        flushLog();
    }

    if (lastPreciseVoltage <= profile.flushVoltage)
    {
        nearCutoff = true;
        flushLog();
    }

    if (lastPreciseVoltage <= profile.stopVoltage)
    {
        stop("Cutoff reached");
    }
}

void BatteryDischargeController::flushLog()
{
    if (!logFile)
    {
        return;
    }

    logFile.flush();
    lastFlushAt = millis();
}

void BatteryDischargeController::closeLog()
{
    if (logFile)
    {
        logFile.close();
    }
}

void BatteryDischargeController::pushGraphSample(float voltage)
{
    if (graphCount < GRAPH_CAPACITY)
    {
        graphSamples[graphCount++] = voltage;
        return;
    }

    graphSamples[graphHead] = voltage;
    graphHead = (graphHead + 1) % GRAPH_CAPACITY;
}

void BatteryDischargeController::setStatusMessage(const char *message)
{
    statusMessage = message == nullptr ? "" : message;
}

BatteryDischargeUi::BatteryDischargeUi()
    : UIElement(0, 0, WIDTH, HEIGHT)
{
    formatBuffer[0] = '\0';
}

void BatteryDischargeUi::activate()
{
    currentElement = this;
}

void BatteryDischargeUi::init()
{
    controller.init();
}

void BatteryDischargeUi::update()
{
    handleInput();
    controller.update();
    draw();
}

void BatteryDischargeUi::draw()
{
    u8g2.setFont(u8g2_font_profont10_mf);
    if (controller.isRunning())
    {
        drawRunScreen();
        return;
    }

    drawProfileMenu();
}

void BatteryDischargeUi::handleInput()
{
    const char command = readCommandKey();
    if (command == '\0')
    {
        return;
    }

    if (controller.isRunning())
    {
        if (command == 's')
        {
            controller.stop("Stopped by user");
        }
        return;
    }

    if (command == 'u')
    {
        controller.moveSelection(-1);
    }
    else if (command == 'd')
    {
        controller.moveSelection(1);
    }
    else if (command == 'e')
    {
        controller.startSelectedProfile();
    }
    else if (command == 'i'){
        updateFromFS(SD, "/main.bin");
    }
}

void BatteryDischargeUi::drawProfileMenu()
{
    const LoadProfile &profile = controller.getSelectedProfile();

    u8g2.drawStr(4, 8, "Battery discharge");
    u8g2.drawStr(4, 18, ("Profile: " + std::string(profile.name)).c_str());
    u8g2.drawStr(4, 28, ("Load: " + std::to_string(profile.estimatedCurrentMa) + "mA").c_str());
    u8g2.drawStr(4, 38, ("Sample: " + std::to_string(profile.sampleIntervalMs) + "ms").c_str());
    u8g2.drawStr(4, 48, ("Stop V: " + std::string(formatVoltage(profile.stopVoltage))).c_str());
    u8g2.drawStr(4, 58, "8/2 sel 5 start h stop");

    u8g2.drawStr(104, 18, ("SD: " + std::string(sdAvailable ? "OK" : "FAIL")).c_str());
    u8g2.drawStr(104, 28, ("Vnow: " + std::string(formatVoltage(controller.getLastPreciseVoltage()))).c_str());
    u8g2.drawStr(104, 38, profile.description);
    u8g2.drawStr(104, 48, controller.getStatusMessage());
    const std::string logLine = controller.getLogPath()[0] == '\0'
                                    ? "Log: pending"
                                    : std::string("Last: ") + controller.getLogPath();
    u8g2.drawStr(104, 58, logLine.substr(0, 25).c_str());
}

void BatteryDischargeUi::drawRunScreen()
{
    const LoadProfile &profile = controller.getSelectedProfile();
    const unsigned long elapsedMs = controller.getElapsedMs();
    const unsigned long elapsedSec = elapsedMs / 1000;
    const unsigned long minutes = elapsedSec / 60;
    const unsigned long seconds = elapsedSec % 60;

    u8g2.drawStr(4, 8, ("RUN " + std::string(profile.name)).c_str());
    u8g2.drawStr(62, 8, ("V:" + std::string(formatVoltage(controller.getLastPreciseVoltage()))).c_str());
    u8g2.drawStr(124, 8, ("Min:" + std::string(formatVoltage(controller.getMinVoltage()))).c_str());
    u8g2.drawStr(186, 8, ("Max:" + std::string(formatVoltage(controller.getMaxVoltage()))).c_str());

    char timeBuffer[20];
    snprintf(timeBuffer, sizeof(timeBuffer), "T:%02lu:%02lu", minutes, seconds);
    u8g2.drawStr(4, 18, timeBuffer);
    u8g2.drawStr(62, 18, ("I~" + std::to_string(profile.estimatedCurrentMa) + "mA").c_str());
    u8g2.drawStr(124, 18, ("N:" + std::to_string(controller.getSampleCount())).c_str());
    u8g2.drawStr(186, 18, controller.isNearCutoff() ? "FLUSH" : "RUN");

    drawGraph(4, 24, 248, 28);

    const std::string statusLine = std::string("stop@") + formatVoltage(profile.stopVoltage) + "  h stop  " + controller.getStatusMessage();
    u8g2.drawStr(4, 60, statusLine.substr(0, 42).c_str());
}

void BatteryDischargeUi::drawGraph(int x, int y, int width, int height)
{
    u8g2.drawFrame(x, y, width, height);

    const int count = controller.getGraphSampleCount();
    if (count <= 1)
    {
        return;
    }

    const float minV = controller.getMinVoltage();
    float maxV = controller.getMaxVoltage();
    if (maxV - minV < 0.05f)
    {
        maxV = minV + 0.05f;
    }

    for (int i = 1; i < count; ++i)
    {
        const float previous = controller.getGraphSample(i - 1);
        const float current = controller.getGraphSample(i);
        const int x0 = x + 1 + ((i - 1) * (width - 3)) / (count - 1);
        const int x1 = x + 1 + (i * (width - 3)) / (count - 1);
        const int y0 = y + height - 2 - static_cast<int>(((previous - minV) / (maxV - minV)) * (height - 3));
        const int y1 = y + height - 2 - static_cast<int>(((current - minV) / (maxV - minV)) * (height - 3));
        u8g2.drawLine(x0, y0, x1, y1);
    }
}

char BatteryDischargeUi::readCommandKey() const
{
    const std::pair<int, int> changedKey = kb.getRisingEdgeKey();
    if (changedKey.first < 0)
    {
        return '\0';
    }

    const char key = keys[changedKey.first][changedKey.second];
    if (key == '8')
    {
        return 'u';
    }
    if (key == '2')
    {
        return 'd';
    }
    if (key == '5' || key == 'g')
    {
        return 'e';
    }
    if (key == 'h')
    {
        return 's';
    }
    if (key == 'i')
    {
        return 'i';
    }
    return '\0';
}

const char *BatteryDischargeUi::formatVoltage(float voltage, uint8_t decimals)
{
    snprintf(formatBuffer, sizeof(formatBuffer), "%.*fV", decimals, voltage);
    return formatBuffer;
}
