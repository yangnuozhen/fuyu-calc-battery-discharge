
#include "Animation/Animation.h"
#include "BatteryDischargeTest.h"
#include "Sidebar.h"
#include "UIElements/UIElement.h"
#include "Utils/Keyboard.h"
#include "Utils/Util.h"

Keyboard kb;

UIElement *currentElement = nullptr;
BatteryDischargeUi batteryDischargeUi;

void appInit()
{
    u8g2.begin();
    u8g2.setFontMode(0);
    Serial.begin(115200);
    u8g2.setFont(u8g2_font_profont10_mf);
    u8g2.setFontPosCenter();
    u8g2.setFontMode(1);
    u8g2.enableUTF8Print();
    HIDE_SIDEBAR = true;

    Serial.begin(115200);
    if (SD.begin(4))
    {
        uint8_t cardType = SD.cardType();
        if (cardType == CARD_NONE)
        {
            Serial.println("No SD_MMC card attached");
        }
        else
        {
            Serial.println("SD Card init success.");
            sdAvailable = true;
        }
    }

    initBatteryAdc();
}

void setup()
{
    appInit();
    kb.init();
    currentElement = &batteryDischargeUi;
    currentElement->init();
    u8g2.clearBuffer();
    currentElement->activate();
}

void loop()
{
    animateAll();
    u8g2.clearBuffer();
    kb.update();
    drawSidebar();
    currentElement->update();
    updateTmp();
    u8g2.sendBuffer();
}
