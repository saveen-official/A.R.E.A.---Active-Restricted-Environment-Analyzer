# A.R.E.A - Active Restricted Environment Analyzer 📡🔒

**A.R.E.A** (running the Sentinel RF core) is an autonomous, highly sensitive security and monitoring system designed to detect unauthorized mobile device usage, monitor ambient noise levels, and detect physical tampering in restricted environments.

## 🎯 Core Purpose & Real-World Use Cases
A.R.E.A is engineered to maintain security and integrity in sensitive locations by continuously analyzing the electromagnetic and acoustic environment. 

**Primary Applications:**
* **Examination Halls:** Prevent cheating by detecting unauthorized LTE/cellular bursts from hidden smartphones.
* **Prisons & Correctional Facilities:** Establish integrity by locating contraband communication devices.
* **Corporate & Government:** Protect confidentiality in restricted, high-security meeting environments.

## ✨ Key Features
* **Dynamic RF Auto-Zeroing:** The system captures the ambient baseline electromagnetic noise at boot and dynamically tracks voltage drops via an AD8318 Logarithmic Amplifier to catch micro-bursts of LTE/cellular data transmissions.
* **Acoustic Threshold Monitoring:** Real-time decibel tracking using a KY-037 sensor with remote threshold adjustment via the dashboard.
* **Tamper & Motion Security:** 3x PIR sensors provide overlapping coverage to detect physical movement or tampering with the hardware.
* **Multi-Channel Alerts:** Pushes real-time metrics to a React dashboard while simultaneously dispatching critical alerts via SMS (SIM900A) and the Telegram API.
* **Local Data Logging:** All telemetry and alert events are securely stored in a local SQLite database for historical auditing.

---

## 🛠️ Hardware Architecture

### Components Used
* **Microcontroller:** ESP32-S3 (Master System)
* **RF Sensor:** AD8318 Logarithmic RF Power Detector 
* **Sound Sensor:** KY-037 Microphone Module
* **Motion Sensors:** 3x Standard HC-SR501 PIR Modules
* **Communications:** SIM900A GSM/GPRS Module
* **Display:** 16x4 I2C LCD Display
* **Indicators:** Active Buzzer, Yellow (Tamper) LED, Bright Red (Sound) LED

### 🔌 Pinout & Wiring Guide
*Note: All modules must share a common Ground (GND) with the ESP32-S3 to ensure accurate analog readings.*

| Component | ESP32-S3 Pin | Notes |
| :--- | :--- | :--- |
| **AD8318 RF (VOUT)** | `GPIO 5` | Shared GND is critical for stable ADC readings. |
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

## 💻 Software & Tech Stack

The architecture is split across a microcontroller firmware layer, a Node.js middleware server, and a React frontend.

**1. ESP32 Firmware (C++)**
Utilizes a non-blocking fast-lane/slow-lane loop architecture to sample analog pins continuously while safely pushing I2C and Serial JSON updates every 100ms.
* `ArduinoJson` (Payload packaging)
* `LiquidCrystal_I2C` (Local UI)

**2. Backend Server (Node.js)**
Intercepts the USB Serial stream, logs data, and routes notifications.
* `express` (REST API routing)
* `socket.io` (Bi-directional real-time telemetry)
* `better-sqlite3` (Local event and history logging)
* `serialport` (Hardware communication)

**3. Frontend Dashboard (React.js)**
A responsive, real-time UI featuring a live RF gauge, interactive sparkline charts, and remote environment controls.

---

## 🚀 Future Roadmap
- [ ] **Mesh Networking Integration:** Transition from standalone units to an interconnected mesh network. This will allow dozens of A.R.E.A systems in adjacent rooms to report back to a single, centralized administrator dashboard for massive facility monitoring.

---

## 🤝 Credits & Team
This system was designed, engineered, and brought to life through the collaborative efforts of our project team:
* **Saveen Gimsara** (Me - repository owner)
* **Vinod Lakshan**
* **Thenuga Attygalle**
* **Bihandu Dulmin**

## 📄 License
This project is licensed under the MIT License - see the LICENSE file for details.
