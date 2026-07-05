// ══════════════════════════════════════════════════════════════
//  SENTINEL RF — ESP32-S3 Wired (USB Serial) Master System
// ══════════════════════════════════════════════════════════════

#include <ArduinoJson.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <HardwareSerial.h>

HardwareSerial sim900a(1);
LiquidCrystal_I2C lcd(0x27, 16, 4);

// ── Pin definitions ───────────────────────────────────────────
#define PIN_RF_SENSOR    5
#define PIN_SOUND        7
#define PIN_PIR         13
#define PIN_BUZZER      16
#define PIN_LED_SOUND   17 // Dedicated Bright LED for Sound Threshold
#define PIN_LED_YELLOW  18
#define PIN_SIM_RX      10
#define PIN_SIM_TX      11
#define I2C_SDA          8
#define I2C_SCL          9

// ── Thresholds ────────────────────────────────────────────────
const float RF_THRESHOLD_DBM = -40.0;   // Matches server RF_THRESH; tune if needed (-50 = more sensitive)
float SOUND_THRESHOLD_DB = 55.0;

// AD8318 transfer function (typical @ ~2.4 GHz — calibrate against your module)
const float RF_ADC_FULL_SCALE        = 4095.0f;
const float RF_ADC_VOLTAGE           = 3.3f;
const float AD8318_SLOPE_V_PER_DBM   = -0.025f;  // −25 mV/dB
float AD8318_INTERCEPT_V             = 2.5f;     // adjust if readings are offset
const int   RF_ADC_DROP_THRESHOLD    = 60;       // ADC counts below ambient = burst detected

float rfAmbient    = 2500.0f;  // Slow-tracking quiet-room baseline
int   systemBaseline = 2500;   // Boot snapshot for debug / LCD

// ── Non-blocking sound sampler state ─────────────────────────
int   soundPeakMax    = 0;
int   soundPeakMin    = 4095;
unsigned long soundWindowStart = 0;
float currentSoundDb  = 0.0; 
int   soundTriggerCount = 0;

// RF burst capture — track MINIMUM ADC (AD8318 drops voltage when RF rises)
int rfMin           = 4095;
int rfSampleCount   = 0;

// ── Alert cooldown state ──────────────────────────────────────
unsigned long lastPhoneAlert  = 0;
unsigned long lastTamperAlert = 0;
const unsigned long ALERT_COOLDOWN = 3000; 

// ── Output timer state ────────────────────────────────────────
unsigned long buzzerOffTime     = 0;
unsigned long yellowLedOffTime  = 0;
unsigned long soundLedOffTime   = 0;
bool buzzerActive     = false;
bool yellowLedActive  = false;
bool soundLedActive   = false;

// ── Timing ────────────────────────────────────────────────────
unsigned long lastJsonSend = 0;
unsigned long lastLcdUpdate = 0;
const unsigned long JSON_INTERVAL = 100; // Fast lane for React
const unsigned long LCD_INTERVAL = 500;  // Slow lane to stop I2C Choke

// ── SMS ───────────────────────────────────────────────────────
void sendSMS(String number, String text) {
  lcd.setCursor(0, 3);
  lcd.print("SENDING SMS...  ");
  sim900a.println("AT+CMGF=1");
  delay(200);
  sim900a.println("AT+CMGS=\"" + number + "\"");
  delay(200);
  sim900a.print(text);
  delay(200);
  sim900a.write(26); 
  Serial.println("[SMS] Sent to: " + number);
  delay(2000);
  lcd.setCursor(0, 3);
  lcd.print("                ");
}

// ── Setup ─────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  Serial.setTimeout(10);

  pinMode(PIN_PIR,        INPUT);
  pinMode(PIN_BUZZER,     OUTPUT);
  pinMode(PIN_LED_YELLOW, OUTPUT);
  pinMode(PIN_LED_SOUND,  OUTPUT);

  digitalWrite(PIN_BUZZER,     LOW);
  digitalWrite(PIN_LED_YELLOW, LOW);
  digitalWrite(PIN_LED_SOUND,  LOW);

  // ── Explicitly configure ESP32-S3 ADC Peripheral ────────────
  analogReadResolution(12);                         // Force 12-bit resolution (0-4095)
  analogSetPinAttenuation(PIN_RF_SENSOR, ADC_11db); // Full 0-3.3V range for RF
  analogSetPinAttenuation(PIN_SOUND,     ADC_11db); // Full 0-3.3V range for Sound

  Wire.begin(I2C_SDA, I2C_SCL);
  lcd.init();
  lcd.backlight();
  lcd.noCursor();    // Stop cursor blinking
  lcd.noBlink();     // Stop text block blinking
  lcd.clear();
  
  lcd.setCursor(0, 0);
  lcd.print("SENTINEL V3.7   "); 
  lcd.setCursor(0, 1);
  lcd.print("Wired USB Mode  ");

  sim900a.begin(9600, SERIAL_8N1, PIN_SIM_RX, PIN_SIM_TX);
  delay(1000);

  // Capture ambient RF for 2 seconds — keep phones away during boot
  long sum = 0;
  for (int i = 0; i < 100; i++) {
    sum += analogRead(PIN_RF_SENSOR);
    delay(20);
  }
  systemBaseline = sum / 100;
  rfAmbient = (float)systemBaseline;

  // Calibrate dBm from measured quiet-room voltage (assume ~-55 dBm at boot)
  const float AMBIENT_DBM_AT_BOOT = -55.0f;
  float bootVoltage = (systemBaseline / RF_ADC_FULL_SCALE) * RF_ADC_VOLTAGE;
  AD8318_INTERCEPT_V = bootVoltage - (AD8318_SLOPE_V_PER_DBM * AMBIENT_DBM_AT_BOOT);

  Serial.print("[SYSTEM] Baseline captured at: ");
  Serial.println(systemBaseline);
  Serial.print("[SYSTEM] Calibrated intercept V: ");
  Serial.println(AD8318_INTERCEPT_V, 3);
  
  lcd.clear();

  // ── DRAW STATIC UI SHELL (Prevents Screen Flicker) ──
  lcd.setCursor(0, 0); lcd.print("RF:[     ]");
  lcd.setCursor(0, 1); lcd.print("Noise:");
  lcd.setCursor(10, 1); lcd.print("dB");
  lcd.setCursor(0, 2); lcd.print("PIR:");
  lcd.setCursor(0, 3); lcd.print("Alert:");

  soundWindowStart = millis();
}

// ── AD8318: ADC count → estimated input power (dBm) ───────────
float adcToPinDbm(int adc) {
  float voltage = (adc / RF_ADC_FULL_SCALE) * RF_ADC_VOLTAGE;
  return (voltage - AD8318_INTERCEPT_V) / AD8318_SLOPE_V_PER_DBM;
}

// ── Map real dBm to 0-5 bars (stronger / less-negative = more bars) ──
int getSignalBars(float dbm) {
  if (dbm >= -35.0f) return 5;
  if (dbm >= -45.0f) return 4;
  if (dbm >= -50.0f) return 3;
  if (dbm >= -55.0f) return 2;
  if (dbm >= -60.0f) return 1;
  return 0;
}

// ── Main loop ─────────────────────────────────────────────────
void loop() {
  unsigned long now = millis();

  // ── NON-BLOCKING SERIAL PARSER ──
  while (Serial.available() > 0) {
    String incoming = Serial.readStringUntil('\n');
    incoming.trim();
    
    if (incoming.length() == 0) continue;

    if (incoming.startsWith("SMS:")) {
      int fc = incoming.indexOf(':');
      int sc = incoming.indexOf(':', fc + 1);
      if (fc > 0 && sc > 0) {
        sendSMS(incoming.substring(fc + 1, sc), incoming.substring(sc + 1));
      }
    }
    else if (incoming.startsWith("SET_SOUND_THRES:")) {
      int separatorIndex = incoming.indexOf(':');
      if (separatorIndex > 0) {
        String valueStr = incoming.substring(separatorIndex + 1);
        float parsedThreshold = valueStr.toFloat();
        
        if (parsedThreshold >= 40.0f && parsedThreshold <= 90.0f) {
          SOUND_THRESHOLD_DB = parsedThreshold;
          
          String logMsg = "{\"log\":\"Threshold updated to " + String(SOUND_THRESHOLD_DB) + " dB\"}";
          Serial.println(logMsg);
        }
      }
    }
  }

  int sample = analogRead(PIN_SOUND);
  if (sample > soundPeakMax) soundPeakMax = sample;
  if (sample < soundPeakMin) soundPeakMin = sample;
  
  int rfSample = analogRead(PIN_RF_SENSOR);
  if (rfSample < rfMin) rfMin = rfSample;
  rfSampleCount++;

  if (now - soundWindowStart >= 50) {
    int peakToPeak = soundPeakMax - soundPeakMin;
    float targetDb = 0.0f;
    
    const float BASELINE_NOISE_OFFSET = 20.0f; 

    if (peakToPeak > 2) {
      targetDb = (20.0f * log10f((float)peakToPeak)) + 15.0f - BASELINE_NOISE_OFFSET;
    } else {
      targetDb = 0.0f; // Baseline for a quiet library
    }

    currentSoundDb = (currentSoundDb * 0.8f) + (targetDb * 0.2f);
    currentSoundDb = constrain(currentSoundDb, 0.0f, 110.0f);

    if (currentSoundDb >= SOUND_THRESHOLD_DB) {
      soundTriggerCount++; 
      if (soundTriggerCount >= 3) { 
        digitalWrite(PIN_LED_SOUND, HIGH);
        soundLedActive = true;
        soundLedOffTime = now + 2000; 
        soundTriggerCount = 0;
      }
    } else {
      soundTriggerCount = 0;
    }

    soundPeakMax     = 0;
    soundPeakMin     = 4095;
    soundWindowStart = now;
  }

  if (buzzerActive     && now >= buzzerOffTime)     { digitalWrite(PIN_BUZZER,     LOW); buzzerActive     = false; }
  if (yellowLedActive  && now >= yellowLedOffTime)  { digitalWrite(PIN_LED_YELLOW, LOW); yellowLedActive  = false; }
  if (soundLedActive   && now >= soundLedOffTime)   { digitalWrite(PIN_LED_SOUND,  LOW); soundLedActive   = false; }

 // ── 4. THE SLOW LANE: Sensors & UI (Every 100ms) ──────────
  if (now - lastJsonSend >= JSON_INTERVAL) {
    lastJsonSend = now;
  
    // 1. Use lowest ADC in window — catches brief phone TX bursts (AD8318 drops on RF)
    int rfBurstAdc = 4095;
    if (rfSampleCount > 0) {
      rfBurstAdc = rfMin;
    }
    rfMin = 4095;
    rfSampleCount = 0;

    // 2. Burst drop vs slow ambient baseline
    int adcDrop = (int)(rfAmbient + 0.5f) - rfBurstAdc;

    // 3. Real dBm from AD8318 transfer function
    float rfDbm = adcToPinDbm(rfBurstAdc);

    // 4. Detect on burst drop only (relative to tracked ambient)
    bool rfDetected = (adcDrop >= RF_ADC_DROP_THRESHOLD);

    // 5. Always track ambient — slow when detecting, faster when quiet
    if (rfDetected) {
      rfAmbient = (rfAmbient * 0.999f) + ((float)rfBurstAdc * 0.001f);
    } else {
      rfAmbient = (rfAmbient * 0.95f) + ((float)rfBurstAdc * 0.05f);
    }

    int bars = getSignalBars(rfDbm);
    bool pirState = digitalRead(PIN_PIR);

    String alertType = "NONE";

    // ── ALERT CONTROL LOGIC ──
    if (rfDetected && (now - lastPhoneAlert >= ALERT_COOLDOWN)) {
      alertType = "PHONE";
      lastPhoneAlert = now;
      digitalWrite(PIN_BUZZER, HIGH); buzzerActive = true; buzzerOffTime = now + 3000;
    } else if (pirState && (now - lastTamperAlert >= ALERT_COOLDOWN)) {
      alertType = "TAMPER";
      lastTamperAlert = now;
      digitalWrite(PIN_BUZZER, HIGH); buzzerActive = true; buzzerOffTime = now + 3000;
      digitalWrite(PIN_LED_YELLOW, HIGH); yellowLedActive = true; yellowLedOffTime = now + 5000;
    } else {
      alertType = "NONE";
    }
  
    // ── JSON PACKET STREAM OUT ──
    StaticJsonDocument<200> doc;
    doc["bars"]  = bars;
    doc["dbm"]   = (int)rfDbm;
    doc["rfRaw"] = rfBurstAdc;
    doc["drop"]  = adcDrop;
    doc["sound"] = (int)currentSoundDb;
    doc["pir"]   = pirState ? 1 : 0;
    doc["alert"] = alertType;
  
    String output;
    serializeJson(doc, output);
    Serial.println(output);

    // ── LOCAL LCD REFRESH ──
    if (now - lastLcdUpdate >= LCD_INTERVAL) {
      lastLcdUpdate = now;

      int displayBars = rfDetected ? bars : 0;
      
      String barString = "";
      for(int i=0; i<5; i++) barString += (i < displayBars) ? "|" : " ";
      
      lcd.setCursor(4, 0); 
      lcd.print(barString);
      lcd.setCursor(11, 0); 
      lcd.print(rfDetected ? " !!!" : "OK   ");
      
      lcd.setCursor(7, 1); 
      int snd = (int)currentSoundDb;
      if (snd < 100) lcd.print(" "); 
      if (snd < 10)  lcd.print(" "); 
      lcd.print(snd);
      
      lcd.setCursor(5, 2); 
      lcd.print(pirState ? "DETECTED" : "CLEAR   ");
      
      lcd.setCursor(7, 3); 
      lcd.print(alertType); 
      for(int i = alertType.length(); i < 9; i++) lcd.print(" ");
    }
  }
}
