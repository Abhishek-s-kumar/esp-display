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

enum Mood { NEUTRAL, HAPPY, SLEEPY, SURPRISED, ANGRY };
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
};
Eye cur = SHAPES[0];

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

// forward declarations
void drawFace();
void applyMood(Mood m);

// ---------- mood ----------
void applyMood(Mood m) {
  mood = m;        // eyes morph to new shape in stepFace()
}

// ---------- drawing ----------
void drawEye(int cx, int h, bool isLeft) {
  int w = cur.w;
  int x0 = cx - w / 2 + gazeX;
  int x1 = x0 + w;
  int top = EYE_Y + gazeY - h / 2;
  int r = min(cur.r, min(w, h) / 2);
  display.fillRoundRect(x0, top, w, h, r, WHITE);
  if (blinking) return;

  // upper lid: black slanted cut
  int dL = isLeft ? cur.lidOut : cur.lidIn;
  int dR = isLeft ? cur.lidIn  : cur.lidOut;
  if (dL > 0 || dR > 0) {
    display.fillTriangle(x0, top - 1, x1, top - 1, x1, top + dR - 1, BLACK);
    display.fillTriangle(x0, top - 1, x1, top + dR - 1, x0, top + dL - 1, BLACK);
  }
  // lower lid: black dome pushes up
  if (cur.lidBot > 0) {
    display.fillRoundRect(x0 - 2, top + h - cur.lidBot, w + 4, h, w / 2, BLACK);
  }
}

void drawFace() {
  display.clearDisplay();
  // eye on the side being looked at grows a bit
  int grow = blinking ? 0 : gazeX / 3;
  drawEye(LEFT_EYE_X,  cur.h - grow, true);
  drawEye(RIGHT_EYE_X, cur.h + grow, false);
  display.display();
}

// ease value toward target
bool ease(int &v, int target) {
  int d = target - v;
  if (d == 0) return false;
  v += (d / 2 != 0) ? d / 2 : d;
  return true;
}

bool stepFace() {
  Eye t = SHAPES[mood];
  if (blinking) t.h = 3;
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
  lastActivity = millis();
}

bool drawClock() {
  struct tm t;
  if (!getLocalTime(&t, 0)) return false;   // NTP not synced yet
  char buf[6];
  strftime(buf, sizeof(buf), "%H:%M", &t);
  display.clearDisplay();
  display.setTextSize(4);
  display.setTextColor(WHITE);
  display.setCursor(5, 18);
  display.print(buf);
  display.display();
  return true;
}

void startClock() {
  lastClock = millis();
  if (drawClock()) {
    clockShowing = true;
    clockStart = lastClockDraw = millis();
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
    if      (state == "neutral")   applyMood(NEUTRAL);
    else if (state == "happy")     applyMood(HAPPY);
    else if (state == "sleepy")    applyMood(SLEEPY);
    else if (state == "surprised") applyMood(SURPRISED);
    else if (state == "angry")     applyMood(ANGRY);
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
    static const char* names[] = {"neutral","happy","sleepy","surprised","angry"};
    String out = String(names[mood]) + " | auto=" + (autoMood ? "on" : "off");
    server.send(200, "text/plain", out);
  });

  server.on("/touch", HTTP_GET, []() {
    String out = "raw=" + String(lastTouchValue) +
                 " baseline=" + String(touchBaseline) +
                 " trigger<" + String(touchTriggerAt) +
                 " delta=" + String(touchBaseline - lastTouchValue);
    server.send(200, "text/plain", out);
  });
  server.on("/recal", HTTP_GET, []() {
    setupTouchSensor();
    lastActivity = millis();
    server.send(200, "text/plain", "baseline=" + String(touchBaseline) +
                " trigger=" + String(touchTriggerAt));
  });
  server.begin();
  Serial.println(F("Web server started"));

  drawFace();
  lastActivity = lastClock = millis();
}

// ---------- loop ----------
void loop() {
  server.handleClient();
  handleTouchSensor();

  unsigned long now = millis();

  if (Serial.available()) {
    char c = Serial.read();
    if (c && strchr("nhsuam", c)) userAction();
if (c == 'c') { startClock(); Serial.println(clockShowing ? "clock OK" : "no NTP time"); }    switch (c) {
      case 'n': applyMood(NEUTRAL);   autoMood = false; lastMood = now; break;
      case 'h': applyMood(HAPPY);     autoMood = false; lastMood = now; break;
      case 's': applyMood(SLEEPY);    autoMood = false; lastMood = now; break;
      case 'u': applyMood(SURPRISED); autoMood = false; lastMood = now; break;
      case 'a': applyMood(ANGRY);     autoMood = false; lastMood = now; break;
      case 'm': applyMood((Mood)((mood + 1) % 5)); autoMood = false; lastMood = now; break;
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
    Mood newMood = (Mood)random(0, 5);
    if (newMood == mood) newMood = (Mood)((mood + 1) % 5);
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

  // sleep on idle (millis(), not now: lastActivity can be newer than now)
  if (!asleep && !touchDown && millis() - lastActivity > IDLE_SLEEP_MS) {
    asleep = true;
    applyMood(SLEEPY);
  }

  // clock
  if (!clockShowing && !touchDown && millis() - lastClock > CLOCK_EVERY_MS) startClock();

  if (clockShowing) {
    if (millis() - clockStart > CLOCK_SHOW_MS) {
      clockShowing = false;
      drawFace();
    } else if (millis() - lastClockDraw > 1000) {
      lastClockDraw = millis();
      drawClock();
    }
  } else if (stepFace()) {
    drawFace();
  } else if (clockStart && millis() - lastActivity < 100) {
    drawFace();   // clear clock screen if a touch cancelled it
  }

  delay(20);
}
