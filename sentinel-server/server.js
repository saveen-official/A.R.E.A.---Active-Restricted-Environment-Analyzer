// ---------------------------------------------------------------
//  SENTINEL RF - Node.js Server (WIRED SERIAL VERSION - FIXED)
// ---------------------------------------------------------------

require("dotenv").config();
const express        = require("express");
const http           = require("http");
const { Server }     = require("socket.io");
const cors           = require("cors");
const path           = require("path");
const Database       = require("better-sqlite3");
const { SerialPort } = require("serialport");
const { ReadlineParser } = require("@serialport/parser-readline");

// ── Config ────────────────────────────────────────────────────
const PORT              = process.env.PORT                || 3000;
const RF_THRESH         = parseFloat(process.env.RF_THRESHOLD)    || -40.0;
const SOUND_THRESH      = parseInt(process.env.SOUND_THRESHOLD)   || 70;
const ROOM_NAME         = process.env.ROOM_NAME           || "Exam Hall Room 01";
const INVIG_PHONE       = process.env.INVIGILATOR_PHONE   || "+94764574244";
const SERIAL_PATH       = process.env.SERIAL_PORT         || "/dev/ttyACM0";
const SERIAL_BAUD       = parseInt(process.env.SERIAL_BAUD) || 115200;

// ── Notification Preferences State ────────────────────────────
let notifyPrefs = { 
  sms: true, 
  telegram: true 
};

// ── Express + Socket.IO ───────────────────────────────────────
const app        = express();
const httpServer = http.createServer(app);
const io         = new Server(httpServer, { cors: { origin: "*" } });

app.use(cors());
app.use(express.json());
app.use(express.static(path.join(__dirname, "public")));

// ── SQLite ────────────────────────────────────────────────────
const db = new Database("sentinel.db");
db.exec(`
  CREATE TABLE IF NOT EXISTS events (
    id INTEGER PRIMARY KEY AUTOINCREMENT, type TEXT NOT NULL,
    dbm REAL NOT NULL, sound_raw INTEGER NOT NULL, pir INTEGER NOT NULL,
    room TEXT NOT NULL, timestamp TEXT NOT NULL, sms_sent INTEGER DEFAULT 0
  );
  CREATE TABLE IF NOT EXISTS sensor_log (
    id INTEGER PRIMARY KEY AUTOINCREMENT, dbm REAL,
    sound_raw INTEGER, pir INTEGER, timestamp TEXT
  );
`);

const insertEvent     = db.prepare(`INSERT INTO events (type,dbm,sound_raw,pir,room,timestamp,sms_sent) VALUES (@type,@dbm,@sound_raw,@pir,@room,@timestamp,@sms_sent)`);
const insertSensorLog = db.prepare(`INSERT INTO sensor_log (dbm,sound_raw,pir,timestamp) VALUES (@dbm,@sound_raw,@pir,@timestamp)`);
const getRecentEvents = db.prepare(`SELECT * FROM events ORDER BY id DESC LIMIT 50`);
const getStats        = db.prepare(`SELECT COUNT(CASE WHEN type='PHONE' THEN 1 END) AS phone_count, COUNT(CASE WHEN type='TAMPER' THEN 1 END) AS tamper_count, COUNT(*) AS total FROM events`);

// ── Serial Port ───────────────────────────────────────────────
let espConnected = false;

const port = new SerialPort({
  path:     SERIAL_PATH,
  baudRate: SERIAL_BAUD,
  autoOpen: false,
});

const parser = port.pipe(new ReadlineParser({ delimiter: "\r\n" }));

port.open((err) => {
  if (err) {
    console.error(`\n[SERIAL] Cannot open ${SERIAL_PATH}: ${err.message}`);
    return;
  }
  espConnected = true;
  console.log(`[SERIAL] Connected on ${SERIAL_PATH} at ${SERIAL_BAUD} baud`);
  io.emit("serial_status", { connected: true });
});

// ── Timing state ──────────────────────────────────────────────
let lastDbWrite   = 0;
let lastUiUpdate  = 0;

parser.on("data", (line) => {
  const trimmed = line.trim();
  if (!trimmed.startsWith("{")) return;

  let parsed;
  try {
    parsed = JSON.parse(trimmed);
  } catch {
    return;
  }

  //Skip log-only packets — just print them to console
  if (parsed.log) {
    console.log("[ESP32 LOG]", parsed.log);
    return;
  }

  const { bars, dbm, sound, pir, alert: alertType } = parsed;
  const timestamp = new Date().toISOString();
  const now       = Date.now();

  if (now - lastUiUpdate >= 200) {
    io.emit("sensor_update", {
      bars,
      dbm,
      sound,
      pir:       !!pir,
      timestamp,
      alertType: alertType || "NONE",
    });
    lastUiUpdate = now;
  }

  if (now - lastDbWrite >= 1000) {
    insertSensorLog.run({ dbm, sound_raw: sound ?? 0, pir: pir ? 1 : 0, timestamp });
    lastDbWrite = now;
  }

  if (alertType === "PHONE" || alertType === "TAMPER") {
    handleAlert({ type: alertType, dbm, sound, pir, timestamp });
  }
});

port.on("close", () => {
  espConnected = false;
  console.log("[SERIAL] Hardware disconnected");
  io.emit("serial_status", { connected: false });
});

port.on("error", (err) => {
  console.error("[SERIAL] Port error:", err.message);
});

// ── Alert handler ─────────────────────────────────────────────
const alertCooldowns = {};

function handleAlert({ type, dbm, sound, pir, timestamp }) {
  const now = Date.now();
  if (alertCooldowns[type] && now - alertCooldowns[type] < 10000) return;
  alertCooldowns[type] = now;

  const result = insertEvent.run({
    type, dbm, sound_raw: sound ?? 0,
    pir: pir ? 1 : 0, room: ROOM_NAME, timestamp, 
    sms_sent: notifyPrefs.sms ? 1 : 0,
  });
  console.log(`[ALERT] ${type} — Signal: ${dbm} dBm, Sound: ${sound} dB, ID: ${result.lastInsertRowid}`);

  const event = {
    id:      result.lastInsertRowid,
    type, dbm, sound,
    pir:     !!pir,
    room:    ROOM_NAME,
    timestamp,
    timeStr: new Date(timestamp).toLocaleTimeString("en-GB"),
  };

  io.emit("alert", event);

  // SMS Routing
  if (notifyPrefs.sms && espConnected) {
    const msg = type === "PHONE"
      ? `SENTINEL ALERT: Mobile phone detected in ${ROOM_NAME}. Signal: ${dbm} dBm, Sound: ${sound}dB. Time: ${event.timeStr}`
      : `SENTINEL WARNING: Tamper attempt at ${ROOM_NAME}. Time: ${event.timeStr}`;

    port.write(`SMS:${INVIG_PHONE}:${msg}\n`, (err) => {
      if (err) console.error("[SMS] Write error:", err.message);
      else console.log("[ALERT] SMS triggered.");
    });
  } else {
    console.log("[ALERT] SMS skipped (disabled or disconnected).");
  }

  // Telegram Routing
  if (notifyPrefs.telegram) {
    const tgramMsg = type === "PHONE"
      ? `🚨 *SENTINEL ALERT*\nMobile phone detected in *${ROOM_NAME}*!\n\n📡 *Signal:* ${dbm} dBm\n🔊 *Sound:* ${sound} dB\n🕒 *Time:* ${event.timeStr}`
      : `⚠️ *SENTINEL WARNING*\nTamper attempt at *${ROOM_NAME}* device.\n\n🕒 *Time:* ${event.timeStr}`;
    sendTelegramMessage(tgramMsg);
    console.log("[ALERT] Telegram triggered.");
  } else {
    console.log("[ALERT] Telegram skipped (disabled).");
  }
}

// ── Telegram ──────────────────────────────────────────────────
async function sendTelegramMessage(text) {
  const token  = process.env.TELEGRAM_BOT_TOKEN;
  const chatId = process.env.TELEGRAM_CHAT_ID;
  if (!token || !chatId) return;
  try {
    await fetch(`https://api.telegram.org/bot${token}/sendMessage`, {
      method:  "POST",
      headers: { "Content-Type": "application/json" },
      body:    JSON.stringify({ chat_id: chatId, text, parse_mode: "Markdown" }),
    });
  } catch (err) {
    console.error("[TELEGRAM] Failed:", err.message);
  }
}

// ── REST API ──────────────────────────────────────────────────
app.get("/api/events",  (req, res) => res.json({ success: true, events: getRecentEvents.all() }));
app.get("/api/stats",   (req, res) => res.json({ success: true, stats: getStats.get() }));
app.get("/api/history", (req, res) => {
  const limit = parseInt(req.query.limit) || 100;
  res.json({
    success: true,
    history: db.prepare("SELECT dbm,sound_raw,pir,timestamp FROM sensor_log ORDER BY id DESC LIMIT ?")
               .all(limit).reverse(),
  });
});
app.get("/api/status",  (req, res) => res.json({
  success:    true,
  connection: espConnected ? `USB Serial (${SERIAL_PATH})` : "Disconnected",
  room:       ROOM_NAME,
  rf_threshold_dbm: RF_THRESH,
}));
app.get("*", (req, res) =>
  res.sendFile(path.join(__dirname, "public", "index.html"))
);

// ── WebSocket ─────────────────────────────────────────────────
io.on("connection", (socket) => {
  socket.emit("serial_status", { connected: espConnected });
  socket.emit("history",       { events: getRecentEvents.all() });

  socket.on("update_sound_threshold", (newThreshold) => {
    console.log(`[Config] New Sound Threshold received: ${newThreshold} dB`);
    // Forward it down the USB Serial line to the ESP32-S3
    // We append a newline character '\n' so the Arduino readStringUntil('\n') catches it
    port.write(`SET_SOUND_THRES:${newThreshold}\n`, (err) => {
      if (err) {
        console.error("Error writing threshold to serial port:", err.message);
      }
    });
  });
  
  // 1. Send the current switch states to the dashboard when it connects
  socket.emit("notify_prefs", notifyPrefs);

  // 2. Listen for the dashboard toggling a switch
  socket.on("update_prefs", (newPrefs) => {
    notifyPrefs = { ...notifyPrefs, ...newPrefs };
    console.log("[SETTINGS] Notification Preferences Updated:", notifyPrefs);
    // Broadcast the new state to all connected clients
    io.emit("notify_prefs", notifyPrefs); 
  });
});

// ── Start ─────────────────────────────────────────────────────
httpServer.listen(PORT, "0.0.0.0", () => {
  console.log("╔══════════════════════════════════════════╗");
  console.log("║    SENTINEL RF SERVER ONLINE (WIRED)     ║");
  console.log("╠══════════════════════════════════════════╣");
  console.log(`║  Dashboard : http://localhost:${PORT}       ║`);
  console.log(`║  Serial    : ${SERIAL_PATH.padEnd(28)}║`);
  console.log(`║  Room      : ${ROOM_NAME.padEnd(28)}║`);
  console.log("╚══════════════════════════════════════════╝");
  console.log("\n[DB] sentinel.db ready");
});