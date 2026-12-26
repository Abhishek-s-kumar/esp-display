#include <SPI.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>
#include <WebServer.h>
#include <time.h>

#define I2C_SDA 17
#define I2C_SCL 18

#define SCREEN_WIDTH  128
#define SCREEN_HEIGHT 64
#define OLED_RESET    -1
#define SCREEN_ADDRESS 0x3C

// --- Touch sensor (jumper wire on GPIO4) ---
#define TOUCH_PIN           4
#define TOUCH_MARGIN_PCT    40
#define TOUCH_DEBOUNCE_MS   50
#define HOLD_MS             1500
#define TAP_GAP_MS          600
#define RAPID_TAPS          3
#define IDLE_SLEEP_MS       (5UL * 60UL * 1000UL)

// --- Clock ---
#define GMT_OFFSET_SEC      19800                  // IST +5:30
#define CLOCK_EVERY_MS      (3UL * 60UL * 1000UL)
#define CLOCK_SHOW_MS       5000UL

// ESP32-S2/S3: touch value RISES on touch. Classic ESP32: it FALLS.
#if defined(CONFIG_IDF_TARGET_ESP32S2) || defined(CONFIG_IDF_TARGET_ESP32S3)
  #define TOUCH_RISES 1
#else
  #define TOUCH_RISES 0
#endif

// --- WiFi credentials ---
const char* WIFI_SSID = "FTTH-3680";
const char* WIFI_PASS = "pvlp@3301";

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
WebServer server(80);

enum Mood { NEUTRAL, HAPPY, SLEEPY, SURPRISED, ANGRY, SAD, LOVE, DIZZY, WINK, SUS, MOOD_COUNT };
const char* MOOD_NAMES[] = {"neutral","happy","sleepy","surprised","angry","sad","love","dizzy","wink","sus"};
Mood mood = NEUTRAL;

// ---------- Anki Vector eye geometry ----------
const int LEFT_EYE_X  = 40;
const int RIGHT_EYE_X = 88;
const int EYE_Y       = 32;

// w, h, corner radius, top lid (inner, outer), bottom lid
struct Eye { int w, h, r, lidIn, lidOut, lidBot; };
const Eye SHAPES[] = {
  {32, 32, 10,  0,  0,  0},   // NEUTRAL
  {34, 32, 10,  0,  0, 16},   // HAPPY  ^ ^
  {34, 30, 10, 16, 18,  0},   // SLEEPY
  {36, 44, 14,  0,  0,  0},   // SURPRISED
  {34, 30,  8, 16,  0,  0},   // ANGRY  \ /
  {32, 28, 10,  0, 16,  0},   // SAD
  {32, 32, 10,  0,  0,  0},   // LOVE (drawn as hearts)
  {32, 32, 10,  0,  0,  0},   // DIZZY (drawn as rings)
  {32, 32, 10,  0,  0,  0},   // WINK
  {36, 14,  5,  4,  0,  0},   // SUS
};
Eye cur = SHAPES[0];
Mood shownMood = NEUTRAL;   // swaps to `mood` while eyes are closed

int gazeX = 0, gazeY = 0;
int targetX = 0, targetY = 0;

bool blinking = false;
unsigned long blinkStart = 0;
unsigned long nextBlink = 3000;
const unsigned long BLINK_DURATION = 130;

unsigned long lastLook = 0;
unsigned long lookInterval = 1500;

unsigned long lastMood = 0;
unsigned long moodInterval = 8000;

// --- Auto mood cycling toggle ---
bool autoMood = true;

// --- Touch sensor state ---
int touchBaseline  = 0;
int lastTouchValue = 0;
int touchTriggerAt = 0;
bool touchDown = false;
bool pressUsed = false;          // hold or wake already handled this press
unsigned long pressStart = 0, lastRelease = 0, lastTap = 0;
int tapCount = 0;

// --- Idle sleep + clock ---
bool asleep = false;
unsigned long lastActivity = 0;
bool clockShowing = false;
unsigned long clockStart = 0, lastClock = 0, lastClockDraw = 0;

// --- Animation, messages, reminders, timer ---
int offX = 0, offY = 0;
unsigned long moodStart = 0, yawnStart = 0, lastFrame = 0;
const char *line1 = "", *line2 = "";
unsigned long msgStart = 0, msgLen = 0;

bool remindOn = true;
struct Reminder { const char *a, *b; unsigned long every, last; };
Reminder reminders[] = {
  {"DRINK",    "WATER", 45UL * 60000, 0},
  {"STRETCH",  "NOW",   60UL * 60000, 0},
  {"STAND",    "UP",    30UL * 60000, 0},
};

unsigned long cdStart = 0, timerLen = 0;   // 0 = no timer
int alarmHour = -1, alarmMin = 0;
unsigned long ringStart = 0;
bool ringing = false;

// forward declarations
void drawFace();
void applyMood(Mood m);

// ---------- mood ----------
void applyMood(Mood m) {
  mood = m;        // stepFace() closes eyes, swaps shape, reopens
}

// ---------- drawing ----------
void drawEye(int cx, int h, bool isLeft) {
  int w = cur.w;
  int x0 = cx - w / 2 + gazeX + offX;
  int x1 = x0 + w;
  int top = EYE_Y + gazeY + offY - h / 2;
  int r = min(cur.r, min(w, h) / 2);
  display.fillRoundRect(x0, top, w, h, r, WHITE);
  int full = SHAPES[shownMood].h;       // lids shrink with the eye

  // upper lid: black slanted cut
  int dL = (isLeft ? cur.lidOut : cur.lidIn) * min(h, full) / full;
  int dR = (isLeft ? cur.lidIn  : cur.lidOut) * min(h, full) / full;
  if (dL > 0 || dR > 0) {
    display.fillTriangle(x0, top - 1, x1, top - 1, x1, top + dR - 1, BLACK);
    display.fillTriangle(x0, top - 1, x1, top + dR - 1, x0, top + dL - 1, BLACK);
  }
  // lower lid: black dome pushes up
  int bot = cur.lidBot * min(h, full) / full;
  if (bot > 0) {
    display.fillRoundRect(x0 - 2, top + h - bot, w + 4, h, w / 2, BLACK);
  }
}

bool ease(int &v, int target);

void drawHeart(int cx, int cy, int s) {
  display.fillCircle(cx - s / 2, cy - s / 4, s / 2 + 1, WHITE);
  display.fillCircle(cx + s / 2, cy - s / 4, s / 2 + 1, WHITE);
  display.fillTriangle(cx - s - 1, cy, cx + s + 1, cy, cx, cy + s, WHITE);
}

void centerText(const char *t, int y, int size) {
  display.setTextSize(size);
  display.setTextColor(WHITE);
  display.setCursor((SCREEN_WIDTH - (int)strlen(t) * 6 * size) / 2, y);
  display.print(t);
}

void drawFace() {
  unsigned long m = millis();
  display.clearDisplay();

  if (ringing && (m / 600) % 2) {              // alternate text / wide eyes
    centerText("TIME UP", 24, 2);
    display.display();
    return;
  }
  if (!ringing && m - msgStart < msgLen) {
    int slide = max(0, 48 - (int)((m - msgStart) / 5));
    centerText(line1, 10 + slide, 2);
    centerText(line2, 36 + slide, 2);
    cur.h = 3;
    display.display();
    return;
  }
  struct tm t;
  if (clockShowing && getLocalTime(&t, 0)) {
    char buf[6];
    strftime(buf, sizeof(buf), "%H:%M", &t);
    centerText(buf, 18, 4);
    cur.h = 3;
    display.display();
    return;
  }

  // yawn before sleep
  if (asleep && m - yawnStart < 2000) {
    unsigned long a = m - yawnStart;
    int open = 3 + (int)(10 * sin(3.14159 * a / 2000.0));
    display.fillRoundRect(LEFT_EYE_X - 16, 22, 32, 4, 2, WHITE);
    display.fillRoundRect(RIGHT_EYE_X - 16, 22, 32, 4, 2, WHITE);
    display.fillCircle(64, 46, open, WHITE);
    display.display();
    return;
  }

  // animations
  unsigned long age = m - moodStart;
  offX = offY = 0;
  float fade = age < 1500 ? 1.0 - age / 1500.0 : 0;
  if (shownMood == HAPPY) offY = -fabs(sin(age / 130.0)) * 7 * fade;
  if (shownMood == ANGRY) offX = sin(age / 28.0) * 4 * fade;
  if (shownMood == DIZZY) { offX = 5 * cos(m / 130.0); offY = 4 * sin(m / 130.0); }

  int grow = gazeX / 3 * min(cur.h, 32) / 32;
  if (shownMood == LOVE && cur.h > 8) {
    int sz = (13 + 1.6 * sin(m / 130.0)) * min(cur.h, 32) / 32;
    drawHeart(LEFT_EYE_X + gazeX, EYE_Y + gazeY, sz);
    drawHeart(RIGHT_EYE_X + gazeX, EYE_Y + gazeY, sz);
  } else if (shownMood == DIZZY && cur.h > 8) {
    for (int k = 4; k <= 16; k += 6) {
      int r = k * min(cur.h, 32) / 32;
      display.drawCircle(LEFT_EYE_X + offX, EYE_Y + offY, r, WHITE);
      display.drawCircle(RIGHT_EYE_X - offX, EYE_Y - offY, r, WHITE);
    }
  } else {
    drawEye(LEFT_EYE_X, cur.h - grow, true);
    static int winkH = 32;
    ease(winkH, shownMood == WINK ? 4 : cur.h);
    if (shownMood == WINK)
      drawEye(RIGHT_EYE_X, winkH, false);
    else
      drawEye(RIGHT_EYE_X, cur.h + grow, false);
  }

  // Zzz while sleeping
  if (asleep) {
    display.setTextColor(WHITE);
    display.setTextSize(1);
    for (int i = 0; i < 3; i++) {             // z's float up continuously
      int k = (m / 60 + i * 12) % 36;
      display.setCursor(102 + k / 2, 30 - k * 3 / 4);
      display.print(k > 20 ? "Z" : "z");
    }
  }
  display.display();
}

// ease value toward target
bool ease(int &v, int target) {
  int d = target - v;
  if (d == 0) return false;
  v += (d / 3 != 0) ? d / 3 : (d > 0 ? 1 : -1);
  return true;
}

bool stepFace() {
  if (shownMood != mood && cur.h <= 6) {
    shownMood = mood;
    moodStart = millis();
  }
  Eye t = SHAPES[shownMood];
  if (blinking || shownMood != mood) t.h = 3;
  bool c = false;
  c |= ease(cur.w, t.w);
  c |= ease(cur.h, t.h);
  c |= ease(cur.r, t.r);
  c |= ease(cur.lidIn,  t.lidIn);
  c |= ease(cur.lidOut, t.lidOut);
  c |= ease(cur.lidBot, t.lidBot);
  c |= ease(gazeX, targetX);
  c |= ease(gazeY, targetY);
  return c;
}

// ---------- activity + clock ----------
void userAction() {
  asleep = false;
  clockShowing = false;
  ringing = false;
  msgLen = 0;
  lastActivity = millis();
}

void say(const char *a, const char *b, unsigned long ms) {
  line1 = a; line2 = b;
  msgStart = millis(); msgLen = ms;
}

void startClock() {
  struct tm t;
  lastClock = millis();
  if (getLocalTime(&t, 0)) {
    clockShowing = true;
    clockStart = millis();
  }
}

void ring() {
  userAction();
  ringing = true;
  ringStart = millis();
  applyMood(SURPRISED);
}

void checkTimers() {
  unsigned long m = millis();
  if (timerLen && m - cdStart >= timerLen) { timerLen = 0; ring(); }

  struct tm t;
  if (alarmHour >= 0 && getLocalTime(&t, 0) && t.tm_hour == alarmHour && t.tm_min == alarmMin) {
    alarmHour = -1;                 // one-shot
    ring();
  }
  if (ringing && m - ringStart > 15000) ringing = false;

  for (Reminder &r : reminders) {
    if (m - r.last >= r.every) {
      r.last = m;
      if (remindOn && !asleep && !ringing) say(r.a, r.b, 6000);
    }
  }
}

// ---------- Touch sensor ----------
void setupTouchSensor() {
  long sum = 0;
  for (int i = 0; i < 16; i++) {
    sum += touchRead(TOUCH_PIN);
    delay(5);
  }
  touchBaseline = sum / 16;

  int margin = (touchBaseline * TOUCH_MARGIN_PCT) / 100;
  if (margin < 5) margin = 5;
  touchTriggerAt = TOUCH_RISES ? touchBaseline + margin : touchBaseline - margin;
  if (touchTriggerAt < 1) touchTriggerAt = 1;
  touchTriggerAt = 60000;   // fixed: idle ~22000, touch much higher

  Serial.print(F("Touch baseline: "));
  Serial.print(touchBaseline);
  Serial.print(F(" | trigger at: "));
  Serial.println(touchTriggerAt);
}

void react(Mood m) {
  applyMood(m);
  lastMood = millis();       // auto mood waits before changing again
  Serial.print(F("Touch -> mood="));
  Serial.println((int)m);
}

void handleTouchSensor() {
  lastTouchValue = touchRead(TOUCH_PIN);
  bool pressed = TOUCH_RISES ? lastTouchValue > touchTriggerAt
                             : lastTouchValue < touchTriggerAt;
  unsigned long t = millis();

  if (pressed && !touchDown && t - lastRelease > TOUCH_DEBOUNCE_MS) {
    touchDown = true;
    pressStart = t;
    pressUsed = asleep;
    if (asleep) react(SURPRISED);    // wake up
    userAction();
  } else if (pressed && touchDown) {
    lastActivity = t;
    if (!pressUsed && t - pressStart >= HOLD_MS) {
      pressUsed = true;
      tapCount = 0;
      react(SLEEPY);
    }
  } else if (!pressed && touchDown) {
    touchDown = false;
    lastRelease = t;
    if (!pressUsed) {
      tapCount = (t - lastTap < TAP_GAP_MS) ? tapCount + 1 : 1;
      lastTap = t;
      react(tapCount >= RAPID_TAPS ? ANGRY : HAPPY);
    }
  }
}

// ---------- Web dashboard HTML ----------
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>Desk Buddy</title>
  <style>
    body { font-family: sans-serif; text-align: center; padding: 1.5rem; background: #111; color: #eee; }
    h1 { margin: 0.5rem 0 1rem; }
    .row { display: flex; flex-wrap: wrap; justify-content: center; gap: 0.5rem; }
    button { font-size: 1.1rem; padding: 0.7rem 1.2rem; border: 0; border-radius: 8px;
             background: #3a7afe; color: #fff; cursor: pointer; }
    button:active { background: #2b5fc7; }
    button.auto-on { background: #22a06b; }
    button.auto-off { background: #555; }
    #status { margin-top: 1rem; font-size: 1rem; color: #aaa; }
    #touch  { margin-top: 0.5rem; font-size: 0.9rem; color: #888; }
  </style>
</head>
<body>
  <h1>Desk Buddy</h1>
  <div class="row">
    <button onclick="send('/mood?state=neutral')">Neutral</button>
    <button onclick="send('/mood?state=happy')">Happy</button>
    <button onclick="send('/mood?state=sleepy')">Sleepy</button>
    <button onclick="send('/mood?state=surprised')">Surprised</button>
    <button onclick="send('/mood?state=angry')">Angry</button>
  </div>
  <div class="row" style="margin-top: 0.5rem;">
    <button onclick="send('/mood?state=sad')">Sad</button>
    <button onclick="send('/mood?state=love')">Love</button>
    <button onclick="send('/mood?state=dizzy')">Dizzy</button>
    <button onclick="send('/mood?state=wink')">Wink</button>
    <button onclick="send('/mood?state=sus')">Sus</button>
  </div>
  <div class="row" style="margin-top: 1rem;">
    <input id="min" type="number" min="1" max="600" value="25" style="width:5rem">
    <button onclick="send('/timer?min=' + document.getElementById('min').value)">Start timer (min)</button>
    <input id="at" type="time">
    <button onclick="send('/alarm?at=' + document.getElementById('at').value)">Set alarm</button>
    <button onclick="send('/stop')">Stop</button>
    <button onclick="send('/remind?on=1')">Reminders ON</button>
    <button onclick="send('/remind?on=0')">Reminders OFF</button>
  </div>
  <div class="row" style="margin-top: 1rem;">
    <button id="autoBtn" onclick="toggleAuto()">Auto: ...</button>
    <button onclick="send('/invert?on=1')">Invert ON</button>
    <button onclick="send('/invert?on=0')">Invert OFF</button>
  </div>
  <div id="status">Current mood: …</div>
  <div id="touch">Touch: …</div>
  <script>
    let autoState = true;
    async function send(url) { try { await fetch(url); } catch (e) {} }
    async function toggleAuto() {
      autoState = !autoState;
      await send('/auto?on=' + (autoState ? '1' : '0'));
      updateAutoBtn();
    }
    function updateAutoBtn() {
      const b = document.getElementById('autoBtn');
      b.textContent = 'Auto: ' + (autoState ? 'ON' : 'OFF');
      b.className = autoState ? 'auto-on' : 'auto-off';
    }
    async function pollStatus() {
      try {
        const r = await fetch('/status');
        const txt = await r.text();
        document.getElementById('status').textContent = 'Status: ' + txt;
        const m = txt.match(/auto=(on|off)/);
        if (m) { autoState = (m[1] === 'on'); updateAutoBtn(); }
      } catch (e) {}
      try {
        const t = await fetch('/touch');
        document.getElementById('touch').textContent = 'Touch: ' + (await t.text());
      } catch (e) {}
    }
    pollStatus();
    setInterval(pollStatus, 1000);
  </script>
</body>
</html>
)rawliteral";

// ---------- setup ----------
void setup() {
  Serial.begin(115200);
  Wire.begin(I2C_SDA, I2C_SCL);

  if (!display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS)) {
    Serial.println(F("SSD1306 allocation failed"));
    for (;;) { }
  }

  randomSeed(analogRead(0));
  lastLook = millis();
  lastMood = millis();

  setupTouchSensor();

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print(F("Connecting to WiFi"));
  int tries = 0;
  while (WiFi.status() != WL_CONNECTED && tries < 60) {
    delay(500);
    Serial.print('.');
    tries++;
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print(F("Connected. IP: "));
    Serial.println(WiFi.localIP());
    Serial.print(F("Open: http://"));
    Serial.println(WiFi.localIP());
  } else {
    Serial.println(F("WiFi failed, running offline"));
  }

  configTime(GMT_OFFSET_SEC, 0, "pool.ntp.org");

  server.on("/", HTTP_GET, []() {
    server.send_P(200, "text/html", INDEX_HTML);
  });

  server.on("/mood", HTTP_GET, []() {
    String state = server.arg("state");
    for (int i = 0; i < MOOD_COUNT; i++)
      if (state == MOOD_NAMES[i]) applyMood((Mood)i);
    autoMood = false;
    lastMood = millis();
    userAction();
    server.send(200, "text/plain", "OK");
  });

  server.on("/auto", HTTP_GET, []() {
    autoMood = (server.arg("on") == "1");
    if (autoMood) {
      lastMood = millis();
      moodInterval = random(6000, 14000);
    }
    server.send(200, "text/plain", autoMood ? "auto=on" : "auto=off");
  });

  server.on("/invert", HTTP_GET, []() {
    bool on = server.arg("on") == "1";
    display.invertDisplay(on);
    server.send(200, "text/plain", "OK");
  });

  server.on("/status", HTTP_GET, []() {
    String out = String(MOOD_NAMES[mood]) + " | auto=" + (autoMood ? "on" : "off");
    server.send(200, "text/plain", out);
  });

  server.on("/touch", HTTP_GET, []() {
    String out = "raw=" + String(lastTouchValue) +
                 " baseline=" + String(touchBaseline) +
                 " trigger<" + String(touchTriggerAt) +
                 " delta=" + String(touchBaseline - lastTouchValue);
    server.send(200, "text/plain", out);
  });

  server.on("/timer", HTTP_GET, []() {
    int mins = atoi(server.arg("min").c_str());
    if (mins > 0 && mins <= 600) {
      userAction();
      cdStart = millis();
      timerLen = mins * 60000UL;
      say("TIMER", "SET", 2000);
    }
    server.send(200, "text/plain", "OK");
  });

  server.on("/alarm", HTTP_GET, []() {
    int h, m;
    if (sscanf(server.arg("at").c_str(), "%d:%d", &h, &m) == 2) {
      alarmHour = h; alarmMin = m;
      userAction();
      say("ALARM", "SET", 2000);
    }
    server.send(200, "text/plain", "OK");
  });

  server.on("/stop", HTTP_GET, []() {
    timerLen = 0; alarmHour = -1;
    userAction();
    server.send(200, "text/plain", "OK");
  });

  server.on("/remind", HTTP_GET, []() {
    remindOn = server.arg("on") == "1";
    server.send(200, "text/plain", "OK");
  });

  server.begin();
  Serial.println(F("Web server started"));

  drawFace();
  lastActivity = lastClock = millis();
  for (Reminder &r : reminders) r.last = millis();
}

// ---------- loop ----------
void loop() {
  server.handleClient();
  handleTouchSensor();

  unsigned long now = millis();

  if (Serial.available()) {
    char c = Serial.read();
    if (c && strchr("nhsuam", c)) userAction();
    if (c == 'c') { startClock(); Serial.println(clockShowing ? "clock OK" : "no NTP time"); }
    switch (c) {
      case 'n': applyMood(NEUTRAL);   autoMood = false; lastMood = now; break;
      case 'h': applyMood(HAPPY);     autoMood = false; lastMood = now; break;
      case 's': applyMood(SLEEPY);    autoMood = false; lastMood = now; break;
      case 'u': applyMood(SURPRISED); autoMood = false; lastMood = now; break;
      case 'a': applyMood(ANGRY);     autoMood = false; lastMood = now; break;
      case 'm': applyMood((Mood)((mood + 1) % MOOD_COUNT)); autoMood = false; lastMood = now; break;
      case 'A': autoMood = !autoMood;
                if (autoMood) { lastMood = now; moodInterval = random(6000, 14000); }
                Serial.print(F("Auto -> "));
                Serial.println(autoMood ? F("ON") : F("OFF"));
                break;
      case 'i': display.invertDisplay(true);  break;
      case 'I': display.invertDisplay(false); break;
      case 't':
                Serial.print(F("raw=")); Serial.print(lastTouchValue);
                Serial.print(F(" baseline=")); Serial.print(touchBaseline);
                Serial.print(F(" trigger<")); Serial.print(touchTriggerAt);
                Serial.print(F(" delta=")); Serial.println(touchBaseline - lastTouchValue);
                break;
      case 'r': setupTouchSensor(); break;
    }
  }

  // blink
  if (blinking) {
    if (now - blinkStart > BLINK_DURATION) blinking = false;
  } else if (now - blinkStart > nextBlink) {
    blinking = true;
    blinkStart = now;
    nextBlink = random(2000, 6000);
  }

  // auto mood
  if (autoMood && !asleep && (now - lastMood > moodInterval)) {
    lastMood = now;
    moodInterval = random(6000, 14000);
    Mood newMood = (Mood)random(0, MOOD_COUNT);
    if (newMood == mood) newMood = (Mood)((mood + 1) % MOOD_COUNT);
    applyMood(newMood);
    Serial.print(F("Mood -> "));
    Serial.println((int)newMood);
  }

  // look around: quick darts, often back to center
  if (now - lastLook > lookInterval) {
    lastLook = now;
    bool center = random(0, 3) == 0;
    targetX = center ? 0 : random(-12, 13);
    targetY = center ? 0 : random(-6, 7);
    lookInterval = random(900, 3000);
  }

  // sleep on idle: yawn, then Zzz
  if (!asleep && !touchDown && !timerLen && millis() - lastActivity > IDLE_SLEEP_MS) {
    asleep = true;
    yawnStart = millis();
    applyMood(SLEEPY);
  }

  checkTimers();

  if (!clockShowing && !touchDown && millis() - lastClock > CLOCK_EVERY_MS) startClock();
  if (clockShowing && millis() - clockStart > CLOCK_SHOW_MS) clockShowing = false;

  if (mood == SUS) { targetX = 10; targetY = 0; }
  if (millis() - lastFrame >= 30) {
    lastFrame = millis();
    stepFace();
    drawFace();
  }

  delay(2);
}
