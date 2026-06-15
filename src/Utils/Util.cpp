#include "Util.h"
#include <esp32-hal-adc.h>
#include <Update.h>

bool sdAvailable = false;
U8G2_SSD1322_NHD_256X64_F_4W_HW_SPI u8g2(U8G2_R0, SPI_CS, SPI_DC, SPI_RESET);
BleKeyboard bleKeyboard("SCI-CALC", "SHAP", 100);

bool sample = false;
byte ROW_MISO[ROWCNT] = {33, 32, 35, 34, 39};
byte COL_MOSI[COLCNT] = {13, 12, 14, 27, 26, 25};

bool HIDE_SIDEBAR = false;
bool SHOW_BATTERY_PERCENTAGE = false;

char keys[ROWCNT][COLCNT] = {
    {'i', '/', '*', '-', 'a', 'b'},
    {'7', '8', '9', '+', 'c', 'd'},
    {'4', '5', '6', '^', 'e', 'f'},
    {'1', '2', '3', 'e', 'g', 'h'},
    {'0', '.', 'f', 'd', 'i', 'j'}};

// Animation settings
AnimationType menuScroll = BOUNCE;
AnimationType cursorScroll = LINEAR;
AnimationType menuEntry = BOUNCE;
AnimationType sliderMove = BOUNCE;

std::string getKeyString(uint16_t x)
{
    switch (x)
    {
    case KEY_UP_ARROW:
        return "UP";
    case KEY_DOWN_ARROW:
        return "DOWN";
    case KEY_LEFT_ARROW:
        return "LEFT";
    case KEY_RIGHT_ARROW:
        return "RIGHT";
    case KEY_BACKSPACE:
        return "BKSP";
    case KEY_TAB:
        return "TAB";
    case KEY_RETURN:
        return "ENTER";
    case KEY_ESC:
        return "ESC";
    case KEY_INSERT:
        return "INS";
    case KEY_PRTSC:
        return "PRTSC";
    case KEY_DELETE:
        return "DEL";
    case KEY_PAGE_UP:
        return "PG UP";
    case KEY_PAGE_DOWN:
        return "PG DN";
    case KEY_HOME:
        return "HOME";
    case KEY_END:
        return "END";
    case KEY_CAPS_LOCK:
        return "CAPS LK";
    case KEY_F1:
        return "F1";
    case KEY_F2:
        return "F2";
    case KEY_F3:
        return "F3";
    case KEY_F4:
        return "F4";
    case KEY_F5:
        return "F5";
    case KEY_F6:
        return "F6";
    case KEY_F7:
        return "F7";
    case KEY_F8:
        return "F8";
    case KEY_F9:
        return "F9";
    case KEY_F10:
        return "F10";
    case KEY_F11:
        return "F11";
    case KEY_F12:
        return "F12";
    case KEY_F13:
        return "F13";
    case KEY_F14:
        return "F14";
    case KEY_F15:
        return "F15";
    case KEY_F16:
        return "F16";
    case KEY_F17:
        return "F17";
    case KEY_F18:
        return "F18";
    case KEY_F19:
        return "F19";
    case KEY_F20:
        return "F20";
    case KEY_F21:
        return "F21";
    case KEY_F22:
        return "F22";
    case KEY_F23:
        return "F23";
    case KEY_F24:
        return "F24";
    default:
        std::string res(1, char(x));
        return res;
    }
}

std::string numToStr(long double x)
{
    float tmp = float(x);
    std::ostringstream ss;
    ss.precision(6);
    ss << tmp;

    return ss.str();
}
const int ADC_PIN = 36;
const uint8_t ADC_SAMPLE_COUNT = 24;
float filtered_voltage = -1.0;
const float ALPHA = 0.15f;
const float BATTERY_DIVIDER_RATIO = 2.0f;

// Two-point linear calibration:
// raw 2.30V -> true 2.80V
// raw 3.50V -> true 4.20V
// Adjust these four values if you collect better multimeter references.
const float BATTERY_CALIBRATION_RAW_LOW = 2.30f;
const float BATTERY_CALIBRATION_TRUE_LOW = 2.80f;
const float BATTERY_CALIBRATION_RAW_HIGH = 3.50f;
const float BATTERY_CALIBRATION_TRUE_HIGH = 4.00f;

float calibrateBatteryVoltage(float rawVoltage)
{
    const float rawSpan = BATTERY_CALIBRATION_RAW_HIGH - BATTERY_CALIBRATION_RAW_LOW;
    if (fabsf(rawSpan) < 0.001f)
    {
        return rawVoltage;
    }

    const float scale = (BATTERY_CALIBRATION_TRUE_HIGH - BATTERY_CALIBRATION_TRUE_LOW) / rawSpan;
    const float offset = BATTERY_CALIBRATION_TRUE_LOW - (BATTERY_CALIBRATION_RAW_LOW * scale);
    return (rawVoltage * scale) + offset;
}

void initBatteryAdc()
{
    pinMode(ADC_PIN, INPUT);
    analogReadResolution(12);
    analogSetPinAttenuation(ADC_PIN, ADC_11db);
    analogSetWidth(12);
    resetBatteryVoltageFilter();
}

void resetBatteryVoltageFilter()
{
    filtered_voltage = -1.0f;
}

float getBatteryVoltageRaw(uint8_t sampleCount)
{
    if (sampleCount == 0)
    {
        sampleCount = 1;
    }

    uint16_t minMv = UINT16_MAX;
    uint16_t maxMv = 0;
    uint32_t totalMv = 0;

    for (uint8_t i = 0; i < sampleCount; ++i)
    {
        const uint16_t currentMv = analogReadMilliVolts(ADC_PIN);
        totalMv += currentMv;
        if (currentMv < minMv)
        {
            minMv = currentMv;
        }
        if (currentMv > maxMv)
        {
            maxMv = currentMv;
        }
    }

    if (sampleCount > 2)
    {
        totalMv -= minMv;
        totalMv -= maxMv;
        sampleCount -= 2;
    }

    const float adcVoltage = static_cast<float>(totalMv) / static_cast<float>(sampleCount) / 1000.0f;
    return adcVoltage * BATTERY_DIVIDER_RATIO;
}

float getBatteryVoltagePrecise(uint8_t sampleCount)
{
    return calibrateBatteryVoltage(getBatteryVoltageRaw(sampleCount));
}

float getBatteryVoltage()
{
    const float current_voltage = getBatteryVoltagePrecise(ADC_SAMPLE_COUNT);

    if (filtered_voltage < 0.0f)
    {
        filtered_voltage = current_voltage;
    }
    else
    {
        filtered_voltage = (ALPHA * current_voltage) + ((1.0f - ALPHA) * filtered_voltage);
    }

    return filtered_voltage;
}

uint8_t getBatteryLevel()
{
    float voltage = getBatteryVoltage();
    float BATTERY_FULL_VOLTAGE = 4.3;
    float BATTERY_EMPTY_VOLTAGE = 2.8;

    if (voltage > BATTERY_FULL_VOLTAGE)
    {
        voltage = BATTERY_FULL_VOLTAGE;
    }
    else if (voltage < BATTERY_EMPTY_VOLTAGE)
    {
        voltage = BATTERY_EMPTY_VOLTAGE;
    }

    float percentage = (voltage - BATTERY_EMPTY_VOLTAGE) / (BATTERY_FULL_VOLTAGE - BATTERY_EMPTY_VOLTAGE) * 100;
    return (uint8_t)percentage;
}

std::string getBatteryPercentageStr()
{
    float voltage = getBatteryVoltage();
    float BATTERY_MAX_VOLTAGE = 4.3;
    float BATTERY_FULL_VOLTAGE = 3.7;
    float BATTERY_EMPTY_VOLTAGE = 2.8;

    if (voltage >= BATTERY_FULL_VOLTAGE)
    {
        return "CHG";
    }

    if (voltage > BATTERY_FULL_VOLTAGE)
    {
        voltage = BATTERY_FULL_VOLTAGE;
    }
    else if (voltage < BATTERY_EMPTY_VOLTAGE)
    {
        voltage = BATTERY_EMPTY_VOLTAGE;
    }

    float percentage = (voltage - BATTERY_EMPTY_VOLTAGE) / (BATTERY_FULL_VOLTAGE - BATTERY_EMPTY_VOLTAGE) * 100;
    return (std::to_string(percentage) + "%");
}


void performUpdate(Stream &updateSource, size_t updateSize) {
    if (Update.begin(updateSize)) {      
        size_t written = Update.writeStream(updateSource);
        if (written == updateSize) {
            Serial.println("Written : " + String(written) + " successfully");
        }
        else {
            Serial.println("Written only : " + String(written) + "/" + String(updateSize) + ". Retry?");
        }
        if (Update.end()) {
            Serial.println("OTA done!");
            if (Update.isFinished()) {
                Serial.println("Update successfully completed. Rebooting.");
            }
            else {
                Serial.println("Update not finished? Something went wrong!");
            }
        }
        else {
            Serial.println("Error Occurred. Error #: " + String(Update.getError()));
        }

    }
    else {
        Serial.println("Not enough space to begin OTA");
    }
}

// check given FS for valid update.bin and perform update if available
void updateFromFS(fs::FS &fs, std::string path) {
    u8g2.clearBuffer();
    u8g2.sendBuffer();
    u8g2.drawButtonUTF8(128, 32, U8G2_BTN_HCENTER|U8G2_BTN_BW1, 34,  2,  3, ("writing " + path + " to ROM...").c_str());
    
    u8g2.sendBuffer();

    File updateBin = fs.open(path.c_str());
    if (updateBin) {
        if(updateBin.isDirectory()){
            Serial.println(("Error, " + path + " is not a file").c_str());
            updateBin.close();
            return;
        }

        size_t updateSize = updateBin.size();

        if (updateSize > 0) {
            Serial.println("Try to start update");
            performUpdate(updateBin, updateSize);
        }
        else {
            Serial.println("Error, file is empty");
        }

        updateBin.close();
    
        // whe finished remove the binary from sd card to indicate end of the process
        //fs.remove("/update.bin");      
    }
    else {
        Serial.println("Could not load update.bin from sd root");
    }
}
