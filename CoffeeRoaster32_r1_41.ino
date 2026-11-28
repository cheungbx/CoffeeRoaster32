// ESP32 Auto Coffee Bean Roaster 

// 1. Core Arduino and ESP32 Network includes MUST go first
#include <Arduino.h>
#include <WiFi.h>          
#include <EEPROM.h> 
#include <ESP32Servo.h>    // ESP32 hardware PWM timer-compatible servo library
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include "esp_mac.h"       // Native ESP-IDF hardware register library for eFuse MAC extraction
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_MAX31865.h> //for pt100 temperature sensor
#include <SPIFFS.h>        // Flash File System for logging

const String RELEASE_VERSION = "1.41"; // INCREMENTED: Release version bump

/*
Important (RTD Jumper Settings) on MAX31865 to connect to a 3-wire Temperature Sensor pt100 
Ensure the solder jumpers on your MAX31865 breakout board match the physical PT100 probe you are using:
For a 3-wire PT100 probe (most common for roasters): Cut the 24 Wire trace, solder the 3 Wire jumper closed, and solder the 2/3 Wire jumper closed.
For a 2-wire / 4-wire PT100 probe: Configure the jumpers according to your manufacturer's breakout schematic.

Screw Terminal  Connection
F+              Matched Wire 1 (e.g., Blue)
RTD+            Matched Wire 2 (e.g., Blue)
RTD-            Unmatched Wire (e.g., Red)
F-              Leave empty (The on-board jumpers handle bridging this)

Wiring Reference Table

Peripheral    Pin     ESP32   Target Pin Pin Function / Notes
Kill Switch           GPIO 4  When pressed go to cool down mode immediately.
MAX31865      VCC/VIN 3.3V    Power (3.3V logic)
MAX31865      GND     GND     Ground Reference
MAX31865      CLK     GPIO 14 Hardware SPI Clock (CLK)
MAX31865      SDO     GPIO 12 Hardware SPI Master In Slave Out (MISO)
MAX31865      SDI     GPIO 13 Hardware SPI Master Out Slave In (MOSI)
MAX31865      CS      GPIO 15 Hardware SPI Chip Select (CS)
MAX31865      RDY     NC      No need to connect, it pulls low when temperature data is ready for collection. Adafruit library handles polling directly over SPI.

OLED SSD1306
SSD1306       VCC     3.3V    Power (3.3V)
SSD1306       GND     GND     Ground Reference
SSD1306       SCL     GPIO 22 Custom I2C Clock Line
SSD1306       SDA     GPIO 26 Custom I2C Data Line
Killswitch    K4      GPIO 4

Servo's       Brown   GND
servo's       Red     3.3V
Servo's       Orange  Singal

SN74HCT245N is a 20-pin octal bus transceiver for 3V to 5V or 5V to 3V
          +---U---+
   DIR  1 |       | 20  VCC
    A0  2 |       | 19  OE (Active Low)
    A1  3 |       | 18  B0
    A2  4 |       | 17  B1
    A3  5 |       | 16  B2
    A4  6 |       | 15  B3
    A5  7 |       | 14  B4
    A6  8 |       | 13  B5
    A7  9 |       | 12  B6
   GND 10 |       | 11  B7
          +-------+

Pin Descriptions
Pin# Name  Type     Function
1     DIR   Input   Direction Control: 
                    • HIGH: Data flows from A to B 
                    • LOW: Data flows from B to A
                    For this project, connect to Low for data flows from B (ESP32) to A (Coffee Roasting Machine).
2–9   A0–A7 I/O     A Bus Data Lines (Channels 1 through 8)
10    GND   Power   Ground (0 V)
11–18 B7–B0 I/O     B Bus Data Lines (Pin 11 is B7, counting up to Pin 18 as B0)
19    OE    Input   Output Enable (Active Low):
                    • LOW: Outputs enabled (normal operation for this project)
                    • HIGH: High-impedance (Z) state (buses isolated)
20    VCC   Power   Connect to 5V

Quick Function Table
OE (Pin 19)   DIR (Pin 1)   Operation
L             L             B data to A bus  (set up like this for this project)
L             H             A data to B bus 
H             X             Isolation (both A and B are High-Z)

(Tip: Tie any unused input pins, including unused A/B channels when configured as inputs, to VCC or GND so they don't float.)

SN74HCT245N   ESP32  
B0            GPIO 25       TemperaturePin Rotary Encoder
B1            GPIO 16       TemperatureAPin Rotary Encoder Quadrature Signal
B2            GPIO 23       TimePin Rotry Encoder
B3            GPIO 17       TimeAPin Rotary Encoder Quadrature Signal
B4            GPIO 18       OnOffPin
B5            GPIO 19       FanPin 

2x6 Male layout
-------
FDB97531
ECA86420
---[]---

2x6 Male      SN74HCT245N   Coffee Roasting Machine 
Pin 0                       GND
Pin 1                       5V
Pin 2         A0            TemperaturePin Rotary Encoder
Pin 3         A1            TemperatureAPin Rotary Encoder Quadrature Signal
Pin 4         A2            TimePin Rotry Encoder
Pin 5         A3            TimeAPin Rotary Encoder Quadrature Signal
Pin 6         A4            OnOffPin
Pin 7         A5            FanPin 
*/

// 2. Add explicit type mapping for legacy libraries to avoid core breakages
typedef uint8_t u8_t;
typedef uint16_t u16_t;
typedef uint32_t u32_t;
typedef int32_t s32_t;

// 3. Temporarily silence unused parameter warnings inside the third-party stack
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include <AsyncTCP.h>      
#include <ESPAsyncWebServer.h>
#pragma GCC diagnostic pop 

// --- Configuration Flags ---
const int DebugLevel = 2; // 1 - summary, 2 - detail. 3 - show wifi password.
const bool ServoMode = false; // Release 1.37: Set to false to drive roasting machine via digital IO directly

// --- ESP32 Hardware Pins ---
const int TemperaturePin  = 25; 
const int TemperatureAPin = 16; // GPIO assigned for Temperature Quadrature Signal
const int TimePin         = 23; 
const int TimeAPin        = 17; // GPIO assigned for Time Quadrature Signal
const int OnOffPin        = 18; 
const int FanPin          = 19; 

const int pressTime      = 300;
const int afterPressTime = 300;

// --- MAX31865 PT100 Hardware Configuration  ---
#define HSPI_SCLK 14
#define HSPI_MISO 12
#define HSPI_MOSI 13
#define HSPI_CS   15

#define RREF          430.0f  
#define RNOMINAL      100.0f  

SPIClass hspiBus(HSPI);
Adafruit_MAX31865 thermo = Adafruit_MAX31865(HSPI_CS, &hspiBus);

// --- SSD1306 I2C OLED Configuration (Release 1.26) ---
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
const int OLED_SDA = 26; 
const int OLED_SCL = 22;

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

// --- Servo Instances ---
Servo ServoTemperature;
Servo ServoTime;
Servo ServoOnOff;
Servo ServoFan;

// --- Kill Switch Configuration (Release 1.33) ---
const int KillSwitchPin = 4;
volatile bool killSwitchPressed = false;
bool awaitingCoolDownConfirm = false;
unsigned long killSwitchPromptTime = 0; 

// Servo Durations 
int FanAngle = 45;
int OnOffAngle = 50;
int minimumTimeDuration = 6000; 
int maximumTimeDuration = 1500;
float ratio150C = 45;
float ratio160C = 43;
float ratio170C = 43;
float ratio180C = 43;
float ratio190C = 43;
float ratio200C = 41;
float ratio210C = 41;
float ratio220C = 41;
float ratio230C = 41;
float ratio240C = 45;

// --- RoR Calculation Variables ---
float currentRoR = 0.00;
float lastRorTemp = 0.00;
unsigned long lastRorTime = 0;
// --- Global Rolling RoR Tracking Variables ---
const int ROR_SAMPLES = 6;              // 6 samples * 10s = 60s history window
float tempHistory[ROR_SAMPLES];         // Rolling temperature buffer
int rorIndex = 0;                       // Current circular buffer position
bool historyFull = false;               // Flag when 60s history is populated

// --- Charting & Flash Excel Storage Variables ---
unsigned long roastStartTime = 0;
unsigned long lastLogTime = 0;

// --- AP Default Fallback Configuration ---
const char* defaultPassword = "99819872"; 
String apSsid = "";

String clientSsid = "";
String clientPassword = "";

AsyncWebServer server(80);

// --- Engine States ---
enum EngineState { WIFI_CONFIG_AP, MENU_SELECTION, Roasting, Cooldown, Done };
EngineState currentState = MENU_SELECTION;

enum OpModeOption { MODE_NONE = 0, MODE_STANDALONE = 1, MODE_WIFI = 2 };
OpModeOption operationMode = MODE_WIFI; 

bool isPaused = false;

// --- Roasting Data Structs ---
struct RoastingInstruction {
  unsigned long timeInSeconds;
  int temperature;
  int fanSpeed;
};

String beanName = "Default Arabica";
RoastingInstruction instructions[10];
int instructionCount = 0;
String rawProfileInput = "";

String syntaxErrorMsg = "";
bool hasSyntaxError = false;
bool isConfirmed = false;

// --- Automation State Tracking ---
int currentInstructionIdx = -1;
unsigned long stepTimer = 0;
unsigned long stepDuration = 0;
int currentRemainingTimeSec = 0;
int totalRemainingTimeSec = 0;

int lastTemperature = 230; 
int lastFanSpeed = 3;      

EngineState lastLoggedState = MENU_SELECTION;
int lastInstructionLogged = -1;

// --- EEPROM Layout Address Mapping ---
const int EEPROM_SIZE       = 1024;
const int ADDR_OP_MODE      = 0;  
const int ADDR_WIFI_MARKER  = 1;
const int ADDR_WIFI_SSID    = 2;   
const int ADDR_WIFI_PASS    = 34;

// Servo parameters layout (ADDR 100 to 199)
const int ADDR_SERVO_MARKER = 100; // 1 byte (0xDD)
const int ADDR_ONOFF_ANGLE  = 101; 
const int ADDR_FAN_ANGLE    = 105; 
const int ADDR_MIN_DURATION = 109; 
const int ADDR_MAX_DURATION = 113; 
const int ADDR_RATIO_150C   = 117; 
const int ADDR_RATIO_160C   = 121; 
const int ADDR_RATIO_170C   = 125; 
const int ADDR_RATIO_180C   = 129; 
const int ADDR_RATIO_190C   = 133; 
const int ADDR_RATIO_200C   = 137; 
const int ADDR_RATIO_210C   = 141; 
const int ADDR_RATIO_220C   = 145; 
const int ADDR_RATIO_230C   = 149; 
const int ADDR_RATIO_240C   = 153; 

// Roasting Profile layout (ADDR 200+)
const int ADDR_PROFILE_MARKER = 200;
const int ADDR_PROFILE_TEXT   = 201;

const uint8_t VALID_WIFI_MAGIC    = 0xBB;
const uint8_t VALID_PROFILE_MAGIC = 0xCC;
const uint8_t VALID_SERVO_MAGIC   = 0xDD;

// --- State Tracking for Page Navigation ---
bool inServoSetupMode = false;

// --- Asynchronous Test Routine Execution Triggers ---
volatile bool triggerTestOnOff = false;
volatile bool triggerTestFan   = false;
volatile bool triggerTestMin   = false;
volatile bool triggerTestMax   = false;
volatile bool triggerTestTemp  = false;

int testTempTarget = 150;
float testTempValue = 0.0;
int testServoVal = 0;

// --- Asynchronous Web Event Action Flags ---
volatile bool triggerRun = false;
volatile bool triggerPause = false;
volatile bool triggerReset = false;
volatile bool triggerEraseAll = false;
volatile bool triggerSaveConfig = false;
volatile bool triggerSwitchMode = false;
volatile bool triggerWebCooldown = false;
OpModeOption targetSwitchMode = MODE_WIFI;

volatile bool triggerHardwareSync = false;
volatile bool syncTimeFlag = false;
volatile bool syncTempFlag = false;
volatile bool syncFanFlag = false;
int targetSyncTemp = 230;
int targetSyncFan = 3;

String pendingSsid = "";
String pendingPassword = "";
OpModeOption pendingOpMode = MODE_WIFI;

unsigned long lastOledUpdate = 0;
bool isConnectingNetwork = false;

// --- Forward Declarations ---
String getFormattedTime(int totalSeconds);
void executeServoPress(Servo &srv, int degree);
void executeDigitalPress(int pin);
void adjustTemperature(int targetTemp);
void AdjustTemperatureDigital(int targetTemperature);
void adjustFanSpeed(int targetSpeed);
void setMaximumTime();
void setMinimumTime();
void parseProfile(String input);
void saveProfileToEEPROM();
void updateOledDisplay();
void calculateRoR();
void eraseRoastLogFile();
void logRoastDataPoint();
void triggerImmediateCooldown();

void IRAM_ATTR handleKillSwitch() {
  killSwitchPressed = true;
}

String getFormattedTime(int totalSeconds) {
  int minutes = totalSeconds / 60;
  int seconds = totalSeconds % 60;
  char buf[16];
  sprintf(buf, "%02d:%02d", minutes, seconds);
  return String(buf);
}

void computeDynamicAPProperties() {
  uint8_t mac[6];
  if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
    char macStr[7];
    snprintf(macStr, sizeof(macStr), "%02X%02X%02X", mac[3], mac[4], mac[5]);
    apSsid = "Bean" + String(macStr);
  } else {
    apSsid = "BeanXXXXXX";
  }
}

void saveServoSetupToEEPROM() {
  EEPROM.begin(EEPROM_SIZE);
  EEPROM.write(ADDR_SERVO_MARKER, VALID_SERVO_MAGIC);
  EEPROM.put(ADDR_ONOFF_ANGLE, OnOffAngle);
  EEPROM.put(ADDR_FAN_ANGLE, FanAngle);
  EEPROM.put(ADDR_MIN_DURATION, minimumTimeDuration);
  EEPROM.put(ADDR_MAX_DURATION, maximumTimeDuration);
  EEPROM.put(ADDR_RATIO_150C, ratio150C);
  EEPROM.put(ADDR_RATIO_160C, ratio160C);
  EEPROM.put(ADDR_RATIO_170C, ratio170C);
  EEPROM.put(ADDR_RATIO_180C, ratio180C);
  EEPROM.put(ADDR_RATIO_190C, ratio190C);
  EEPROM.put(ADDR_RATIO_200C, ratio200C);
  EEPROM.put(ADDR_RATIO_210C, ratio210C);
  EEPROM.put(ADDR_RATIO_220C, ratio220C);
  EEPROM.put(ADDR_RATIO_230C, ratio230C);
  EEPROM.put(ADDR_RATIO_240C, ratio240C);
  EEPROM.commit();
}

void loadServoSetupFromEEPROM() {
  EEPROM.begin(EEPROM_SIZE);
  if (EEPROM.read(ADDR_SERVO_MARKER) == VALID_SERVO_MAGIC) {
    EEPROM.get(ADDR_ONOFF_ANGLE, OnOffAngle);
    EEPROM.get(ADDR_FAN_ANGLE, FanAngle);
    EEPROM.get(ADDR_MIN_DURATION, minimumTimeDuration);
    EEPROM.get(ADDR_MAX_DURATION, maximumTimeDuration);
    EEPROM.get(ADDR_RATIO_150C, ratio150C);
    EEPROM.get(ADDR_RATIO_160C, ratio160C);
    EEPROM.get(ADDR_RATIO_170C, ratio170C);
    EEPROM.get(ADDR_RATIO_180C, ratio180C);
    EEPROM.get(ADDR_RATIO_190C, ratio190C);
    EEPROM.get(ADDR_RATIO_200C, ratio200C);
    EEPROM.get(ADDR_RATIO_210C, ratio210C);
    EEPROM.get(ADDR_RATIO_220C, ratio220C);
    EEPROM.get(ADDR_RATIO_230C, ratio230C);
    EEPROM.get(ADDR_RATIO_240C, ratio240C);
  } else {
    // Default Fallbacks
    OnOffAngle = 50;
    FanAngle = 45;
    minimumTimeDuration = 6000;
    maximumTimeDuration = 1500;
    ratio150C = 45.0f;
    ratio160C = 43.0f;
    ratio170C = 43.0f;
    ratio180C = 43.0f;
    ratio190C = 43.0f;
    ratio200C = 41.0f;
    ratio210C = 41.0f;
    ratio220C = 41.0f;
    ratio230C = 41.0f;
    ratio240C = 45.0f;
  }
}

// --- SPIFFS Excel Logger Routines ---
void eraseRoastLogFile() {
  if (SPIFFS.exists("/roast_log.xls")) {
    SPIFFS.remove("/roast_log.xls");
  }
  File f = SPIFFS.open("/roast_log.xls", FILE_WRITE);
  if (f) {
    f.println("Time\tTarget C\tStove C\tRoR C/min");
    f.close();
  }
}

void logRoastDataPoint() {
  File f = SPIFFS.open("/roast_log.xls", FILE_APPEND);
  if (f) {
    unsigned long elapsedSecs = (millis() - roastStartTime) / 1000UL;
    int targetTemp = (currentInstructionIdx >= 0 && currentInstructionIdx < instructionCount) ? instructions[currentInstructionIdx].temperature : 0;
    thermo.readRTD();
    float pt100Temp = thermo.temperature(RNOMINAL, RREF);
    if (isnan(pt100Temp)) pt100Temp = 0.0;

    f.printf("%s\t%d\t%.2f\t%.2f\n", getFormattedTime((int)elapsedSecs).c_str(), targetTemp, pt100Temp, currentRoR);
    f.close();
  }
}

// --- Digital and Servo Control Routines ---
void executeServoPress(Servo &srv, int degree) {
  srv.write(degree);
  delay(pressTime);
  srv.write(0);
  delay(afterPressTime);
}

void executeDigitalPress(int pin) {
  if (DebugLevel >= 1) {  
    Serial.printf("[%s] [Sequence] Digital Press Pin: %d \n", getFormattedTime(totalRemainingTimeSec).c_str(), pin);
  }   
  digitalWrite(pin, LOW);
  delay(200);
  digitalWrite(pin, HIGH);
  delay(200);
}

// Quadrature simulation logic helper
void simulateEncoderTurn(int pinLead, int pinLag, int nbrOfTicks) {
  if (DebugLevel >= 1) {  
    Serial.printf("[%s] [Sequence] Encoder Turn Lead Pin: %d, Lag Pin: %d, ticks: %d\n", getFormattedTime(totalRemainingTimeSec).c_str(), pinLead, pinLag, nbrOfTicks);
  }   
  if (nbrOfTicks == 0) return;
  int pa = (nbrOfTicks > 0) ? pinLead : pinLag;
  int pb = (nbrOfTicks < 0) ? pinLead : pinLag;
  
  for (int i = 0; i < abs(nbrOfTicks); i++) {
    digitalWrite(pa, LOW);
    delay(5);
    digitalWrite(pb, LOW);
    delay(5);
    digitalWrite(pa, HIGH);
    delay(5);
    digitalWrite(pb, HIGH);
    delay(5);

  }
}

void setMaximumTime() {
  if (ServoMode) {
    if (DebugLevel >= 1) {
      Serial.printf("[%s] [Hardware] Turning Time Servo Clockwise to Max (20 mins)\n", getFormattedTime(totalRemainingTimeSec).c_str());
    }
    ServoTime.write(180); 
    delay(maximumTimeDuration); 
    ServoTime.write(90); 
    delay(300);
  } else {
    if (DebugLevel >= 1) {
      Serial.printf("[%s] [Hardware] Simulating Time Encoder CW Max (120 ticks\n", getFormattedTime(totalRemainingTimeSec).c_str());
    }
    simulateEncoderTurn(TimePin, TimeAPin, 120);
  }
}

void setMinimumTime() {
  if (ServoMode) {
    if (DebugLevel >= 1) {
      Serial.printf("[%s] [Hardware] Turning Time Servo Anti-clockwise to Min (1 min)\n", getFormattedTime(totalRemainingTimeSec).c_str());
    }
    ServoTime.write(0); 
    delay(minimumTimeDuration); 
    ServoTime.write(90); 
    delay(300);
  } else {
    if (DebugLevel >= 1) {
      Serial.printf("[%s] [Hardware] Simulating Time Encoder CCW Min (-120 ticks)\n", getFormattedTime(totalRemainingTimeSec).c_str());
    }
    simulateEncoderTurn(TimePin, TimeAPin, -120);
  }
}

void AdjustTemperatureDigital(int targetTemperature) {
   simulateEncoderTurn (TemperaturePin, TemperatureAPin, targetTemperature - lastTemperature);
  lastTemperature = targetTemperature;
}

void adjustTemperature(int targetTemp) {
     if (DebugLevel >= 1) {
          Serial.printf("[%s] [Hardware] Adjust to targetTemp %dC from lastTemp %dC.\n", getFormattedTime(totalRemainingTimeSec).c_str(), targetTemp,  lastTemperature);
       }
 
  if (!ServoMode) {
    AdjustTemperatureDigital(targetTemp);
    return;
  }

  int baseTemperature;
  long duration;
  int diff;
  float ratio = 41.0f;

  if (targetTemp < 150) targetTemp = 150;
  if (targetTemp > 240) targetTemp = 240;
 
  if (lastTemperature == targetTemp) return;

  // First adjust to base Temperature from last temperature
  baseTemperature = (targetTemp < (150+240)/2 ) ? 150 : 240;
  diff = baseTemperature - lastTemperature;
  duration = abs(diff) * ( baseTemperature == 150 ? ratio150C : ratio240C);
  
  if (diff != 0) {
     if (DebugLevel >= 1) {
      Serial.printf("[%s] [Hardware] Adjust to baseTemp %dC from lastTemp %dC. Diff: %d. Running servo for %ld ms\n", getFormattedTime(totalRemainingTimeSec).c_str(), baseTemperature,  lastTemperature, diff, duration);
      }

    if (diff > 0) {
      ServoTemperature.write(180); // half speed 180 - 90/2.
    } else {
      ServoTemperature.write(0);  // half speed 90/2.
    }
    delay(duration);
    ServoTemperature.write(90);    
    delay(300);
  }
  
  // Then adjust from base Temperature to target Temperature for high precision
  diff = targetTemp - baseTemperature;

  if (diff != 0) {
    if (targetTemp >= 230) { ratio = ratio230C;
    } else if (targetTemp >= 220) { ratio = ratio220C;
    } else if (targetTemp >= 210) { ratio = ratio210C;
    } else if (targetTemp >= 200) { ratio = ratio200C;
    } else if (targetTemp >= 190) { ratio = ratio190C;
    } else if (targetTemp >= 180) { ratio = ratio180C;
    } else if (targetTemp >= 170) { ratio = ratio170C;
    } else if (targetTemp >= 160) { ratio = ratio160C;
    } else if (targetTemp >= 150) { ratio = ratio150C;
    }   

    duration = abs(diff) * ratio; 
    if (DebugLevel >= 1) {
      Serial.printf("[%s] [Hardware] Adjust Temp to %dC from baseTemp %dC. Diff: %d. Running servo for %ld ms\n", getFormattedTime(totalRemainingTimeSec).c_str(), targetTemp, baseTemperature,  diff, duration);
    }

    if (diff > 0) {
      ServoTemperature.write(180);
    } else {
      ServoTemperature.write(0);
    }
    
    delay(duration);
    ServoTemperature.write(90);    
  }  
  lastTemperature = targetTemp;
}

void adjustFanSpeed(int targetSpeed) {
  if (targetSpeed < 1) targetSpeed = 1;
  if (targetSpeed > 3) targetSpeed = 3;
  
  int presses = 0;
  if (targetSpeed > lastFanSpeed) {
    presses = targetSpeed - lastFanSpeed;
  } else if (targetSpeed < lastFanSpeed) {
    presses = (3 - lastFanSpeed) + targetSpeed;
  }
  
  if (presses > 0) {
    if (DebugLevel >= 1) {
      Serial.printf("[%s] [Hardware] Adjusting Fan from %d to %d requiring %d presses\n", getFormattedTime(totalRemainingTimeSec).c_str(), lastFanSpeed, targetSpeed, presses);
    }
    for (int i = 0; i < presses; i++) {
      if (ServoMode) {
        executeServoPress(ServoFan, FanAngle);
      } else {
        executeDigitalPress(FanPin);
      }
    }
  }
  lastFanSpeed = targetSpeed;
}

// Direct immediate execution logic for Kill Switch & Web Cooldown trigger
void triggerImmediateCooldown() {
  awaitingCoolDownConfirm = false;
  if (DebugLevel >= 1) {
    Serial.printf("[%s] [Cooldown Command] Bypassing remaining profile steps straight to Cooldown.\n", getFormattedTime(totalRemainingTimeSec).c_str());
  }
  
  if (ServoMode) executeServoPress(ServoOnOff, OnOffAngle); 
  else executeDigitalPress(OnOffPin);

  adjustTemperature(150); 
  setMinimumTime(); 
  currentState = Cooldown;
  
  stepTimer = millis();
  stepDuration = 5 * 60 * 1000UL;
  currentRemainingTimeSec = 5 * 60;
  totalRemainingTimeSec = currentRemainingTimeSec;
  updateOledDisplay();
}

// --- Dynamic Rate of Rise Calculation Engine ---
void calculateRoR() {
  unsigned long now = millis();

  // Execute sampling every 10 seconds (10,000 ms)
  if (now - lastRorTime >= 10000UL || lastRorTime == 0) {
    thermo.readRTD();
    float currentTemp = thermo.temperature(RNOMINAL, RREF);

    // Guard against invalid sensor reads
    if (isnan(currentTemp)) return;

    // 1. First-run initialization: fill buffer with initial reading
    if (lastRorTime == 0) {
      for (int i = 0; i < ROR_SAMPLES; i++) {
        tempHistory[i] = currentTemp;
      }
      lastRorTime = now;
      currentRoR = 0.00f;
      return;
    }

    // 2. Fetch the temperature recorded 60 seconds ago (oldest reading in buffer)
    float temp60SecsAgo = tempHistory[rorIndex];

    // 3. Overwrite oldest slot with current temperature & advance index
    tempHistory[rorIndex] = currentTemp;
    rorIndex = (rorIndex + 1) % ROR_SAMPLES;

    // Track if buffer has completed at least one full 60-second cycle
    if (rorIndex == 0) {
      historyFull = true;
    }

    // 4. Calculate RoR (°/min) using delta over the 60-second window
    if (historyFull) {
      float tempDiff = currentTemp - temp60SecsAgo;
      // RoR is normalized to 1 minute (°/min)
      currentRoR = tempDiff; 
    }

    lastRorTime = now;
  }
}

// --- Profile Parsing Utilities ---
void parseProfile(String input) {
  syntaxErrorMsg = "";
  hasSyntaxError = false;
  instructionCount = 0;
  
  input.replace("\r", "");
  int lineStart = 0;
  int lineIdx = 0;
  while (lineStart < (int)input.length() && instructionCount < 10) {
    int lineEnd = input.indexOf('\n', lineStart);
    if (lineEnd == -1) lineEnd = input.length();
    
    String line = input.substring(lineStart, lineEnd);
    line.trim();
    if (line.length() > 0) {
      if (lineIdx == 0) {
        beanName = line;
        if (beanName.length() > 50) {
          beanName = beanName.substring(0, 50);
        }
      } else {
        int firstSpace = line.indexOf(' ');
        if (firstSpace == -1) {
          hasSyntaxError = true;
          syntaxErrorMsg = "Syntax error on instruction line " + String(lineIdx) + ": Missing space delimiter.";
          return;
        }
        
        String timePart = line.substring(0, firstSpace);
        timePart.trim();
        int colon = timePart.indexOf(':');
        if (colon == -1) {
          hasSyntaxError = true;
          syntaxErrorMsg = "Syntax error on line " + String(lineIdx) + ": Time must use mm:ss format.";
          return;
        }
        
        int mins = timePart.substring(0, colon).toInt();
        int secs = timePart.substring(colon + 1).toInt();
        unsigned long totalSecs = (mins * 60) + secs;
        String remainingPart = line.substring(firstSpace + 1);
        remainingPart.trim();
        
        int cPos = remainingPart.indexOf('C');
        if (cPos == -1) {
          hasSyntaxError = true;
          syntaxErrorMsg = "Syntax error on line " + String(lineIdx) + ": Missing 'C' marker for Temperature.";
          return;
        }
        
        int tempVal = remainingPart.substring(0, cPos).toInt();
        if (tempVal < 150 || tempVal > 240) {
          hasSyntaxError = true;
          syntaxErrorMsg = "Error line " + String(lineIdx) + ": Temperature out of range (150C-240C).";
          return;
        }
        
        int fanVal = 3;
        int fPos = remainingPart.indexOf('F');
        if (fPos != -1) {
          int startFanIdx = cPos + 1;
          String fanPart = remainingPart.substring(startFanIdx, fPos);
          fanPart.trim();
          if (fanPart.length() > 0) {
            fanVal = fanPart.toInt();
          }
          if (fanVal < 1 || fanVal > 3) {
            hasSyntaxError = true;
            syntaxErrorMsg = "Error line " + String(lineIdx) + ": Fan speed must be 1, 2, or 3.";
            return;
          }
        }
        
        instructions[instructionCount].timeInSeconds = totalSecs;
        instructions[instructionCount].temperature = tempVal;
        instructions[instructionCount].fanSpeed = fanVal;
        instructionCount++;
      }
      lineIdx++;
    }
    lineStart = lineEnd + 1;
  }
  
  if (instructionCount == 0 && !hasSyntaxError) {
    hasSyntaxError = true;
    syntaxErrorMsg = "Profile input payload contains zero instruction maps.";
  }
}

void recalculateDynamicRemainingTime() {
  if (currentState == MENU_SELECTION) {
    totalRemainingTimeSec = 0;
    for (int i = 0; i < instructionCount; i++) {
      totalRemainingTimeSec += instructions[i].timeInSeconds;
    }
  } else if (currentState == Roasting) {
    int accum = currentRemainingTimeSec;
    for (int i = currentInstructionIdx + 1; i < instructionCount; i++) {
      accum += instructions[i].timeInSeconds;
    }
    totalRemainingTimeSec = accum;
  }
}

// --- EEPROM Interfacing Functions ---
void saveProfileToEEPROM() {
  EEPROM.write(ADDR_PROFILE_MARKER, VALID_PROFILE_MAGIC);
  int len = rawProfileInput.length();
  if (len > 800) len = 800; 
  
  for (int i = 0; i < len; i++) {
    EEPROM.write(ADDR_PROFILE_TEXT + i, rawProfileInput[i]);
  }
  EEPROM.write(ADDR_PROFILE_TEXT + len, 0); 
  EEPROM.commit();
}

void loadProfileFromEEPROM() {
  EEPROM.begin(EEPROM_SIZE);
  if (EEPROM.read(ADDR_PROFILE_MARKER) == VALID_PROFILE_MAGIC) {
    rawProfileInput = "";
    for (int i = 0; i < 800; i++) {
      char c = EEPROM.read(ADDR_PROFILE_TEXT + i);
      if (c == 0) break;
      rawProfileInput += c;
    }
    if (rawProfileInput.length() > 0) {
      parseProfile(rawProfileInput);
      recalculateDynamicRemainingTime();
    }
  }
}

void saveOpModeToEEPROM(OpModeOption mode) {
  EEPROM.write(ADDR_OP_MODE, (uint8_t)mode);
  EEPROM.commit();
}

OpModeOption loadOpModeFromEEPROM() {
  EEPROM.begin(EEPROM_SIZE);
  uint8_t modeByte = EEPROM.read(ADDR_OP_MODE);
  if (modeByte == (uint8_t)MODE_STANDALONE) return MODE_STANDALONE;
  if (modeByte == (uint8_t)MODE_WIFI) return MODE_WIFI;
  return MODE_NONE;
}

void saveWifiToEEPROM(String ssidStr, String passStr) {
  EEPROM.write(ADDR_WIFI_MARKER, VALID_WIFI_MAGIC);
  for (int i = 0; i < 32; i++) EEPROM.write(ADDR_WIFI_SSID + i, 0);
  for (int i = 0; i < 64; i++) EEPROM.write(ADDR_WIFI_PASS + i, 0);
  for (size_t i = 0; i < ssidStr.length() && i < 31; i++) {
    EEPROM.write(ADDR_WIFI_SSID + i, ssidStr[i]);
  }
  for (size_t i = 0; i < passStr.length() && i < 63; i++) {
    EEPROM.write(ADDR_WIFI_PASS + i, passStr[i]);
  }
  EEPROM.commit();
}

void loadWifiFromEEPROM() {
  EEPROM.begin(EEPROM_SIZE);
  
  if (EEPROM.read(ADDR_WIFI_MARKER) == VALID_WIFI_MAGIC) {
    clientSsid = "";
    for (int i = 0; i < 32; i++) {
      char c = EEPROM.read(ADDR_WIFI_SSID + i);
      if (c == 0 || c == 0xFF) break; 
      clientSsid += c;
    }
    clientPassword = "";
    for (int i = 0; i < 64; i++) {
      char c = EEPROM.read(ADDR_WIFI_PASS + i);
      if (c == 0 || c == 0xFF) break;
      clientPassword += c;
    }
  } else {
    clientSsid = "";
    clientPassword = "";
  }
}

void eraseAllEEPROM() {
  EEPROM.begin(EEPROM_SIZE);
  for (int i = 0; i < EEPROM_SIZE; i++) {
    EEPROM.write(i, 0);
  }
  EEPROM.commit();
}

void executeStandaloneAPProcess() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(apSsid.c_str(), defaultPassword);
  Serial.printf("[%s] [Network Status] Operational Mode: STANDALONE AP\n", getFormattedTime(totalRemainingTimeSec).c_str());
  Serial.printf("[%s] [Network Status] Broadcasting Local SSID: %s\n", getFormattedTime(totalRemainingTimeSec).c_str(), apSsid.c_str());
  Serial.printf("[%s] [Network Status] AP IP Address: %s\n", getFormattedTime(totalRemainingTimeSec).c_str(), WiFi.softAPIP().toString().c_str());
}

bool executeWifiConnectionProcess() {
  isConnectingNetwork = true;
  updateOledDisplay(); 
  
  WiFi.disconnect(true); 
  delay(100);
  WiFi.mode(WIFI_STA);
  Serial.printf("[%s] [Network Status] Operational Mode: WIFI STATION\n", getFormattedTime(totalRemainingTimeSec).c_str());
  Serial.printf("[%s] [Network Status] Connecting to target SSID: %s\n", getFormattedTime(totalRemainingTimeSec).c_str(), clientSsid.c_str());
  if (DebugLevel >= 3) {
    Serial.printf("[%s] [Network Status] with Password: %s\n", getFormattedTime(totalRemainingTimeSec).c_str(), clientPassword.c_str());
  }
  WiFi.begin(clientSsid.c_str(), clientPassword.c_str());
  
  unsigned long startAttempt = millis();
  int dots = 0;
  while (WiFi.status() != WL_CONNECTED && (millis() - startAttempt < 30000UL)) {
    delay(500);
    yield(); 
    Serial.print(".");
    if (++dots % 20 == 0) Serial.println();
  }
  Serial.println();
  
  isConnectingNetwork = false;
  if (WiFi.status() != WL_CONNECTED) {
    Serial.printf("[%s] [Network Error] Connection failed or timed out after 30s.\n", getFormattedTime(totalRemainingTimeSec).c_str());
    EEPROM.write(ADDR_OP_MODE, (uint8_t)MODE_NONE);
    EEPROM.commit();
    delay(1000);
    ESP.restart();
    return false;
  }
  
  Serial.printf("[%s] [Network Status] Successfully connected to network!\n", getFormattedTime(totalRemainingTimeSec).c_str());
  Serial.printf("[%s] [Network Status] Assigned Station IP Address: %s\n", getFormattedTime(totalRemainingTimeSec).c_str(), WiFi.localIP().toString().c_str());
  return true;
}

// --- Dynamic Reboot Page Generation to fix iOS Safari Reconnection issues ---
String generateRebootingHtml(String message, int seconds) {
  String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>Billy Roaster - Rebooting</title>";
  html += "<style>body { font-family: Arial, sans-serif; text-align: center; margin-top: 50px; background-color: #faf8f5; color: #3e2723; }";
  html += ".card { background: white; padding: 30px; max-width: 380px; margin: auto; border-radius: 8px; box-shadow: 0 4px 8px rgba(0,0,0,0.1); border-top: 5px solid #5d4037; }";
  html += ".timer { font-size: 32px; font-weight: bold; color: #795548; margin: 20px 0; }</style>";
  html += "<script>";
  html += "var count = " + String(seconds) + ";";
  html += "var interval = setInterval(function() {";
  html += "  count--;";
  html += "  if(count > 0) {";
  html += "    document.getElementById('cnt').innerText = count;";
  html += "  } else {";
  html += "    clearInterval(interval);";
  html += "    document.getElementById('status').innerText = 'Reconnecting to page...';";
  html += "    checkConnection();";
  html += "  }";
  html += "}, 1000);";
  html += "function checkConnection() {";
  html += "  fetch('/', { method: 'HEAD', cache: 'no-store' }).then(function(response) {";
  html += "    if (response.ok) { window.location.href = '/'; }";
  html += "    else { setTimeout(checkConnection, 1500); }";
  html += "  }).catch(function(error) {";
  html += "    setTimeout(checkConnection, 1500);";
  html += "  });";
  html += "}";
  html += "</script></head><body><div class='card'>";
  html += "<h2>" + message + "</h2>";
  html += "<p id='status'>Device is rebooting. Please wait...</p>";
  html += "<div class='timer'><span id='cnt'>" + String(seconds) + "</span>s</div>";
  html += "</div></body></html>";
  return html;
}

String generateRestartingHtml(const String& message, int delaySeconds = 5) {
  String html = "<!DOCTYPE html><html><head>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<meta http-equiv='refresh' content='" + String(delaySeconds) + ";url=/'>";
  html += "<title>Restarting...</title>";
  html += "<style>";
  html += "body { font-family: Arial, sans-serif; text-align: center; margin-top: 50px; background-color: #f7f9fa; }";
  html += ".card { background: white; padding: 30px; max-width: 350px; margin: auto; border-radius: 8px; box-shadow: 0 4px 8px rgba(0,0,0,0.1); }";
  html += "</style>";
  html += "<script>";
  html += "var seconds = " + String(delaySeconds) + ";";
  html += "setInterval(function() {";
  html += "  seconds--;";
  html += "  if (seconds >= 0) document.getElementById('timer').innerText = seconds;";
  html += "}, 1000);";
  html += "</script>";
  html += "</head><body><div class='card'>";
  html += "<h2>" + message + "</h2>";
  html += "<p>Reconnecting to device in <b id='timer'>" + String(delaySeconds) + "</b> seconds...</p>";
  html += "<p><a href='/'>Click here if you are not redirected automatically.</a></p>";
  html += "</div></body></html>";
  return html;
}

// --- Asynchronous HTML Interfaces Generation ---
String generateWifiSetupHtml() {
  String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>Billy Roaster Setup " + RELEASE_VERSION + "</title>"; 
  html += "<style>body { font-family: Arial; text-align: center; margin-top: 50px; background-color: #f7f9fa; }";
  html += ".card { background: white; padding: 30px; max-width: 350px; margin: auto; border-radius: 8px; box-shadow: 0 4px 8px rgba(0,0,0,0.1); }";
  html += "input[type=text], input[type=password], select { width: 90%; padding: 10px; margin: 10px 0; font-size: 14px; }";
  html += "input[type=submit] { background-color: #795548; color: white; padding: 12px; border: none; border-radius: 4px; cursor: pointer; width: 96%; font-size: 16px; }</style>";
  html += "</head><body><div class='card'>";
  html += "<h2>Roaster Infrastructure Setup</h2>";
  html += "<form action='/save_config' method='POST'>";
  html += "<label style='float:left; margin-left:5%; font-size:13px;'>Operation Mode:</label>";
  html += "<select name='opmode'>";
  html += "  <option value='2' selected>WIFI</option>";
  html += "  <option value='1'>Standalone</option>";
  html += "</select><br>";
  html += "<input type='text' name='ssid' placeholder='WiFi SSID' value='" + clientSsid + "'><br>";
  html += "<input type='password' name='password' placeholder='WiFi Password' value='" + clientPassword + "'><br><br>";
  html += "<input type='submit' value='Save Configurations'>";
  html += "</form></div></body></html>";
  return html;
}

String generateHtml() {
  String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>Billy Roaster " + RELEASE_VERSION + "</title>"; 
  html += "<style>";
  html += "body { font-family: Arial, sans-serif; text-align: center; background-color: #faf8f5; margin:20px; color: #3e2723; }";
  html += ".highlight { background-color: #ffe0b2; font-weight: bold; padding: 5px; border-radius: 4px; }";
  html += "textarea, button, select, input { padding: 10px; font-size: 16px; margin: 5px; }";
  html += "textarea { width: 90%; max-width: 360px; height: 180px; font-family: monospace; }";
  html += "button { background-color: #795548; color: white; border: none; cursor: pointer; border-radius: 4px;}";
  html += "button.chart { background-color: #0288d1; }";
  html += "button.download { background-color: #388e3c; }";
  html += "button.pause { background-color: #ff9800; }";
  html += "button.cooldown-init { background-color: #00838f; }";
  html += "button.cooldown-confirm { background-color: #d32f2f; font-weight: bold; }";
  html += "button.reset { background-color: #f44336; }";
  html += "button.reset-confirm { background-color: #b71c1c; font-weight: bold; }"; 
  html += "button.erase-init { background-color: #757575; font-size: 13px; padding: 6px 12px; margin: 5px auto; display: block; }";
  html += "button.erase-confirm { background-color: #d32f2f; font-size: 13px; padding: 6px 12px; font-weight: bold; margin: 5px auto; display: none; }";
  html += "button.switch-init { background-color: #0288d1; font-size: 13px; padding: 6px 12px; margin: 5px auto; display: block; }";
  html += "button.switch-confirm { background-color: #01579b; font-size: 13px; padding: 6px 12px; font-weight: bold; margin: 5px auto; display: none; }";
  html += "button.update-btn { background-color: #4caf50; font-size: 14px; padding: 6px 10px; margin: 2px; }";
  html += ".card { background: white; padding: 20px; max-width: 440px; margin: auto; border-radius: 8px; box-shadow: 0 4px 8px rgba(0,0,0,0.1); border-top: 5px solid #5d4037; }";
  html += ".error { color: #d32f2f; font-weight: bold; margin: 10px 0; }";
  html += ".spinner { display: inline-block; width: 16px; height: 16px; border: 3px solid #ffe0b2; border-radius: 50%; border-top-color: #795548; animation: spin 1s ease-in-out infinite; vertical-align: middle; margin-left: 5px; }";
  html += "@keyframes spin { to { transform: rotate(360deg); } }";
  html += "</style>";
  
  html += "<script>";
  if (currentState != MENU_SELECTION || isConfirmed) {
    html += "var reloadTimer = setInterval(function() {";
    html += "  if(document.activeElement && (document.activeElement.tagName === 'INPUT' || document.activeElement.tagName === 'SELECT')) return;";
    html += "  window.location.reload();";
    html += "}, 3500);";
  }
  html += "function exposeConfirmButton() {";
  html += "  document.getElementById('eraseInitBtn').style.display = 'none';";
  html += "  document.getElementById('eraseConfirmBtn').style.display = 'block';";
  html += "}";
  html += "function exposeWifiConfirmButton() {";
  html += "  document.getElementById('switchWifiInitBtn').style.display = 'none';";
  html += "  document.getElementById('switchWifiConfirmBtn').style.display = 'block';";
  html += "}";
  html += "function exposeStandaloneConfirmButton() {";
  html += "  document.getElementById('switchStandaloneInitBtn').style.display = 'none';";
  html += "  document.getElementById('switchStandaloneConfirmBtn').style.display = 'block';";
  html += "}";
  html += "function exposeRestartConfirmButton() {";
  html += "  document.getElementById('restartInitBtn').style.display = 'none';";
  html += "  document.getElementById('restartConfirmBtn').style.display = 'inline-block';";
  html += "}";
  html += "function exposeCooldownConfirmButton() {";
  html += "  document.getElementById('cooldownInitBtn').style.display = 'none';";
  html += "  document.getElementById('cooldownConfirmBtn').style.display = 'inline-block';";
  html += "}";
  html += "</script>";
  html += "</head><body><div class='card'>";
  html += "<h2>Billy Roaster " + RELEASE_VERSION + "</h2>";

  html += "<p style='font-size: 18px; margin-bottom: 5px;'><strong>Status:</strong> ";
  if (isPaused) {
    html += "Paused";
  } else if (currentState == MENU_SELECTION && !isConfirmed) {
    html += "Input";
  } else if (currentState == MENU_SELECTION && isConfirmed) {
    html += "Confirm";
  } else if (currentState == Roasting) {
    html += "Roasting";
  } else if (currentState == Cooldown) {
    html += "Cooldown";
  } else {
    html += "Done";
  }
  html += "</p>";
  
  html += "<p style='margin-top: 5px;'><strong>Total Time:</strong> " + getFormattedTime(totalRemainingTimeSec);
  if ((currentState == Roasting || currentState == Cooldown) && !isPaused) {
    html += "<span class='spinner'></span>";
  }
  html += "</p>";

  // --- PT100 Reading ---
  thermo.readRTD();
  float tempVal = thermo.temperature(RNOMINAL, RREF);
  uint8_t fault = thermo.readFault();
  if (fault) {
    thermo.clearFault();
  }

  String tempStr = isnan(tempVal) ? "Error" : String(tempVal, 2) + " &deg;C";
  int activeTargetTemp = (currentState == Roasting && currentInstructionIdx >= 0) ? instructions[currentInstructionIdx].temperature : targetSyncTemp;

  if (currentState == Roasting) {
    html += "<p style='margin-top: 5px;'><strong>Target:</strong> " + String(activeTargetTemp) + " &deg;C</p>";
    html += "<p style='margin-top: 5px;'><strong>Current:</strong> " + tempStr + "</p>";
    html += "<p style='margin-top: 5px;'><strong>RoR:</strong> " + String(currentRoR, 2) + " &deg;C/min</p>";
  } else {
    html += "<p style='margin-top: 5px;'><strong>Current :</strong> " + tempStr + "</p>";
  }
  
  if (currentState == Cooldown) {
    html += "<p class='highlight'>Roasting Done. Cooling Down</p>";
  } else if (currentState == Done) {
    html += "<p class='highlight'>Roasting Done. Cooldown 5 minutes</p>";
  }
  
  html += "<hr>";

  // Chart Button added to Roasting page
  html += "<button class='chart' onclick='location.href=\"/chart\"'>Chart</button><br><br>";

  if (currentState == MENU_SELECTION) {
    if (!isConfirmed) {
      if (ServoMode) {
        html += "<button class='servo-btn' onclick='location.href=\"/servo_setup\"'>Servo Set up</button><br>";
      } else {
        html += "<button class='servo-btn' onclick='location.href=\"/digital_setup\"'>Interface Test</button><br>";
      }
    }

    if (hasSyntaxError) {
      html += "<div class='error'>" + syntaxErrorMsg + "</div>";
    }
    
    if (!isConfirmed) {
      html += "<form action='/validate_profile' method='POST'>";
      html += "<p>Enter Roasting Profile:</p>";
      html += "<textarea name='profileText' placeholder='Line 1: Bean Name&#10;Line 2: mm:ss aaaC bF'>" + rawProfileInput + "</textarea><br>";
      html += "<button type='submit'>Roast</button>";
      html += "</form>";
    } else {
      html += "<h3>Profile Verified</h3>";
      html += "<p><strong>Bean:</strong> " + beanName + "</p><ol style='text-align:left;'>";
      for (int i = 0; i < instructionCount; i++) {
        html += "<li>" + getFormattedTime(instructions[i].timeInSeconds) + " | " + String(instructions[i].temperature) + "C | Fan: " + String(instructions[i].fanSpeed) + "</li>";
      }
      html += "</ol>";
      html += "<button onclick='location.href=\"/run\"'>Confirm & Start</button>";
      html += "<button onclick='location.href=\"/edit_profile\"' style='background-color:#9e9e9e;'>Edit</button>";
    }
  } else {
    html += "<h3>Roasting Profile: " + beanName + "</h3>";
    html += "<div style='text-align:left; margin:15px; padding:10px; background:#f5f5f5;'>";
    for (int i = 0; i < instructionCount; i++) {
      String marker = "";
      String timeTrack = "";
      if (i == currentInstructionIdx && currentState == Roasting) {
        marker = "<span class='highlight'>* </span>";
        timeTrack = " -> <strong>Rem: " + getFormattedTime(currentRemainingTimeSec) + "</strong>";
      }
      
      html += "<div style='margin-bottom: 12px; padding: 4px; border-bottom: 1px dashed #ccc;'>";
      html += "<p style='margin:2px 0;'>" + marker + String(i+1) + ": " + getFormattedTime(instructions[i].timeInSeconds) + " @ " + String(instructions[i].temperature) + "C, Fan: " + String(instructions[i].fanSpeed) + timeTrack + "</p>";
      
      if (currentState == Roasting && i >= currentInstructionIdx) {
        html += "<form action='/adjust_step' method='GET' style='display:inline-block; margin-top:2px;'>";
        html += "  <input type='hidden' name='idx' value='" + String(i) + "'>";
        
        int stepMins = instructions[i].timeInSeconds / 60;
        int stepSecs = instructions[i].timeInSeconds % 60;
        char stepTimeStr[6];
        snprintf(stepTimeStr, sizeof(stepTimeStr), "%02d:%02d", stepMins, stepSecs);
        
        html += "  Time (mm:ss): <input type='text' name='time_mmss' value='" + String(stepTimeStr) + "' pattern='[0-5][0-9]:[0-5][0-9]' title='mm:ss format' style='width:65px; padding:3px; font-size:13px;'>";
        html += "  Temp: <input type='number' name='temp' value='" + String(instructions[i].temperature) + "' min='150' max='240' style='width:55px; padding:3px; font-size:13px;'>";
        html += "  Fan: <select name='fan' style='padding:2px; font-size:13px;'>";
        for (int f = 1; f <= 3; f++) {
          html += "    <option value='" + String(f) + "' " + String(instructions[i].fanSpeed == f ? "selected" : "") + ">" + String(f) + "</option>";
        }
        html += "  </select>";
        html += "  <button type='submit' class='update-btn'>Update</button>";
        html += "</form>";
      } else if (currentState == Roasting && i < currentInstructionIdx) {
        html += "  <span style='color:#757575; font-size:12px; font-style:italic;'>[Locked - Completed]</span>";
      }
      html += "</div>";
    }
    html += "</div>";
    
    html += "<button class='pause' onclick='location.href=\"/pause\"'>" + String(isPaused ? "Resume" : "Pause") + "</button><br>";
    if (currentState == Roasting) {
      html += "<button id='cooldownInitBtn' class='cooldown-init' onclick='exposeCooldownConfirmButton()'>Cooldown</button>";
      html += "<button id='cooldownConfirmBtn' class='cooldown-confirm' style='display:none;' onclick='location.href=\"/cooldown\"'>Confirm to Cooldown</button><br>";
    }
  }

  // Button to allow log download
  html += "<button class='download' onclick='location.href=\"/download_log\"'>Download Chart</button><br>";
  
  html += "<button id='restartInitBtn' class='reset' onclick='exposeRestartConfirmButton()'>Reset</button>";
  html += "<button id='restartConfirmBtn' class='reset reset-confirm' style='display:none;' onclick='location.href=\"/reset\"'>Confirm to Reset</button>";
  if (currentState == MENU_SELECTION) {
    html += "<hr>";
    html += "<div style='padding: 5px 0;'>";
    html += "  <button id='eraseInitBtn' class='erase-init' onclick='exposeConfirmButton()'>Erase Settings</button>";
    html += "  <button id='eraseConfirmBtn' class='erase-confirm' onclick='location.href=\"/erase_all\"'>Confirm to Erase Settings</button>";
    if (operationMode == MODE_STANDALONE) {
      html += "  <button id='switchWifiInitBtn' class='switch-init' onclick='exposeWifiConfirmButton()'>Switch to WIFI Settings</button>";
      html += "  <button id='switchWifiConfirmBtn' class='switch-confirm' onclick='location.href=\"/switch_mode?to=wifi\"'>Confirm to switch to WIFI</button>";
    } else if (operationMode == MODE_WIFI) {
      html += "  <button id='switchStandaloneInitBtn' class='switch-init' onclick='exposeStandaloneConfirmButton()'>Switch to Standalone</button>";
      html += "  <button id='switchStandaloneConfirmBtn' class='switch-confirm' onclick='location.href=\"/switch_mode?to=standalone\"'>Confirm to switch to Standalone</button>";
    }
    html += "</div>";
  }

  html += "</div></body></html>";
  return html;
}

// --- Digital Interface Test Setup Page HTML Generator ---
String generateDigitalSetupHtml() {
  String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>Interface Test " + RELEASE_VERSION + "</title>";
  html += "<style>";
  html += "body { font-family: Arial, sans-serif; background-color: #faf8f5; margin:15px; color: #3e2723; }";
  html += ".card { background: white; padding: 15px; max-width: 580px; margin: auto; border-radius: 8px; box-shadow: 0 4px 8px rgba(0,0,0,0.1); border-top: 5px solid #5d4037; }";
  html += "button { background-color: #795548; color: white; border: none; padding: 8px 14px; cursor: pointer; border-radius: 4px; margin: 4px; font-size: 14px; }";
  html += "button.return-btn { background-color: #757575; padding: 10px 20px; font-size: 16px; margin-top: 15px; }";
  html += ".row { display: flex; justify-content: space-between; align-items: center; margin-bottom: 8px; border-bottom: 1px dashed #eee; padding-bottom: 4px; }";
  html += "</style></head><body><div class='card'>";
  html += "<h2>Interface Test</h2>";
  html += "<p><strong>Status:</strong> Interface Test</p><hr>";

  html += "<div class='row'><span>OnOff:</span><button type='button' onclick='fetch(\"/test_digital?act=onoff\")'>Test</button></div>";
  html += "<div class='row'><span>Fan:</span><button type='button' onclick='fetch(\"/test_digital?act=fan\")'>Test</button></div>";
  html += "<div class='row'><span>Minimum Time:</span><button type='button' onclick='fetch(\"/test_digital?act=min_time\")'>Test</button></div>";
  html += "<div class='row'><span>Maximum Time:</span><button type='button' onclick='fetch(\"/test_digital?act=max_time\")'>Test</button></div>";

  for (int temp = 150; temp <= 240; temp += 10) {
    html += "<div class='row'><span>" + String(temp) + "C:</span><button type='button' onclick='fetch(\"/test_digital?act=temp&val=" + String(temp) + "\")'>Test</button></div>";
  }

  html += "<br><div style='text-align:center;'>";
  html += "<button type='button' class='return-btn' onclick='location.href=\"/cancel_servo_setup\"'>Return</button>";
  html += "</div></div></body></html>";
  return html;
}

// --- Chart Page Generator using Pure Native HTML5 SVG ---
String generateChartHtml() {
  String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>Billy Roaster " + RELEASE_VERSION + "</title>";
  html += "<style>";
  html += "body { font-family: Arial, sans-serif; text-align: center; background-color: #faf8f5; margin:15px; color: #3e2723; }";
  html += ".card { background: white; padding: 15px; max-width: 650px; margin: auto; border-radius: 8px; box-shadow: 0 4px 8px rgba(0,0,0,0.1); border-top: 5px solid #5d4037; }";
  html += "button { background-color: #795548; color: white; border: none; padding: 10px 20px; cursor: pointer; border-radius: 4px; font-size: 16px; margin-top: 15px; }";
  html += "svg { background-color: #fff; border: 1px solid #ccc; width: 100%; height: auto; }";
  html += ".axis { stroke: #888; stroke-width: 1; }";
  html += ".grid { stroke: #eee; stroke-width: 1; stroke-dasharray: 2,2; }";
  html += ".legend { font-size: 12px; font-weight: bold; }";
  html += "</style>";
  html += "<script>setInterval(function(){ window.location.reload(); }, 10000);</script>";
  html += "</head><body><div class='card'>";

  html += "<h2>Billy Roaster " + RELEASE_VERSION + "</h2>";
  
  String statusStr = isPaused ? "Paused" : (currentState == Roasting ? "Roasting" : (currentState == Cooldown ? "Cooldown" : "Done"));
  thermo.readRTD();
  float pt100Temp = thermo.temperature(RNOMINAL, RREF);
  if (isnan(pt100Temp)) pt100Temp = 0.0;
  int targetTemp = (currentState == Roasting && currentInstructionIdx >= 0) ? instructions[currentInstructionIdx].temperature : targetSyncTemp;

  html += "<div style='text-align:left; font-size:14px; margin-bottom:10px;'>";
  html += "<strong>Status:</strong> " + statusStr + "<br>";
  html += "<strong>Remaining Time:</strong> " + getFormattedTime(totalRemainingTimeSec) + "<br>";
  html += "<strong>Target Temperature:</strong> " + String(targetTemp) + " &deg;C<br>";
  html += "<strong>Current Temperature:</strong> " + String(pt100Temp, 2) + " &deg;C<br>";
  html += "<strong>RoR:</strong> " + String(currentRoR, 2) + " &deg;C/min<br>";
  html += "</div>";

  html += "<hr>";
  html += "<h3>Roasting Chart</h3>";

  // SVG Chart Engine Setup
  int svgWidth = 600, svgHeight = 350;
  int marginLeft = 60, marginRight = 60, marginTop = 30, marginBottom = 50;
  int chartW = svgWidth - marginLeft - marginRight;
  int chartH = svgHeight - marginTop - marginBottom;

  // Read data points from SPIFFS TSV (Excel Log)
  int times[300], targets[300];
  float stoves[300], rors[300];
  int dataCount = 0;

  File f = SPIFFS.open("/roast_log.xls", FILE_READ);
  if (f) {
    f.readStringUntil('\n'); // Skip header
    while (f.available() && dataCount < 300) {
      String line = f.readStringUntil('\n');
      line.trim();
      if (line.length() > 0) {
        int c1 = line.indexOf('\t');
        int c2 = line.indexOf('\t', c1 + 1);
        int c3 = line.indexOf('\t', c2 + 1);
        if (c1 != -1 && c2 != -1 && c3 != -1) {
          String timeStr = line.substring(0, c1);
          int colon = timeStr.indexOf(':');
          if (colon != -1) {
            times[dataCount] = (timeStr.substring(0, colon).toInt() * 60) + timeStr.substring(colon + 1).toInt();
          } else {
            times[dataCount] = timeStr.toInt();
          }
          targets[dataCount] = line.substring(c1 + 1, c2).toInt();
          stoves[dataCount] = line.substring(c2 + 1, c3).toFloat();
          rors[dataCount] = line.substring(c3 + 1).toFloat();
          dataCount++;
        }
      }
    }
    f.close();
  }

  int maxTime = 600; // Default 10 mins
  if (dataCount > 0 && times[dataCount - 1] > maxTime) {
    maxTime = ((times[dataCount - 1] / 60) + 2) * 60;
  }

  html += "<svg viewBox='0 0 " + String(svgWidth) + " " + String(svgHeight) + "' xmlns='http://www.w3.org/2000/svg'>";

  // Y1 Scale (-50C to 300C, range 350)
  auto mapY1 = [=](float temp) {
    return marginTop + chartH - (int)(((temp + 50.0) / 350.0) * chartH);
  };

  // Y3 Scale (-30 to 100, range 130)
  auto mapY3 = [=](float rorVal) {
    return marginTop + chartH - (int)(((rorVal + 30.0) / 130.0) * chartH);
  };

  auto mapX = [=](int timeSec) {
    return marginLeft + (int)(((float)timeSec / (float)maxTime) * chartW);
  };

  // Grid and Y1 Ticks (Brown: -50 to 300 every 50)
  for (int t = -50; t <= 300; t += 50) {
    int y = mapY1(t);
    html += "<line x1='" + String(marginLeft) + "' y1='" + String(y) + "' x2='" + String(marginLeft + chartW) + "' y2='" + String(y) + "' class='grid' />";
    html += "<text x='" + String(marginLeft - 8) + "' y='" + String(y + 4) + "' fill='#8B4513' font-size='10' text-anchor='end'>" + String(t) + "C</text>";
  }

  // Y3 Ticks (Blue: -30 to 100 every 10)
  for (int r = -30; r <= 100; r += 20) {
    int y = mapY3(r);
    html += "<text x='" + String(marginLeft + chartW + 8) + "' y='" + String(y + 4) + "' fill='blue' font-size='10' text-anchor='start'>" + String(r) + "</text>";
  }

  // X Ticks and Labels (Every Minute mm:ss)
  int maxMins = maxTime / 60;
  for (int m = 0; m <= maxMins; m++) {
    int x = mapX(m * 60);
    html += "<line x1='" + String(x) + "' y1='" + String(marginTop) + "' x2='" + String(x) + "' y2='" + String(marginTop + chartH) + "' class='grid' />";
    char timeBuf[8];
    sprintf(timeBuf, "%d:00", m);
    html += "<text x='" + String(x) + "' y='" + String(marginTop + chartH + 15) + "' fill='#333' font-size='10' text-anchor='middle'>" + String(timeBuf) + "</text>";
  }

  // Axis lines
  html += "<line x1='" + String(marginLeft) + "' y1='" + String(marginTop) + "' x2='" + String(marginLeft) + "' y2='" + String(marginTop + chartH) + "' class='axis' />";
  html += "<line x1='" + String(marginLeft + chartW) + "' y1='" + String(marginTop) + "' x2='" + String(marginLeft + chartW) + "' y2='" + String(marginTop + chartH) + "' class='axis' />";
  html += "<line x1='" + String(marginLeft) + "' y1='" + String(marginTop + chartH) + "' x2='" + String(marginLeft + chartW) + "' y2='" + String(marginTop + chartH) + "' class='axis' />";

  // Chart Legend & Headings
  html += "<text x='" + String(marginLeft + 10) + "' y='18' fill='#8B4513' class='legend'>Target C (Brown)</text>";
  html += "<text x='" + String(marginLeft + 150) + "' y='18' fill='red' class='legend'>Stove C (Red)</text>";
  html += "<text x='" + String(marginLeft + 280) + "' y='18' fill='blue' class='legend'>RoR C/min (Blue)</text>";
  html += "<text x='" + String(marginLeft + chartW / 2) + "' y='" + String(svgHeight - 10) + "' fill='#333' font-size='12' text-anchor='middle'>Time</text>";

  // Plotting Polylines
  if (dataCount > 0) {
    String pTarget = "", pStove = "", pRor = "";
    for (int i = 0; i < dataCount; i++) {
      int x = mapX(times[i]);
      int yT = mapY1(targets[i]);
      int yS = mapY1(stoves[i]);
      int yR = mapY3(rors[i]);

      pTarget += String(x) + "," + String(yT) + " ";
      pStove += String(x) + "," + String(yS) + " ";
      pRor += String(x) + "," + String(yR) + " ";
    }
    html += "<polyline fill='none' stroke='#8B4513' stroke-width='2' points='" + pTarget + "' />";
    html += "<polyline fill='none' stroke='red' stroke-width='2' points='" + pStove + "' />";
    html += "<polyline fill='none' stroke='blue' stroke-width='2' points='" + pRor + "' />";
  }

  html += "</svg>";
  html += "<hr>";
  html += "<button onclick='location.href=\"/\"'>Return</button>";
  html += "</div></body></html>";
  return html;
}

String generateServoSetupHtml() {
  String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width, initial-scale=1.0'>";
  html += "<title>Servo Set Up " + RELEASE_VERSION + "</title>";
  html += "<style>";
  html += "body { font-family: Arial, sans-serif; background-color: #faf8f5; margin:15px; color: #3e2723; }";
  html += ".card { background: white; padding: 15px; max-width: 580px; margin: auto; border-radius: 8px; box-shadow: 0 4px 8px rgba(0,0,0,0.1); border-top: 5px solid #5d4037; }";
  html += "input[type=number], input[type=text] { width: 75px; padding: 5px; margin: 2px; font-size: 14px; }";
  html += "button { background-color: #795548; color: white; border: none; padding: 6px 10px; cursor: pointer; border-radius: 4px; margin: 2px; font-size: 13px; }";
  html += "button.calc-btn { background-color: #0288d1; }";
  html += "button.save { background-color: #4caf50; padding: 10px 20px; font-size: 16px; }";
  html += "button.cancel { background-color: #f44336; padding: 10px 20px; font-size: 16px; }";
  html += ".row { display: flex; justify-content: space-between; align-items: center; margin-bottom: 8px; border-bottom: 1px dashed #eee; padding-bottom: 4px; }";
  html += "</style>";

  html += "<script>";
  html += "function calcRatio(targetTemp, inputId, actId) {";
  html += "  var ratioEl = document.getElementById(inputId);";
  html += "  var actEl = document.getElementById(actId);";
  html += "  if (!actEl || actEl.value.trim() === '') return;";
  html += "  var currentRatio = parseFloat(ratioEl.value);";
  html += "  var actTemp = parseFloat(actEl.value);";
  html += "  if (isNaN(currentRatio) || isNaN(actTemp)) return;";
  html += "  var newRatio = currentRatio;";
  html += "  if (targetTemp < 195) {";
  html += "    if (actTemp !== 150) {";
  html += "      newRatio = currentRatio * (targetTemp - 150) / (actTemp - 150);";
  html += "    }";
  html += "  } else {";
  html += "    if (actTemp !== 240) {";
  html += "      newRatio = currentRatio * (240 - targetTemp) / (240 - actTemp);";
  html += "    }";
  html += "  }";
  html += "  ratioEl.value = newRatio.toFixed(2);";
  html += "  actEl.value = '';"; 
  html += "}";  
  html += "</script>";

  html += "</head><body><div class='card'>";
  html += "2>Servo Set Up</h2>";
  html += "<form action='/save_servo_setup' method='POST'>";
  
  html += "<div class='row'><span>OnOff Angle:</span><div>";
  html += "<input type='number' step='0.01' name='onoff' value='" + String(OnOffAngle) + "'>";
  html += "<button type='button' onclick='fetch(\"/test_servo?type=onoff&val=\" + this.form.onoff.value)'>Test</button>";
  html += "</div></div>";

  html += "<div class='row'><span>Fan Angle:</span><div>";
  html += "<input type='number' step='0.01' name='fan' value='" + String(FanAngle) + "'>";
  html += "<button type='button' onclick='fetch(\"/test_servo?type=fan&val=\" + this.form.fan.value)'>Test</button>";
  html += "</div></div>";

  html += "<div class='row'><span>Minimum Time Duration (ms):</span><div>";
  html += "<input type='number' step='0.01' name='min_dur' value='" + String(minimumTimeDuration) + "'>";
  html += "<button type='button' onclick='fetch(\"/test_servo?type=min_dur&val=\" + this.form.min_dur.value)'>Test</button>";
  html += "</div></div>";

  html += "<div class='row'><span>Maximum Time Duration (ms):</span><div>";
  html += "<input type='number' step='0.01' name='max_dur' value='" + String(maximumTimeDuration) + "'>";
  html += "<button type='button' onclick='fetch(\"/test_servo?type=max_dur&val=\" + this.form.max_dur.value)'>Test</button>";
  html += "</div></div>";

  auto renderRatioRow = [](String label, String name, float ratioVal, int targetTemp) {
    String h = "<div class='row'><span>" + label + " (ms):</span><div>";
    h += "<input type='number' step='0.01' id='" + name + "' name='" + name + "' value='" + String(ratioVal, 2) + "'> ";
    h += "Actual Temp: <input type='number' step='0.01' id='act_" + name + "' name='act_" + name + "' placeholder='blank'> ";
    h += "<button type='button' class='calc-btn' onclick='calcRatio(" + String(targetTemp) + ", \"" + name + "\", \"act_" + name + "\")'>Calc</button> ";
    h += "<button type='button' onclick='fetch(\"/test_servo?type=temp&target=" + String(targetTemp) + "&val=\" + document.getElementById(\"" + name + "\").value)'>Test</button>";
    h += "</div></div>";
    return h;
  };

  html += renderRatioRow("Ratio 150C", "r150", ratio150C, 150);
  html += renderRatioRow("Ratio 160C", "r160", ratio160C, 160);
  html += renderRatioRow("Ratio 170C", "r170", ratio170C, 170);
  html += renderRatioRow("Ratio 180C", "r180", ratio180C, 180);
  html += renderRatioRow("Ratio 190C", "r190", ratio190C, 190);
  html += renderRatioRow("Ratio 200C", "r200", ratio200C, 200);
  html += renderRatioRow("Ratio 210C", "r210", ratio210C, 210);
  html += renderRatioRow("Ratio 220C", "r220", ratio220C, 220);
  html += renderRatioRow("Ratio 230C", "r230", ratio230C, 230);
  html += renderRatioRow("Ratio 240C", "r240", ratio240C, 240);

  html += "<br><div style='text-align:center;'>";
  html += "<button type='submit' class='save'>Save</button> ";
  html += "<button type='button' class='cancel' onclick='location.href=\"/cancel_servo_setup\"'>Cancel</button>";
  html += "</div></form></div></body></html>";
  return html;
}

// --- OLED Rendering Utility ---
void updateOledDisplay() {
  uint16_t rtd;
  uint8_t fault;
  float pt100Temp;
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);

  // --- Servo / Interface Setup Mode Screen Layout ---
  if (inServoSetupMode) {
    display.println("Title");
    display.println("---------------------");
    if (ServoMode) {
      display.println("Status: Set up");
    } else {
      display.println("Status: Interface Test");
    }
    display.display();
    return;
  }

  // --- Start Up & Operational OLED Screen Layout ---
  display.println("Billy Roaster " + RELEASE_VERSION);
  display.println("---------------------");

  if (isConnectingNetwork) {
    display.println("Status: Connecting");
    display.println("Time :");
    display.println("Connecting...");
    display.display();
    return;
  }

  rtd = thermo.readRTD();
  pt100Temp = thermo.temperature(RNOMINAL, RREF);
  fault = thermo.readFault();
  if (fault) {
    thermo.clearFault();
  }

  if (currentState == Roasting && awaitingCoolDownConfirm) {
    display.setTextSize(2);
    display.setCursor(0, 24);
    display.println("Cool Down?");
    display.display();
    return;
  }

  if (currentState != Roasting) { 
    // SSID :
    display.print("SSID ");
    if (WiFi.status() == WL_CONNECTED) {
      display.println(WiFi.SSID());
    } else if (WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_MODE_APSTA) {
      display.println(apSsid);
    } else {
      display.println("None");
    }

    // IP :
    display.print("IP   ");
    if (WiFi.status() == WL_CONNECTED) {
      display.println(WiFi.localIP().toString());
    } else if (WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_MODE_APSTA) {
      display.println(WiFi.softAPIP().toString());
    } else {
      display.println("0.0.0.0");
    }
  }
  // Status :
  if (currentState == MENU_SELECTION) {
    display.print(isConfirmed ? "Confirmed" : "Input");
  } else if (currentState == Roasting) {
    display.print("Roasting");
  } else if (currentState == Cooldown) {
    display.print("Cooldown");
  } else if (isPaused) {
    display.print("Paused");
  } else {
    display.print("Done");
  }
  display.print(" ");
  display.print(getFormattedTime(totalRemainingTimeSec));
  display.println();

  if (isnan(pt100Temp)) {
    display.print("Err C ");
  } else {
    display.print(pt100Temp, 1);
    display.print("C ");
  }
  display.print("RoR:");
  display.print(currentRoR, 1);
  display.println();

  // --- Roasting State Specific Layout ---
  if (currentState == Roasting) {
    // Lines 5-8: Current and next 3 instructions
    for (int i = 0; i < 4; i++) {
      int idx = currentInstructionIdx + i;
      if (idx < instructionCount) {
        int displayTimeSec = (i == 0) ? currentRemainingTimeSec : instructions[idx].timeInSeconds;
        char lineBuf[32];
        snprintf(lineBuf, sizeof(lineBuf), "%d/%d %s %dC FAN %d", 
                 idx + 1, 
                 instructionCount, 
                 getFormattedTime(displayTimeSec).c_str(), 
                 instructions[idx].temperature, 
                 instructions[idx].fanSpeed);
        display.println(lineBuf);
      }
    }
  }
  display.display();
}

void setup() {
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0); 
  Serial.begin(115200);
  delay(200);

  if (!SPIFFS.begin(true)) {
    Serial.println("[SPIFFS Alert] Mounting Flash file system failed!");
  } else {
    Serial.println("[SPIFFS Status] Flash file system mounted successfully.");
  }

  if (DebugLevel >= 1) {
    for (int i = 0; i < 10; i++) {
      Serial.println("==================================================");
    }
    Serial.println("[System Initializing] ESP32 Billy Roaster Control Stack Ready.");
    Serial.printf("[System Configuration] Execution Version: %s\n", RELEASE_VERSION.c_str());
  }

  Wire.begin(OLED_SDA, OLED_SCL);
  if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println(F("[Hardware Alert] SSD1306 OLED initialization failed!"));
  } else {
    display.clearDisplay();
    display.display();
  }

  pinMode(KillSwitchPin, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(KillSwitchPin), handleKillSwitch, FALLING);

  Serial.println("\n-------------------------------------------");
  Serial.println("ESP32 PT100 MAX31865 HSPI Reader Initializing");
  Serial.println("-------------------------------------------");

  hspiBus.begin(HSPI_SCLK, HSPI_MISO, HSPI_MOSI, HSPI_CS);

  if (!thermo.begin(MAX31865_3WIRE)) {
    Serial.println("Error: MAX31865 sensor not detected. Check HSPI wiring.");
  } else {
    Serial.println("MAX31865 initialized successfully in 3-WIRE Mode.");
  }

  if (ServoMode) {
    ESP32PWM::allocateTimer(0);
    ESP32PWM::allocateTimer(1);
    ESP32PWM::allocateTimer(2);
    ESP32PWM::allocateTimer(3);

    ServoTemperature.setPeriodHertz(50);
    ServoTemperature.attach(TemperaturePin, 500, 2400);
    
    ServoTime.setPeriodHertz(50);
    ServoTime.attach(TimePin, 500, 2400);
    
    ServoOnOff.setPeriodHertz(50);
    ServoOnOff.attach(OnOffPin, 500, 2400);
    
    ServoFan.setPeriodHertz(50);
    ServoFan.attach(FanPin, 500, 2400);

    ServoTemperature.write(90);
    ServoTime.write(90);
    ServoOnOff.write(0);
    ServoFan.write(0);
  } else {
    pinMode(TemperaturePin, OUTPUT);
    pinMode(TimePin, OUTPUT);
    pinMode(OnOffPin, OUTPUT);
    pinMode(FanPin, OUTPUT);
    pinMode(TemperatureAPin, OUTPUT);
    pinMode(TimeAPin, OUTPUT);

    digitalWrite(TemperaturePin, HIGH);
    digitalWrite(TimePin, HIGH);
    digitalWrite(OnOffPin, HIGH);
    digitalWrite(FanPin, HIGH);
    digitalWrite(TemperatureAPin, HIGH);
    digitalWrite(TimeAPin, HIGH);
  }

  EEPROM.begin(EEPROM_SIZE); 
  loadWifiFromEEPROM();

  loadServoSetupFromEEPROM();
  loadProfileFromEEPROM();

  server.on("/servo_setup", HTTP_GET, [](AsyncWebServerRequest *request){
    inServoSetupMode = true;
    updateOledDisplay();
    request->send(200, "text/html", generateServoSetupHtml());
  });

  server.on("/digital_setup", HTTP_GET, [](AsyncWebServerRequest *request){
    inServoSetupMode = true;
    updateOledDisplay();
    request->send(200, "text/html", generateDigitalSetupHtml());
  });

  server.on("/chart", HTTP_GET, [](AsyncWebServerRequest *request){
    request->send(200, "text/html", generateChartHtml());
  });

  server.on("/download_log", HTTP_GET, [](AsyncWebServerRequest *request){
    if (SPIFFS.exists("/roast_log.xls")) {
      request->send(SPIFFS, "/roast_log.xls", "application/vnd.ms-excel", true);
    } else {
      request->send(404, "text/plain", "Log File Not Found.");
    }
  });

  server.on("/cancel_servo_setup", HTTP_GET, [](AsyncWebServerRequest *request){
    inServoSetupMode = false;
    loadServoSetupFromEEPROM(); 
    updateOledDisplay();
    request->redirect("/");
  });

  server.on("/test_servo", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("type")) {
      String type = request->getParam("type")->value();
      
      if (type == "onoff" && request->hasParam("val")) {
        testServoVal = request->getParam("val")->value().toInt();
        triggerTestOnOff = true;
      } 
      else if (type == "fan" && request->hasParam("val")) {
        testServoVal = request->getParam("val")->value().toInt();
        triggerTestFan = true;
      } 
      else if (type == "min_dur" && request->hasParam("val")) {
        testServoVal = request->getParam("val")->value().toInt();
        triggerTestMin = true;
      } 
      else if (type == "max_dur" && request->hasParam("val")) {
        testServoVal = request->getParam("val")->value().toInt();
        triggerTestMax = true;
      } 
      else if (type == "temp" && request->hasParam("target")) {
        testTempTarget = request->getParam("target")->value().toInt();
        float currentRatio = request->getParam("val")->value().toFloat();
        testTempValue = currentRatio;
        triggerTestTemp = true;
      }
    }
    request->send(200, "text/plain", "OK");
  });

  server.on("/test_digital", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("act")) {
      String act = request->getParam("act")->value();
      if (act == "onoff") {
        executeDigitalPress(OnOffPin);
      } else if (act == "fan") {
        executeDigitalPress(FanPin);
      } else if (act == "min_time") {
        setMinimumTime();
      } else if (act == "max_time") {
        setMaximumTime();
      } else if (act == "temp" && request->hasParam("val")) {
        int tVal = request->getParam("val")->value().toInt();
        adjustTemperature(tVal);
      }
    }
    request->send(200, "text/plain", "OK");
  });

  server.on("/save_servo_setup", HTTP_POST, [](AsyncWebServerRequest *request){
    if (request->hasParam("onoff", true)) OnOffAngle = (int)request->getParam("onoff", true)->value().toFloat();
    if (request->hasParam("fan", true)) FanAngle = (int)request->getParam("fan", true)->value().toFloat();
    if (request->hasParam("min_dur", true)) minimumTimeDuration = (int)request->getParam("min_dur", true)->value().toFloat();
    if (request->hasParam("max_dur", true)) maximumTimeDuration = (int)request->getParam("max_dur", true)->value().toFloat();
    
    if (request->hasParam("r150", true)) ratio150C = request->getParam("r150", true)->value().toFloat();
    if (request->hasParam("r160", true)) ratio160C = request->getParam("r160", true)->value().toFloat();
    if (request->hasParam("r170", true)) ratio170C = request->getParam("r170", true)->value().toFloat();
    if (request->hasParam("r180", true)) ratio180C = request->getParam("r180", true)->value().toFloat();
    if (request->hasParam("r190", true)) ratio190C = request->getParam("r190", true)->value().toFloat();
    if (request->hasParam("r200", true)) ratio200C = request->getParam("r200", true)->value().toFloat();
    if (request->hasParam("r210", true)) ratio210C = request->getParam("r210", true)->value().toFloat();
    if (request->hasParam("r220", true)) ratio220C = request->getParam("r220", true)->value().toFloat();
    if (request->hasParam("r230", true)) ratio230C = request->getParam("r230", true)->value().toFloat();
    if (request->hasParam("r240", true)) ratio240C = request->getParam("r240", true)->value().toFloat();

    saveServoSetupToEEPROM();
    inServoSetupMode = false;
    updateOledDisplay();
    request->redirect("/");
  });
  
  OpModeOption storedMode = loadOpModeFromEEPROM();
  computeDynamicAPProperties();

  if (storedMode == MODE_STANDALONE) {
    operationMode = MODE_STANDALONE;
    executeStandaloneAPProcess();
    currentState = MENU_SELECTION;
  } else if (storedMode == MODE_WIFI) {
    operationMode = MODE_WIFI;
    if (executeWifiConnectionProcess()) {
      currentState = MENU_SELECTION;
    }
  } else {
    currentState = WIFI_CONFIG_AP;
    executeStandaloneAPProcess();
  }

  updateOledDisplay();

  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request){
    if (currentState == WIFI_CONFIG_AP) {
      request->send(200, "text/html", generateWifiSetupHtml());
    } else {
      request->send(200, "text/html", generateHtml());
    }
  });

  server.on("/adjust_step", HTTP_GET, [](AsyncWebServerRequest *request){
    if (currentState == Roasting && request->hasParam("idx")) {
      int idx = request->getParam("idx")->value().toInt();
      if (idx >= currentInstructionIdx && idx < instructionCount) {
        
        bool timeChanged = false;
        bool tempChanged = false;
        bool fanChanged = false;

        int oldTemp = instructions[idx].temperature;
        int oldFan  = instructions[idx].fanSpeed;
        unsigned long oldTime = instructions[idx].timeInSeconds;

        if (request->hasParam("time_mmss")) {
          String mmss = request->getParam("time_mmss")->value();
          int colon = mmss.indexOf(':');
          if (colon != -1) {
            int m = mmss.substring(0, colon).toInt();
            int s = mmss.substring(colon + 1).toInt();
            unsigned long newTime = (m * 60) + s;
            if (newTime != oldTime) {
              instructions[idx].timeInSeconds = newTime;
              timeChanged = true;
            }
          }
        }
        if (request->hasParam("temp")) {
          int newTemp = request->getParam("temp")->value().toInt();
          if (newTemp != oldTemp) {
            instructions[idx].temperature = newTemp;
            tempChanged = true;
          }
        }
        if (request->hasParam("fan")) {
          int newFan = request->getParam("fan")->value().toInt();
          if (newFan != oldFan) {
            instructions[idx].fanSpeed = newFan;
            fanChanged = true;
          }
        }
        
        if (idx == currentInstructionIdx) {
          if (timeChanged) {
            unsigned long elapsedSecs = (millis() - stepTimer) / 1000UL;
            if (instructions[idx].timeInSeconds > elapsedSecs) {
              currentRemainingTimeSec = instructions[idx].timeInSeconds - elapsedSecs;
              stepDuration = instructions[idx].timeInSeconds * 1000UL;
            } else {
              currentRemainingTimeSec = 0;
              stepDuration = elapsedSecs * 1000UL; 
            }
            syncTimeFlag = true;
          }
          if (tempChanged) {
            targetSyncTemp = instructions[idx].temperature;
            syncTempFlag = true;
          }
          if (fanChanged) {
            targetSyncFan = instructions[idx].fanSpeed;
            syncFanFlag = true;
          }
          
          if (timeChanged || tempChanged || fanChanged) {
            triggerHardwareSync = true;
          }
        }
        recalculateDynamicRemainingTime();
      }
    }
    request->redirect("/");
  });

  server.on("/validate_profile", HTTP_POST, [](AsyncWebServerRequest *request){
    if (request->hasParam("profileText", true)) {
      rawProfileInput = request->getParam("profileText", true)->value();
      parseProfile(rawProfileInput);
      if (!hasSyntaxError) {
        isConfirmed = true;
        recalculateDynamicRemainingTime();
        saveProfileToEEPROM();
      } else {
        isConfirmed = false;
      }
    }
    request->redirect("/");
  });

  server.on("/edit_profile", HTTP_GET, [](AsyncWebServerRequest *request){
    isConfirmed = false;
    request->redirect("/");
  });

  server.on("/run", HTTP_GET, [](AsyncWebServerRequest *request){
    if (currentState == MENU_SELECTION && isConfirmed && !hasSyntaxError) {
      triggerRun = true;
    }
    request->redirect("/");
  });

  server.on("/pause", HTTP_GET, [](AsyncWebServerRequest *request){
    triggerPause = true;
    request->redirect("/");
  });

  server.on("/cooldown", HTTP_GET, [](AsyncWebServerRequest *request){
    if (currentState == Roasting) {
      triggerWebCooldown = true;
    }
    request->redirect("/");
  });

server.on("/reset", HTTP_GET, [](AsyncWebServerRequest *request){
    triggerReset = true; 
    request->send(200, "text/html", generateRestartingHtml("Device is restarting..."));
  });

  server.on("/erase_all", HTTP_GET, [](AsyncWebServerRequest *request){
    if (currentState != MENU_SELECTION) {
      request->send(403, "text/plain", "Action Denied: Process running.");
      return;
    }
    triggerEraseAll = true; 
    request->send(200, "text/html", generateRestartingHtml("Settings erased. Restarting..."));
  });

  server.on("/switch_mode", HTTP_GET, [](AsyncWebServerRequest *request){
    if (currentState != MENU_SELECTION) {
      request->send(403, "text/plain", "Action Denied: Mode locked during execution.");
      return;
    }

    if (request->hasParam("to")) {
      String target = request->getParam("to")->value();
      if (target == "wifi") {
        targetSwitchMode = MODE_WIFI;
        triggerSwitchMode = true;
        request->send(200, "text/html", generateRestartingHtml("Switching to WIFI Mode..."));
        return;
      } else if (target == "standalone") {
        targetSwitchMode = MODE_STANDALONE;
        triggerSwitchMode = true;
        request->send(200, "text/html", generateRestartingHtml("Switching to Standalone Mode..."));
        return;
      }
    }
    request->redirect("/");
  });

  server.on("/save_config", HTTP_POST, [](AsyncWebServerRequest *request){
    if (currentState == WIFI_CONFIG_AP) {
      int modeVal = MODE_WIFI;
      if (request->hasParam("opmode", true)) modeVal = request->getParam("opmode", true)->value().toInt();
      pendingOpMode = (OpModeOption)modeVal;
      
      if (request->hasParam("ssid", true)) pendingSsid = request->getParam("ssid", true)->value();
      if (request->hasParam("password", true)) pendingPassword = request->getParam("password", true)->value();
      
      triggerSaveConfig = true; 
      request->send(200, "text/html", generateRestartingHtml("Configuration saved. Restarting..."));
      return;
    }
    request->redirect("/");
  });

  server.begin();
}

void loop() {
 if (triggerReset) {
    triggerReset = false;
    delay(1000); // Allow the AsyncWebServer to send the page before rebooting
    ESP.restart(); 
  }

  if (triggerEraseAll) {
    triggerEraseAll = false;
    eraseAllEEPROM();
    delay(1000);
    ESP.restart();
  }

  if (triggerSwitchMode) {
    triggerSwitchMode = false;
    saveOpModeToEEPROM(targetSwitchMode);
    delay(1000);
    ESP.restart();
  }

  if (triggerSaveConfig) {
    triggerSaveConfig = false;
    saveOpModeToEEPROM(pendingOpMode);
    if (pendingOpMode == MODE_WIFI) {
      saveWifiToEEPROM(pendingSsid, pendingPassword);
    }
    delay(1000);
    ESP.restart();
  }
  if (triggerWebCooldown) {
    triggerWebCooldown = false;
    if (currentState == Roasting) {
      triggerImmediateCooldown();
    }
  }

  // Continuously perform rate-of-rise sampling calculation
  calculateRoR();

  if (triggerHardwareSync) {
    triggerHardwareSync = false;
    if (syncTimeFlag) {
      syncTimeFlag = false;
      setMaximumTime();
    }
    if (syncTempFlag) {
      syncTempFlag = false;
      adjustTemperature(targetSyncTemp);
    }
    if (syncFanFlag) {
      syncFanFlag = false;
      adjustFanSpeed(targetSyncFan);
    }
  }

  if (triggerPause) {
    triggerPause = false;
    if (currentState == Roasting || currentState == Cooldown) {
      isPaused = !isPaused;
      if (DebugLevel >= 1) {
        Serial.printf("[%s] [State] Program Execution %s.\n", getFormattedTime(totalRemainingTimeSec).c_str(), isPaused ? "Paused" : "Resumed");
      }
    }
  }

  if (triggerRun) {
    triggerRun = false;
    if (currentState == MENU_SELECTION && instructionCount > 0) {
      eraseRoastLogFile(); 
      roastStartTime = millis();
      lastLogTime = 0;

      currentState = Roasting;
      currentInstructionIdx = 0;
      stepTimer = millis();
      
      unsigned long rawSecs = instructions[currentInstructionIdx].timeInSeconds;
      stepDuration = rawSecs * 1000UL; 
      currentRemainingTimeSec = rawSecs;
      
      if (DebugLevel >= 1) {
        Serial.printf("[%s] [Sequence] Starting Roasting Cycle. Pressing On/Off switch once.\n", getFormattedTime(totalRemainingTimeSec).c_str());
      }
      if (ServoMode) {
        executeServoPress(ServoOnOff, OnOffAngle);
      } else {
        executeDigitalPress(OnOffPin);
      }
      setMaximumTime();
      adjustTemperature(instructions[currentInstructionIdx].temperature);
      adjustFanSpeed(instructions[currentInstructionIdx].fanSpeed);
    }
  }

  if (triggerTestOnOff) {
    triggerTestOnOff = false;
    if (ServoMode) executeServoPress(ServoOnOff, testServoVal);
    else executeDigitalPress(OnOffPin);
  }
  if (triggerTestFan) {
    triggerTestFan = false;
    if (ServoMode) executeServoPress(ServoFan, testServoVal);
    else executeDigitalPress(FanPin);
  }
  if (triggerTestMin) {
    triggerTestMin = false;
    minimumTimeDuration = testServoVal;
    setMinimumTime();
  }
  if (triggerTestMax) {
    triggerTestMax = false;
    maximumTimeDuration = testServoVal;
    setMaximumTime();
  }
  if (triggerTestTemp) {
    triggerTestTemp = false;
    if (ServoMode) {
      switch(testTempTarget) {
        case 150: ratio150C = testTempValue; break;
        case 160: ratio160C = testTempValue; break;
        case 170: ratio170C = testTempValue; break;
        case 180: ratio180C = testTempValue; break;
        case 190: ratio190C = testTempValue; break;
        case 200: ratio200C = testTempValue; break;
        case 210: ratio210C = testTempValue; break;
        case 220: ratio220C = testTempValue; break;
        case 230: ratio230C = testTempValue; break;
        case 240: ratio240C = testTempValue; break;
      }
    }
    adjustTemperature(testTempTarget);
  }

  if (killSwitchPressed) {
    killSwitchPressed = false; 
    static unsigned long lastKillSwitchPress = 0;
    
    if (millis() - lastKillSwitchPress > 250) { 
      lastKillSwitchPress = millis();
      
      if (currentState == Roasting) {
        if (!awaitingCoolDownConfirm) {
          awaitingCoolDownConfirm = true;
          killSwitchPromptTime = millis(); 
        } else {
          triggerImmediateCooldown();
        }
        updateOledDisplay();
      }
    }
  }

  if (currentState == Roasting && awaitingCoolDownConfirm) {
    if (millis() - killSwitchPromptTime >= 5000UL) { 
      awaitingCoolDownConfirm = false;
      if (DebugLevel >= 1) {
        Serial.printf("[%s] [Kill Switch] Confirmation timed out after 5 seconds. Returning to Roasting.\n", getFormattedTime(totalRemainingTimeSec).c_str());
      }
      updateOledDisplay(); 
    }
  }

  if (currentState != Roasting) {
    awaitingCoolDownConfirm = false;
  }

  unsigned long currentMillis = millis();

  // Log values every 10 seconds during active Roasting state
  if (currentState == Roasting && !isPaused) {
    if (currentMillis - lastLogTime >= 10000) {
      lastLogTime = currentMillis;
      logRoastDataPoint();
    }
  }

  if (!isPaused && (currentState == Roasting || currentState == Cooldown)) {

    if (currentState == Roasting) {
      unsigned long elapsed = currentMillis - stepTimer;
      unsigned long targetScale = 1000UL; 
      
      long calculatedRem = (long)instructions[currentInstructionIdx].timeInSeconds - (elapsed / targetScale);
      currentRemainingTimeSec = (calculatedRem < 0) ? 0 : calculatedRem;
      
      recalculateDynamicRemainingTime();

      if (elapsed >= stepDuration) {
        currentInstructionIdx++;
        if (currentInstructionIdx < instructionCount) {
          stepTimer = millis();
          unsigned long nextSecs = instructions[currentInstructionIdx].timeInSeconds;
          stepDuration = nextSecs * 1000UL;
          currentRemainingTimeSec = nextSecs;
          adjustTemperature(instructions[currentInstructionIdx].temperature);
          adjustFanSpeed(instructions[currentInstructionIdx].fanSpeed);
        } else {
          if (DebugLevel >= 1) {
            Serial.printf("[%s] [Sequence] All instruction phases finished. Triggering Cool Down.\n", getFormattedTime(totalRemainingTimeSec).c_str());
          }

          if (ServoMode) executeServoPress(ServoOnOff, OnOffAngle); 
          else executeDigitalPress(OnOffPin);

          adjustTemperature(150); 
          setMinimumTime(); 
          currentState = Cooldown;
          
          rawProfileInput = beanName + "\n";
          for (int i = 0; i < instructionCount; i++) {
            int m = instructions[i].timeInSeconds / 60;
            int s = instructions[i].timeInSeconds % 60;
            char stepBuf[32];
            sprintf(stepBuf, "%02d:%02d %dC %dF\n", m, s, instructions[i].temperature, instructions[i].fanSpeed);
            rawProfileInput += String(stepBuf);
          }
          saveProfileToEEPROM();

          stepTimer = millis();
          stepDuration = 5 * 60 * 1000UL;
          currentRemainingTimeSec = 5 * 60;
          totalRemainingTimeSec = currentRemainingTimeSec;
        }
      }
    } else if (currentState == Cooldown) {
      unsigned long elapsed = currentMillis - stepTimer;
      unsigned long targetScale = 1000UL;
      
      long calculatedRem = (5 * 60) - (elapsed / targetScale);
      currentRemainingTimeSec = (calculatedRem < 0) ? 0 : calculatedRem;
      totalRemainingTimeSec = currentRemainingTimeSec;
      if (elapsed >= stepDuration) {
        currentState = Done;
        totalRemainingTimeSec = 0;
        if (DebugLevel >= 1) {
          Serial.printf("[%s] [Sequence] Cooldown sequence finished. Returning machine control back to user.\n", getFormattedTime(totalRemainingTimeSec).c_str());
        }
      }
    }
  }

  // OLED Refresh Daemon (Refresh every 1000 ms)
  if (currentMillis - lastOledUpdate >= 1000) {
    lastOledUpdate = currentMillis;
    updateOledDisplay();
  }

  // Logging Engine
  if (DebugLevel >= 1) {
    bool stateChanged = (currentState != lastLoggedState);
    bool stepChanged  = (currentInstructionIdx != lastInstructionLogged);
    
    if (stateChanged || stepChanged) {
      Serial.printf("[%s] [System Log] State: ", getFormattedTime(totalRemainingTimeSec).c_str());
      if (currentState == MENU_SELECTION) Serial.print("MENU_SELECTION");
      else if (currentState == Roasting) Serial.print("Roasting");
      else if (currentState == Cooldown) Serial.print("Cooldown");
      else if (currentState == Done) Serial.print("Done");
      
      if (currentState == Roasting) {
        Serial.printf(" | Step Index: %d/%d", currentInstructionIdx + 1, instructionCount);
        Serial.printf(" | Target Instruction Time: %lu sec", instructions[currentInstructionIdx].timeInSeconds);
        Serial.printf(" | Target Temp: %dC | Target Fan: %d", instructions[currentInstructionIdx].temperature, instructions[currentInstructionIdx].fanSpeed);
      }
      Serial.println();
      
      lastLoggedState = currentState;
      lastInstructionLogged = currentInstructionIdx;
    }
  }
  
  yield();
}