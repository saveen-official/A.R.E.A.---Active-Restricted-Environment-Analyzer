// ═══════════════════════════════════════════════════════════════
//  SENTINEL RF — ESP32-S3 Wired (USB Serial) Master System
// ═══════════════════════════════════════════════════════════════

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
const float RF_THRESHOLD_DBM = -40.0;
float SOUND_THRESHOLD_DB = 55.0;

int systemBaseline = 2500; // This will hold the "quiet" value captured at boot

// ── Non-blocking sound sampler state ─────────────────────────
int   soundPeakMax    = 0;
int   soundPeakMin    = 4095;
unsigned long soundWindowStart = 0;
float currentSoundDb  = 0.0; 
int   soundTriggerCount = 0;

unsigned long rfSum = 0;
unsigned long rfSampleCount = 0;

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

  // Capture the ambient RF environment for 1 second
  long sum = 0;
  for(int i = 0; i < 50; i++) {
    sum += analogRead(PIN_RF_SENSOR);
    delay(20);
  }
  systemBaseline = sum / 50; // Set this as our "0" point
  Serial.print("[SYSTEM] Baseline captured at: ");
  Serial.println(systemBaseline);
  
  lcd.clear();

  // ── DRAW STATIC UI SHELL (Prevents Screen Flicker) ──
  lcd.setCursor(0, 0); lcd.print("RF:[     ]");
  lcd.setCursor(0, 1); lcd.print("Noise:");
  lcd.setCursor(10, 1); lcd.print("dB");
  lcd.setCursor(0, 2); lcd.print("PIR:");
  lcd.setCursor(0, 3); lcd.print("Alert:");

  soundWindowStart = millis();
}

// ── Helper: Map dBm to 0-5 bars ──────────────────────────────
int getSignalBars(float dbm) {
  if (dbm >= 8.0) return 5; 
  if (dbm >= 6.0) return 4;
  if (dbm >= 4.0) return 3;
  if (dbm >= 2.0) return 2;
  if (dbm >= 1.0) return 1;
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
  
  rfSum += analogRead(PIN_RF_SENSOR);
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
  
    // 1. Calculate the true running average over the last 100ms window
    int rfAdc = 4095; 
    if (rfSampleCount > 0) {
      rfAdc = rfSum / rfSampleCount;
    }
    
    
    // Reset our sample collectors immediately for the next window
    rfSum = 0;
    rfSampleCount = 0;

    // 2. CORRECTLY ORDERED INVERTED THRESHOLDS
    // Since your sensor drops on signal, RAW_DETECT is the small number, RAW_CLEAR is the big number
    int RAW_CLEAR = systemBaseline;        // Ambient room noise at boot (e.g., ~2500)
    int RAW_DETECT = systemBaseline - 200; // Expected drop ceiling when phone bursts (e.g., ~2100)
    
    // 3. FIXED CONSTRAINT (Smaller parameter absolute value MUST come first)
    int safeAdc = constrain(rfAdc, RAW_DETECT, RAW_CLEAR);
    
    // 4. FIXED INVERTED MAP (High baseline value = 0% | Low drop value = 100%)
    float normalizedRf = map(safeAdc, RAW_CLEAR, RAW_DETECT, 0, 100);
    float rfDbm = normalizedRf / 10.0f;
    
    int bars = getSignalBars(rfDbm); 
    bool pirState = digitalRead(PIN_PIR);

    const float RF_SENSITIVITY_THRESHOLD = 1.0;
    bool rfDetected = (rfDbm >= RF_SENSITIVITY_THRESHOLD);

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
    doc["rfRaw"] = rfAdc;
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
