#include <WiFi.h>
#include <WebServer.h>
#include <PZEM004Tv30.h>
#include <DS1302.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include <time.h>

// ============================================================
// ESP32-C3 Smart Socket - Local HTTP Version
// No MQTT. Control via local web server.
// Pin mapping follows smartsocket.ino so wiring stays identical.
// ============================================================

// ----------------- GPIO CONFIG -----------------
#define RELAY_PIN 7
#define RED_LED_PIN 8
#define BLUE_LED_PIN 9
#define GREEN_LED_PIN 10

#define PZEM_RX_PIN 5
#define PZEM_TX_PIN 6

#define RTC_CE 4
#define RTC_IO 3
#define RTC_SCLK 2

// ----------------- WIFI CONFIG -----------------
const char *WIFI_SSID = "";
const char *WIFI_PASSWORD = "";


// ----------------- NTP CONFIG -----------------
const char *ntpServer = "pool.ntp.org";
const long gmtOffset_sec = 7 * 3600;
const int daylightOffset_sec = 0;

// ----------------- WEB / DEVICE -----------------
WebServer server(80);
Preferences preferences;

// ----------------- PZEM -----------------
HardwareSerial PZEMSerial(1);
PZEM004Tv30 pzem(PZEMSerial, PZEM_RX_PIN, PZEM_TX_PIN);

// ----------------- RTC -----------------
DS1302 rtc(RTC_CE, RTC_IO, RTC_SCLK);

// ----------------- STATE -----------------
bool relayState = false;
bool ntpSynced = false;
bool pzemError = false;

bool timerActive = false;
unsigned long timerStartMillis = 0;
unsigned long timerDurationMs = 0;

bool scheduleStartActive = false;
bool scheduleStopActive = false;
int schedStartHour = 0;
int schedStartMinute = 0;
int schedStopHour = 0;
int schedStopMinute = 0;
bool scheduleDailyMode = true;
int lastTriggeredDay = 0;
bool startTriggered = false;
bool stopTriggered = false;

unsigned long lastEnergyRead = 0;
unsigned long lastLedUpdate = 0;
unsigned long lastWiFiRetry = 0;

float currentVoltage = 0;
float currentCurrent = 0;
float currentPower = 0;
float currentEnergy = 0;
float currentFrequency = 0;
float currentPf = 0;

// ============================================================
// HELPERS
// ============================================================
String htmlEscape(const String &input)
{
    String out = input;
    out.replace("&", "&amp;");
    out.replace("<", "&lt;");
    out.replace(">", "&gt;");
    out.replace("\"", "&quot;");
    return out;
}

void saveState()
{
    preferences.putBool("relay", relayState);
    preferences.putBool("timer", timerActive);
    preferences.putULong("tdur", timerDurationMs);
    preferences.putULong("tstart", timerStartMillis);
    preferences.putBool("sstart", scheduleStartActive);
    preferences.putBool("sstop", scheduleStopActive);
    preferences.putInt("sh", schedStartHour);
    preferences.putInt("sm", schedStartMinute);
    preferences.putInt("eh", schedStopHour);
    preferences.putInt("em", schedStopMinute);
    preferences.putBool("daily", scheduleDailyMode);
}

void loadState()
{
    relayState = preferences.getBool("relay", false);
    // millis() restarts at zero after reboot, so a saved timer cannot be resumed safely.
    timerActive = false;
    timerDurationMs = 0;
    timerStartMillis = 0;
    scheduleStartActive = preferences.getBool("sstart", false);
    scheduleStopActive = preferences.getBool("sstop", false);
    schedStartHour = preferences.getInt("sh", 0);
    schedStartMinute = preferences.getInt("sm", 0);
    schedStopHour = preferences.getInt("eh", 0);
    schedStopMinute = preferences.getInt("em", 0);
    scheduleDailyMode = preferences.getBool("daily", true);
}

void applyRelayState(bool state, bool persist = true)
{
    relayState = state;
    digitalWrite(RELAY_PIN, relayState ? HIGH : LOW);
    if (!relayState)
    {
        pzemError = false;
    }
    if (persist)
    {
        saveState();
    }
}

void syncNTPToRTC()
{
    configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);

    struct tm timeinfo;
    int retry = 0;
    while (!getLocalTime(&timeinfo) && retry < 10)
    {
        delay(500);
        retry++;
    }

    if (retry >= 10)
    {
        ntpSynced = false;
        return;
    }

    int year = timeinfo.tm_year + 1900;
    int month = timeinfo.tm_mon + 1;
    int day = timeinfo.tm_mday;
    int hour = timeinfo.tm_hour;
    int minute = timeinfo.tm_min;
    int second = timeinfo.tm_sec;

    Time::Day dow;
    switch (timeinfo.tm_wday)
    {
    case 0: dow = Time::kSunday; break;
    case 1: dow = Time::kMonday; break;
    case 2: dow = Time::kTuesday; break;
    case 3: dow = Time::kWednesday; break;
    case 4: dow = Time::kThursday; break;
    case 5: dow = Time::kFriday; break;
    case 6: dow = Time::kSaturday; break;
    default: dow = Time::kMonday; break;
    }

    rtc.time(Time(year, month, day, hour, minute, second, dow));
    ntpSynced = true;
}

void updateLEDIndicators()
{
    unsigned long now = millis();

    if (WiFi.status() != WL_CONNECTED)
    {
        digitalWrite(BLUE_LED_PIN, LOW);
    }
    else if (!ntpSynced)
    {
        digitalWrite(BLUE_LED_PIN, ((now / 500) % 2) ? HIGH : LOW);
    }
    else
    {
        digitalWrite(BLUE_LED_PIN, HIGH);
    }

    if (timerActive)
    {
        digitalWrite(GREEN_LED_PIN, ((now / 500) % 2) ? HIGH : LOW);
    }
    else
    {
        digitalWrite(GREEN_LED_PIN, relayState ? HIGH : LOW);
    }

    if (!ntpSynced)
    {
        digitalWrite(RED_LED_PIN, ((now / 250) % 2) ? HIGH : LOW);
    }
    else if (pzemError)
    {
        digitalWrite(RED_LED_PIN, ((now / 750) % 2) ? HIGH : LOW);
    }
    else
    {
        digitalWrite(RED_LED_PIN, LOW);
    }
}

void readPzem()
{
    if (relayState)
    {
        float voltage = pzem.voltage();
        float current = pzem.current();
        float power = pzem.power();
        float energy = pzem.energy();
        float frequency = pzem.frequency();
        float pf = pzem.pf();

        if (isnan(voltage) || isnan(current) || isnan(power) || isnan(energy) || isnan(frequency) || isnan(pf))
        {
            pzemError = true;
            currentVoltage = 0;
            currentCurrent = 0;
            currentPower = 0;
            currentEnergy = 0;
            currentFrequency = 0;
            currentPf = 0;
            return;
        }

        pzemError = false;
        currentVoltage = voltage;
        currentCurrent = current;
        currentPower = power;
        currentEnergy = energy;
        currentFrequency = frequency;
        currentPf = pf;
    }
    else
    {
        pzemError = false;
        currentVoltage = 0;
        currentCurrent = 0;
        currentPower = 0;
        currentEnergy = 0;
        currentFrequency = 0;
        currentPf = 0;
    }
}

void sendJsonStatus()
{
    Time timeRTC = rtc.time();
    String datetimeStr = "";
    char buffer[64];
    sprintf(buffer, "%04d-%02d-%02d %02d:%02d:%02d", timeRTC.yr, timeRTC.mon, timeRTC.date, timeRTC.hr, timeRTC.min, timeRTC.sec);
    datetimeStr = buffer;

    unsigned long timerRemainingSec = 0;
    if (timerActive && millis() >= timerStartMillis)
    {
        unsigned long elapsed = millis() - timerStartMillis;
        if (elapsed < timerDurationMs)
        {
            timerRemainingSec = (timerDurationMs - elapsed) / 1000UL;
        }
    }

    String json = "{";
    json += "\"wifi_connected\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false") + ",";
    json += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
    json += "\"relay_state\":\"" + String(relayState ? "ON" : "OFF") + "\",";
    json += "\"timer_active\":" + String(timerActive ? "true" : "false") + ",";
    json += "\"timer_remaining\":" + String(timerRemainingSec) + ",";
    json += "\"schedule_start_active\":" + String(scheduleStartActive ? "true" : "false") + ",";
    json += "\"schedule_stop_active\":" + String(scheduleStopActive ? "true" : "false") + ",";
    json += "\"schedule_mode\":\"" + String(scheduleDailyMode ? "daily" : "onetime") + "\",";
    String scheduleStartText = "";
    String scheduleStopText = "";
    if (scheduleStartActive)
    {
        scheduleStartText = String(schedStartHour) + ":" + (schedStartMinute < 10 ? "0" : "") + String(schedStartMinute);
    }
    if (scheduleStopActive)
    {
        scheduleStopText = String(schedStopHour) + ":" + (schedStopMinute < 10 ? "0" : "") + String(schedStopMinute);
    }
    json += "\"schedule_start\":\"" + scheduleStartText + "\",";
    json += "\"schedule_stop\":\"" + scheduleStopText + "\",";
    json += "\"ntp_synced\":" + String(ntpSynced ? "true" : "false") + ",";
    json += "\"pzem_error\":" + String(pzemError ? "true" : "false") + ",";
    json += "\"datetime\":\"" + datetimeStr + "\",";
    json += "\"voltage\":" + String(currentVoltage, 2) + ",";
    json += "\"current\":" + String(currentCurrent, 3) + ",";
    json += "\"power\":" + String(currentPower, 2) + ",";
    json += "\"energy\":" + String(currentEnergy, 3) + ",";
    json += "\"frequency\":" + String(currentFrequency, 1) + ",";
    json += "\"pf\":" + String(currentPf, 2);
    json += "}";

    server.send(200, "application/json", json);
}

void handleRoot()
{
    String html = R"HTML(
<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>Smart Socket C3</title>
  <style>
    body { font-family: Arial, sans-serif; background: #f4f8fb; color: #183046; margin: 0; padding: 20px; }
    .card { max-width: 1100px; margin: 0 auto 16px auto; background: #fff; border: 1px solid #d7e7f3; border-radius: 12px; padding: 16px; box-shadow: 0 2px 10px rgba(0,0,0,.04); }
    h1, h2 { margin: 0 0 12px 0; }
    .grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(180px, 1fr)); gap: 10px; }
    .stat { background: #f9fcff; border: 1px solid #dbeaf5; border-radius: 10px; padding: 10px; }
    .label { font-size: 12px; color: #5b7286; }
    .value { font-size: 20px; font-weight: 700; margin-top: 4px; }
    .row { display: flex; flex-wrap: wrap; gap: 8px; margin-top: 10px; }
    button, input, select { font-size: 14px; padding: 8px 10px; border-radius: 8px; border: 1px solid #bfd4e4; }
    button { background: #005c99; color: #fff; cursor: pointer; border: none; }
    button.secondary { background: #6b7280; }
    button.danger { background: #d94848; }
    input { min-width: 120px; }
    .small { font-size: 12px; color: #5b7286; }
    .ok { color: #0f7a35; font-weight: 700; }
    .bad { color: #c72c41; font-weight: 700; }
  </style>
</head>
<body>
  <div class="card">
    <h1>Smart Socket C3</h1>
    <div class="small">Local HTTP control for ESP32-C3</div>
    <div class="row">
      <button onclick="setRelay('on')">Relay ON</button>
      <button class="danger" onclick="setRelay('off')">Relay OFF</button>
      <button class="secondary" onclick="refreshNow()">Refresh</button>
    </div>
    <div class="row">
      <input id="timerSec" type="number" min="1" placeholder="Timer seconds">
      <button onclick="startTimer()">Start Timer</button>
      <button class="secondary" onclick="cancelTimer()">Cancel Timer</button>
    </div>
    <div class="row">
      <input id="schedStart" placeholder="Start HH:MM">
      <input id="schedStop" placeholder="Stop HH:MM">
      <select id="schedMode">
        <option value="daily">Daily</option>
        <option value="onetime">Onetime</option>
      </select>
      <button onclick="setSchedule()">Set Schedule</button>
      <button class="secondary" onclick="clearSchedule()">Clear Schedule</button>
    </div>
  </div>
  <div class="card">
    <h2>Status</h2>
    <div class="grid">
      <div class="stat"><div class="label">IP</div><div class="value" id="ip">-</div></div>
      <div class="stat"><div class="label">Relay</div><div class="value" id="relay">-</div></div>
      <div class="stat"><div class="label">Timer</div><div class="value" id="timer">-</div></div>
      <div class="stat"><div class="label">Schedule</div><div class="value" id="schedule">-</div></div>
      <div class="stat"><div class="label">Voltage</div><div class="value" id="voltage">-</div></div>
      <div class="stat"><div class="label">Current</div><div class="value" id="current">-</div></div>
      <div class="stat"><div class="label">Power</div><div class="value" id="power">-</div></div>
      <div class="stat"><div class="label">Energy</div><div class="value" id="energy">-</div></div>
      <div class="stat"><div class="label">Frequency</div><div class="value" id="frequency">-</div></div>
      <div class="stat"><div class="label">PF</div><div class="value" id="pf">-</div></div>
      <div class="stat"><div class="label">NTP</div><div class="value" id="ntp">-</div></div>
      <div class="stat"><div class="label">PZEM</div><div class="value" id="pzem">-</div></div>
    </div>
    <div class="small" id="datetime">-</div>
  </div>
  <script>
    const base = '';
    async function api(path, method='GET') {
      const res = await fetch(base + path, { method });
      return await res.json();
    }
    async function refreshNow() {
      const s = await api('/api/status');
      document.getElementById('ip').textContent = s.ip || '-';
      document.getElementById('relay').textContent = s.relay_state || '-';
      document.getElementById('timer').textContent = s.timer_active ? ('ON ' + s.timer_remaining + 's') : 'OFF';
      document.getElementById('schedule').textContent = (s.schedule_mode || '-') + ' ' + (s.schedule_start || '-') + ' / ' + (s.schedule_stop || '-');
      document.getElementById('voltage').textContent = (s.voltage ?? '-').toString() + ' V';
      document.getElementById('current').textContent = (s.current ?? '-').toString() + ' A';
      document.getElementById('power').textContent = (s.power ?? '-').toString() + ' W';
      document.getElementById('energy').textContent = (s.energy ?? '-').toString() + ' kWh';
      document.getElementById('frequency').textContent = (s.frequency ?? '-').toString() + ' Hz';
      document.getElementById('pf').textContent = (s.pf ?? '-').toString();
      document.getElementById('ntp').innerHTML = s.ntp_synced ? '<span class="ok">SYNCED</span>' : '<span class="bad">NOT SYNCED</span>';
      document.getElementById('pzem').innerHTML = s.pzem_error ? '<span class="bad">ERROR</span>' : '<span class="ok">OK</span>';
      document.getElementById('datetime').textContent = s.datetime || '-';
    }
    async function setRelay(state) { await api('/api/control?state=' + state); refreshNow(); }
    async function startTimer() {
      const v = document.getElementById('timerSec').value;
      if (!v) return;
      await api('/api/timer?seconds=' + encodeURIComponent(v));
      refreshNow();
    }
    async function cancelTimer() { await api('/api/timer/cancel'); refreshNow(); }
    async function setSchedule() {
      const st = document.getElementById('schedStart').value;
      const sp = document.getElementById('schedStop').value;
      const md = document.getElementById('schedMode').value;
      await api('/api/schedule/set?start=' + encodeURIComponent(st) + '&stop=' + encodeURIComponent(sp) + '&mode=' + encodeURIComponent(md));
      refreshNow();
    }
    async function clearSchedule() { await api('/api/schedule/clear'); refreshNow(); }
    refreshNow();
    setInterval(refreshNow, 2000);
  </script>
</body>
</html>
)HTML";
    server.send(200, "text/html", html);
}

void handleControl()
{
    String state = server.hasArg("state") ? server.arg("state") : "";
    if (state == "on")
    {
        applyRelayState(true);
    }
    else if (state == "off")
    {
        applyRelayState(false);
    }
    server.send(200, "application/json", "{\"ok\":true}");
}

void handleTimer()
{
    if (server.hasArg("seconds"))
    {
        unsigned long seconds = server.arg("seconds").toInt();
        if (seconds > 0)
        {
            timerDurationMs = seconds * 1000UL;
            timerStartMillis = millis();
            timerActive = true;
            saveState();
        }
    }
    server.send(200, "application/json", "{\"ok\":true}");
}

void handleTimerCancel()
{
    timerActive = false;
    timerDurationMs = 0;
    timerStartMillis = 0;
    saveState();
    server.send(200, "application/json", "{\"ok\":true}");
}

bool parseScheduleTime(const String &value, int &hour, int &minute)
{
    if (value.length() != 5 || value.charAt(2) != ':' ||
        !isDigit(value.charAt(0)) || !isDigit(value.charAt(1)) ||
        !isDigit(value.charAt(3)) || !isDigit(value.charAt(4)))
    {
        return false;
    }

    hour = value.substring(0, 2).toInt();
    minute = value.substring(3, 5).toInt();
    return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59;
}

void handleScheduleSet()
{
    bool valid = true;
    bool setStart = false;
    bool setStop = false;
    int startHour = schedStartHour;
    int startMinute = schedStartMinute;
    int stopHour = schedStopHour;
    int stopMinute = schedStopMinute;

    if (server.hasArg("start") && server.arg("start").length() > 0)
    {
        if (parseScheduleTime(server.arg("start"), startHour, startMinute))
        {
            setStart = true;
        }
        else valid = false;
    }

    if (server.hasArg("stop") && server.arg("stop").length() > 0)
    {
        if (parseScheduleTime(server.arg("stop"), stopHour, stopMinute))
        {
            setStop = true;
        }
        else valid = false;
    }

    if (!valid)
    {
        server.send(400, "application/json", "{\"ok\":false,\"error\":\"Time must use HH:MM from 00:00 to 23:59\"}");
        return;
    }

    if (server.hasArg("mode"))
    {
        scheduleDailyMode = server.arg("mode") != "onetime";
    }

    if (setStart)
    {
        schedStartHour = startHour;
        schedStartMinute = startMinute;
        scheduleStartActive = true;
    }
    if (setStop)
    {
        schedStopHour = stopHour;
        schedStopMinute = stopMinute;
        scheduleStopActive = true;
    }

    saveState();
    server.send(200, "application/json", "{\"ok\":true}");
}

void handleScheduleClear()
{
    scheduleStartActive = false;
    scheduleStopActive = false;
    startTriggered = false;
    stopTriggered = false;
    saveState();
    server.send(200, "application/json", "{\"ok\":true}");
}

void handleStatus()
{
    sendJsonStatus();
}

void handleNotFound()
{
    server.send(404, "text/plain", "Not found");
}

void handleTimerLoop()
{
    if (!timerActive)
    {
        return;
    }

    if (millis() - timerStartMillis >= timerDurationMs)
    {
        timerActive = false;
        applyRelayState(false);
        saveState();
    }
}

void handleScheduleLoop()
{
    if (!scheduleStartActive && !scheduleStopActive)
    {
        return;
    }

    Time timeRTC = rtc.time();
    int currentDay = timeRTC.date;

    if (!scheduleDailyMode && currentDay != lastTriggeredDay)
    {
        lastTriggeredDay = currentDay;
        startTriggered = false;
        stopTriggered = false;
    }

    if (scheduleStartActive && timeRTC.hr == schedStartHour && timeRTC.min == schedStartMinute && !startTriggered)
    {
        startTriggered = true;
        applyRelayState(true);
    }

    if (scheduleStopActive && timeRTC.hr == schedStopHour && timeRTC.min == schedStopMinute && !stopTriggered)
    {
        stopTriggered = true;
        applyRelayState(false);
    }

    if (scheduleDailyMode)
    {
        static int lastCheckedMinute = -1;
        if (timeRTC.min != lastCheckedMinute)
        {
            lastCheckedMinute = timeRTC.min;
            if (timeRTC.hr != schedStartHour || timeRTC.min != schedStartMinute)
            {
                startTriggered = false;
            }
            if (timeRTC.hr != schedStopHour || timeRTC.min != schedStopMinute)
            {
                stopTriggered = false;
            }
        }
    }
}

void ensureWiFi()
{
    if (WiFi.status() == WL_CONNECTED)
    {
        return;
    }

    if (millis() - lastWiFiRetry < 10000)
    {
        return;
    }
    lastWiFiRetry = millis();
    WiFi.disconnect();
    WiFi.setAutoReconnect(true);
    WiFi.persistent(false);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

void startWiFi()
{
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.setAutoReconnect(true);
    WiFi.persistent(false);
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    unsigned long startAttempt = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startAttempt < 15000)
    {
        delay(500);
    }

    if (WiFi.status() == WL_CONNECTED)
    {
        syncNTPToRTC();
        MDNS.begin("smartsocket-c3");
    }
}

void setupWebServer()
{
    server.on("/", handleRoot);
    server.on("/api/status", handleStatus);
    server.on("/api/control", handleControl);
    server.on("/api/timer", handleTimer);
    server.on("/api/timer/cancel", handleTimerCancel);
    server.on("/api/schedule/set", handleScheduleSet);
    server.on("/api/schedule/clear", handleScheduleClear);
    server.onNotFound(handleNotFound);
    server.begin();
}

void setup()
{
    Serial.begin(115200);

    pinMode(RELAY_PIN, OUTPUT);
    pinMode(RED_LED_PIN, OUTPUT);
    pinMode(BLUE_LED_PIN, OUTPUT);
    pinMode(GREEN_LED_PIN, OUTPUT);
    digitalWrite(RELAY_PIN, LOW);
    digitalWrite(RED_LED_PIN, LOW);
    digitalWrite(BLUE_LED_PIN, LOW);
    digitalWrite(GREEN_LED_PIN, LOW);

    rtc.writeProtect(false);
    rtc.halt(false);

    preferences.begin("smartsock", false);
    loadState();

    PZEMSerial.begin(9600, SERIAL_8N1, PZEM_RX_PIN, PZEM_TX_PIN);

    startWiFi();
    setupWebServer();

    applyRelayState(relayState, false);
    updateLEDIndicators();
}

void loop()
{
    ensureWiFi();
    server.handleClient();

    if (WiFi.status() == WL_CONNECTED && !ntpSynced)
    {
        syncNTPToRTC();
    }

    if (millis() - lastEnergyRead >= 2000)
    {
        lastEnergyRead = millis();
        readPzem();
    }

    handleTimerLoop();
    handleScheduleLoop();

    if (millis() - lastLedUpdate >= 100)
    {
        lastLedUpdate = millis();
        updateLEDIndicators();
    }
}
