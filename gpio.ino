#include <SPI.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>
#include <WebServer.h>

#define I2C_SDA 17
#define I2C_SCL 18

#define SCREEN_WIDTH  128
#define SCREEN_HEIGHT 64
#define OLED_RESET    -1
#define SCREEN_ADDRESS 0x3C

// --- Touch sensor (jumper wire on GPIO4) ---
#define TOUCH_PIN           4      // GPIO4 = Touch T4 on ESP32-S3
#define TOUCH_MARGIN_PCT    40     // Trigger when reading drops 40% below baseline
#define TOUCH_DEBOUNCE_MS   300    // Avoid multiple triggers per touch

// --- WiFi credentials ---
const char* WIFI_SSID = "FTTH-3680";
const char* WIFI_PASS = "pvlp@3301";

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
WebServer server(80);

enum Mood { NEUTRAL, HAPPY, SLEEPY, SURPRISED, ANGRY };
Mood mood = NEUTRAL;

const int EYE_RADIUS  = 13;
const int LEFT_EYE_X  = 40;
const int RIGHT_EYE_X = 88;
const int EYE_Y       = 24;
const int NOSE_Y      = 40;
const int MOUTH_Y     = 52;

int pupilR    = 6;
int maxOffset = 5;

int pupilDX = 0, pupilDY = 0;
int targetDX = 0, targetDY = 0;

bool blinking = false;
unsigned long blinkStart = 0;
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
unsigned long lastTouchTime = 0;
bool touchTriggered = false;

// forward declarations
void drawFace();
void applyMood(Mood m);

// ---------- helpers ----------
void drawThickLine(int x0, int y0, int x1, int y1, int thickness, uint16_t color) {
  int dx = abs(x1 - x0);
  int dy = abs(y1 - y0);
  int steps = max(dx, dy);
  if (steps == 0) {
    display.fillCircle(x0, y0, thickness / 2, color);
    return;
  }
  for (int i = 0; i <= steps; i++) {
    float u = (float)i / steps;
    int x = x0 + (int)((x1 - x0) * u + 0.5f);
    int y = y0 + (int)((y1 - y0) * u + 0.5f);
    display.fillCircle(x, y, thickness / 2, color);
  }
}

void drawThickArc(int cx, int cy, int r, uint8_t corners, uint16_t color, int thick) {
  for (int i = 0; i < thick; i++) {
    display.drawCircleHelper(cx, cy, r - i, corners, color);
  }
}

// ---------- mood / sizing ----------
void applyMood(Mood m) {
  mood = m;
  switch (m) {
    case HAPPY:     pupilR = 6; maxOffset = 5; break;
    case SLEEPY:    pupilR = 4; maxOffset = 4; break;
    case SURPRISED: pupilR = 3; maxOffset = 4; break;
    case ANGRY:     pupilR = 4; maxOffset = 4; break;
    default:        pupilR = 6; maxOffset = 5; break;
  }
  if (pupilDX >  maxOffset) pupilDX =  maxOffset;
  if (pupilDX < -maxOffset) pupilDX = -maxOffset;
  if (pupilDY >  maxOffset) pupilDY =  maxOffset;
  if (pupilDY < -maxOffset) pupilDY = -maxOffset;
  drawFace();
}

// ---------- drawing ----------
void drawEyes() {
  if (blinking) {
    display.fillRect(LEFT_EYE_X  - EYE_RADIUS, EYE_Y - 2, EYE_RADIUS * 2, 4, WHITE);
    display.fillRect(RIGHT_EYE_X - EYE_RADIUS, EYE_Y - 2, EYE_RADIUS * 2, 4, WHITE);
    return;
  }
  switch (mood) {
    case HAPPY: {
      drawThickArc(LEFT_EYE_X,  EYE_Y + EYE_RADIUS / 2, EYE_RADIUS, 0x2 | 0x1, WHITE, 3);
      drawThickArc(RIGHT_EYE_X, EYE_Y + EYE_RADIUS / 2, EYE_RADIUS, 0x2 | 0x1, WHITE, 3);
      break;
    }
    case SLEEPY: {
      display.fillCircle(LEFT_EYE_X,  EYE_Y, EYE_RADIUS, WHITE);
      display.fillRect(LEFT_EYE_X - EYE_RADIUS, EYE_Y - EYE_RADIUS, EYE_RADIUS * 2, EYE_RADIUS, BLACK);
      display.fillCircle(RIGHT_EYE_X, EYE_Y, EYE_RADIUS, WHITE);
      display.fillRect(RIGHT_EYE_X - EYE_RADIUS, EYE_Y - EYE_RADIUS, EYE_RADIUS * 2, EYE_RADIUS, BLACK);
      display.fillCircle(LEFT_EYE_X  + pupilDX, EYE_Y + pupilDY + 3, pupilR, BLACK);
      display.fillCircle(RIGHT_EYE_X + pupilDX, EYE_Y + pupilDY + 3, pupilR, BLACK);
      break;
    }
    case ANGRY: {
      display.fillCircle(LEFT_EYE_X,  EYE_Y, EYE_RADIUS, WHITE);
      display.fillCircle(RIGHT_EYE_X, EYE_Y, EYE_RADIUS, WHITE);
      display.fillCircle(LEFT_EYE_X  + pupilDX, EYE_Y + pupilDY, pupilR, BLACK);
      display.fillCircle(RIGHT_EYE_X + pupilDX, EYE_Y + pupilDY, pupilR, BLACK);
      drawThickLine(LEFT_EYE_X  - EYE_RADIUS, 6, LEFT_EYE_X  + EYE_RADIUS, 12, 3, WHITE);
      drawThickLine(RIGHT_EYE_X - EYE_RADIUS, 12, RIGHT_EYE_X + EYE_RADIUS, 6, 3, WHITE);
      break;
    }
    default: {
      display.fillCircle(LEFT_EYE_X,  EYE_Y, EYE_RADIUS, WHITE);
      display.fillCircle(RIGHT_EYE_X, EYE_Y, EYE_RADIUS, WHITE);
      display.fillCircle(LEFT_EYE_X  + pupilDX, EYE_Y + pupilDY, pupilR, BLACK);
      display.fillCircle(RIGHT_EYE_X + pupilDX, EYE_Y + pupilDY, pupilR, BLACK);
      display.fillCircle(LEFT_EYE_X  + pupilDX - 2, EYE_Y + pupilDY - 2, 2, WHITE);
      display.fillCircle(RIGHT_EYE_X + pupilDX - 2, EYE_Y + pupilDY - 2, 2, WHITE);
      break;
    }
  }
}

void drawNose() {
  display.drawLine(62, NOSE_Y - 2, 64, NOSE_Y + 2, WHITE);
  display.drawLine(64, NOSE_Y + 2, 66, NOSE_Y - 2, WHITE);
}

void drawMouth() {
  const int mx = 64;
  switch (mood) {
    case HAPPY: {
      display.fillCircle(mx, MOUTH_Y, 8, WHITE);
      display.fillRect(mx - 8, MOUTH_Y - 8, 16, 8, BLACK);
      break;
    }
    case SLEEPY: {
      display.fillRect(mx - 5, MOUTH_Y, 10, 2, WHITE);
      break;
    }
    case SURPRISED: {
      display.drawCircle(mx, MOUTH_Y, 5, WHITE);
      display.drawCircle(mx, MOUTH_Y, 4, WHITE);
      break;
    }
    case ANGRY: {
      display.fillCircle(mx, MOUTH_Y + 4, 8, WHITE);
      display.fillRect(mx - 8, MOUTH_Y + 4, 16, 8, BLACK);
      break;
    }
    default: {
      display.fillRect(mx - 8, MOUTH_Y - 1, 16, 3, WHITE);
      break;
    }
  }
}

void drawFace() {
  display.clearDisplay();
  drawEyes();
  drawMouth();
  display.display();
}

bool movePupilsTowardTarget() {
  bool changed = false;
  if (pupilDX < targetDX) { pupilDX++; changed = true; }
  else if (pupilDX > targetDX) { pupilDX--; changed = true; }
  if (pupilDY < targetDY) { pupilDY++; changed = true; }
  else if (pupilDY > targetDY) { pupilDY--; changed = true; }
  return changed;
}

// ---------- Touch sensor ----------
void setupTouchSensor() {
  // Average 16 samples for a stable baseline
  long sum = 0;
  for (int i = 0; i < 16; i++) {
    sum += touchRead(TOUCH_PIN);
    delay(5);
  }
  touchBaseline = sum / 16;

  // Relative trigger: reading must drop TOUCH_MARGIN_PCT% below baseline
  int margin = (touchBaseline * TOUCH_MARGIN_PCT) / 100;
  if (margin < 5) margin = 5;          // never trigger on tiny noise
  touchTriggerAt = touchBaseline - margin;
  if (touchTriggerAt < 1) touchTriggerAt = 1;

  Serial.print(F("Touch baseline: "));
  Serial.print(touchBaseline);
  Serial.print(F(" | trigger at: <"));
  Serial.println(touchTriggerAt);
}

void handleTouchSensor() {
  int touchValue = touchRead(TOUCH_PIN);
  lastTouchValue = touchValue;

  // On ESP32-S3 the reading DROPS when touched.
  if (touchValue < touchTriggerAt) {
    if (!touchTriggered && (millis() - lastTouchTime > TOUCH_DEBOUNCE_MS)) {
      touchTriggered = true;
      lastTouchTime = millis();

      Mood newMood = (Mood)((mood + 1) % 5);
      applyMood(newMood);
      autoMood = false;
      lastMood = millis();

      Serial.print(F("Touch! raw="));
      Serial.print(touchValue);
      Serial.print(F(" -> mood="));
      Serial.println((int)newMood);
    }
  } else {
    touchTriggered = false;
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
    async function send(url) {
      try { await fetch(url); } catch (e) {}
    }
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
        if (m) {
          autoState = (m[1] === 'on');
          updateAutoBtn();
        }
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

  // Touch sensor baseline + relative trigger point
  setupTouchSensor();

  // WiFi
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

  // Web routes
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

  // Touch diagnostics / calibration endpoint
  server.on("/touch", HTTP_GET, []() {
    String out = "raw=" + String(lastTouchValue) +
                 " baseline=" + String(touchBaseline) +
                 " trigger<" + String(touchTriggerAt) +
                 " delta=" + String(touchBaseline - lastTouchValue);
    server.send(200, "text/plain", out);
  });

  server.begin();
  Serial.println(F("Web server started"));

  applyMood(NEUTRAL);
}

// ---------- loop ----------
void loop() {
  server.handleClient();
  handleTouchSensor();

  unsigned long now = millis();

  // Serial control
  if (Serial.available()) {
    char c = Serial.read();
    switch (c) {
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
      case 't': // live touch reading for calibration
                Serial.print(F("raw=")); Serial.print(lastTouchValue);
                Serial.print(F(" baseline=")); Serial.print(touchBaseline);
                Serial.print(F(" trigger<")); Serial.print(touchTriggerAt);
                Serial.print(F(" delta=")); Serial.println(touchBaseline - lastTouchValue);
                break;
      case 'r': // re-baseline touch sensor at runtime
                setupTouchSensor();
                break;
    }
  }

  // blink
  if (blinking) {
    if (now - blinkStart > BLINK_DURATION) {
      blinking = false;
      drawFace();
    }
  } else {
    if (random(0, 400) == 0) {
      blinking = true;
      blinkStart = now;
      drawFace();
    }
  }

  // auto mood (only if autoMood is ON)
  if (autoMood && (now - lastMood > moodInterval)) {
    lastMood = now;
    moodInterval = random(6000, 14000);
    Mood newMood = (Mood)random(0, 5);
    if (newMood == mood) newMood = (Mood)((mood + 1) % 5);
    applyMood(newMood);
    Serial.print(F("Mood -> "));
    Serial.println((int)newMood);
  }

  // look around (always active)
  if (now - lastLook > lookInterval) {
    lastLook = now;
    targetDX = random(-maxOffset, maxOffset + 1);
    targetDY = random(-maxOffset, maxOffset + 1);
    lookInterval = random(900, 3000);
  }

  // smooth pupils
  if (!blinking) {
    if (movePupilsTowardTarget()) drawFace();
  }

  delay(20);
}
