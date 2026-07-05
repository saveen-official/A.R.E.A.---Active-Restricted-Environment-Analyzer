# A.R.E.A - Active Restricted Environment Analyzer 📡🔒

**A.R.E.A** (running the Sentinel RF core) is an autonomous, highly sensitive security and monitoring system designed to detect unauthorized mobile device usage, monitor ambient noise levels, and detect physical tampering in restricted environments.

## 🎯 Core Purpose & Real-World Use Cases
A.R.E.A is engineered to maintain security and integrity in sensitive locations by continuously analyzing the electromagnetic and acoustic environment. 

**Primary Applications:**
* **Examination Halls:** Prevent cheating by detecting unauthorized LTE/cellular bursts from hidden smartphones.
* **Prisons & Correctional Facilities:** Establish integrity by locating contraband communication devices.
* **Corporate & Government:** Protect confidentiality in restricted, high-security meeting environments (SCIFs).

## ✨ Key Features
* **Dynamic RF Auto-Zeroing:** The system captures the ambient baseline electromagnetic noise at boot and dynamically creates a moving-average detection window, completely eliminating false positives from background interference.
* **Cellular Burst Detection:** Utilizes an AD8318 Logarithmic Amplifier to catch micro-bursts of LTE/cellular data transmissions.
* **Acoustic Threshold Monitoring:** Real-time decibel tracking using a KY-037 sensor with non-blocking sample windows to trigger alerts if noise exceeds designated limits.
* **Tamper & Motion Security:** 3x PIR sensors provide overlapping coverage to detect physical movement or tampering with the hardware.
* **Multi-Channel Alerts:** Pushes JSON data to a React-based Web Dashboard while simultaneously dispatching critical alerts via SMS and Telegram via a SIM900A module.

---

## 🛠️ Hardware Architecture

### Components Used
* **Microcontroller:** ESP32-S3 (Master System)
* **RF Sensor:** AD8318 Logarithmic RF Detector (Powered via 5V/9V for max dynamic range)
* **Sound Sensor:** KY-037 Microphone Module
* **Motion Sensors:** 3x Standard PIR Modules
* **Communications:** SIM900A GSM/GPRS Module
* **Display:** 16x4 I2C LCD Display
* **Indicators:** Active Buzzer, Yellow (Tamper) LED, Bright (Sound) LED

### 🔌 Pinout & Wiring Guide
*Note: All modules must share a common Ground (GND) with the ESP32-S3 to ensure accurate analog readings.*

| Component | ESP32-S3 Pin | Notes |
| :--- | :--- | :--- |
| **AD8318 RF (VOUT)** | `GPIO 6` | Requires strict 5V+ on VCC. Shared GND is critical. |
| **KY-037 Sound (A0)** | `GPIO 7` | Analog output for peak-to-peak dB math. |
| **PIR Sensors (OUT)** | `GPIO 13` | Wire the 3 PIR data pins in parallel (OR configuration). |
| **SIM900A (TX)** | `GPIO 10` | Connects to ESP32 RX. |
| **SIM900A (RX)** | `GPIO 11` | Connects to ESP32 TX. |
| **I2C LCD (SDA)** | `GPIO 8` | |
| **I2C LCD (SCL)** | `GPIO 9` | |
| **Buzzer** | `GPIO 16` | Active high trigger. |
| **Sound Alert LED** | `GPIO 17` | |
| **Tamper Alert LED** | `GPIO 18` | |

---

## 💻 Software & Libraries

The ESP32-S3 firmware relies on a fast-lane/slow-lane loop architecture to sample analog pins at maximum CPU speed while safely pushing I2C and Serial JSON updates every 100ms without blocking.

**Required Arduino Libraries:**
* [`ArduinoJson`](https://arduinojson.org/) (For packaging React dashboard payloads)
* [`LiquidCrystal_I2C`](https://github.com/johnrickman/LiquidCrystal_I2C) (For the local UI)
* `Wire.h` (Built-in I2C)
* `HardwareSerial.h` (Built-in for SIM900A AT Commands)

**Dashboard Ecosystem:**
* The ESP32 pushes a continuous JSON stream over Serial/USB.
* A **Node.js** backend intercepts the stream and pipes it to the frontend.
* A **React.js** web dashboard visualizes the RF gauge, sound levels, and alert states in real-time.

---

## 🚀 Future Roadmap
- [ ] **Mesh Networking Integration:** Transition from standalone units to an interconnected mesh network (via ESP-NOW or standard Wi-Fi). This will allow dozens of A.R.E.A systems in adjacent rooms to report back to a single, centralized administrator dashboard for massive facility monitoring.
- [ ] **Battery Backup System:** Seamless failover to a Li-Po cell if primary facility power is cut.

---

## 🤝 Credits & Team
This system was designed, engineered, and brought to life through the collaborative efforts of our project team:
* **Vinod Lakshan**
* **Thenuga Attygalle**
* **Bihandu Dulmin**
* *(And the repository owner)*

## 📄 License
This project is licensed under the MIT License - see the LICENSE file for details.
