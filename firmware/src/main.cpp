#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClient.h>
#include <ArduinoOTA.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ArduinoJson.h>

// --- CONFIGURACION WIFI Y UBUNTU ---
const char* WIFI_SSID    = "VANCED";
const char* WIFI_PASS    = "Protecxin120ml";
const char* UBUNTU_HOST  = "192.168.100.230"; // IP Ubuntu
const int   UBUNTU_PORT  = 5000;
const char* OTA_HOSTNAME = "esp8266-dashboard";

// --- PINES OLED Y BOTONES ---
#define OLED_SDA 12
#define OLED_SCL 14
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define OLED_ADDR 0x3C
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

#define BTN_NEXT   D7 // GPIO13
#define BTN_SELECT D2 // GPIO4
#define BAT_PIN    A0

enum ViewId {
  VIEW_OPENCODE = 0,
  VIEW_MAIL     = 1,
  VIEW_CALENDAR = 2,
  VIEW_WEATHER  = 3,
  VIEW_MEDIA    = 4,
  VIEW_POMODORO = 5,
  VIEW_DEVICE   = 6,
  VIEW_OTA      = 7,
  VIEW_COUNT    = 8
};

int currentView = VIEW_OPENCODE;
bool inSubmenu = false;
int submenuIndex = 0;
bool otaPriorityMode = false;

// Auto-rotacion y alertas
bool autoRotateEnabled = true;
unsigned long lastAutoSlideMs = 0;
unsigned long manualPauseUntilMs = 0;
const unsigned long AUTO_SLIDE_INTERVAL_MS = 8000;
const unsigned long MANUAL_PAUSE_MS        = 20000;

bool calAlertActive = false;
String lastDismissedEventKey = "";

// Pomodoro (25 min trabajo / 5 min descanso)
bool pomRunning = false;
bool pomBreakPhase = false;
bool pomAlertBreak = false;
int pomRemainingSec = 25 * 60;
unsigned long lastPomTickMs = 0;

// Multimedia
bool mediaPlaying = false;
String mediaState  = "Detenido";
String mediaTitle  = "Sin reproduccion";
String mediaArtist = "";

// Conexion y datos
bool apiOk = false;
int lastHttpCode = 0;
unsigned long lastSuccessMs = 0;

String ocTokens     = "--";
String ocContext    = "--%";
String ocModel      = "OpenCode";
String mailUnread   = "0";
String mailToday    = "0";
String mailSender   = "Nadie";
String mailTop      = "Sin correos";
String calTodayCnt  = "0";
String calNext      = "Sin eventos";
String calTime      = "--:--";
String weatherTemp  = "--C";
String weatherDesc  = "Clima";
String weatherSub   = "--";
String weatherIcon  = "clear";

const int MAX_PROJECTS = 6;
String projects[MAX_PROJECTS];
int projectCount = 0;

unsigned long lastPollMs = 0;
const unsigned long POLL_INTERVAL_MS = 8000;

// Control de botones (clic corto vs pulsacion larga)
const unsigned long DEBOUNCE_MS   = 50;
const unsigned long LONG_PRESS_MS = 650;

bool nextBtnWasDown = false;
bool nextLongFired  = false;
unsigned long nextDownMs = 0;

bool selBtnWasDown = false;
bool selLongFired  = false;
unsigned long selDownMs = 0;

int readBatteryPercent(float* outVolts = nullptr) {
  long sum = 0;
  for (int i = 0; i < 8; i++) {
    sum += analogRead(BAT_PIN);
    delay(2);
  }
  float volts = ((sum / 8.0f) / 1023.0f) * 4.20f;
  if (outVolts) *outVolts = volts;
  if (volts < 2.50f) return -1;
  return constrain((int)round(((volts - 3.20f) / 1.00f) * 100.0f), 0, 100);
}

void drawBootScreen(const char* statusLine, const char* detailLine, int progressPct) {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  // Franja amarilla superior
  display.setTextSize(1);
  display.setCursor(10, 4);
  display.print("ESP8266 DASHBOARD");

  // Zona celeste inferior
  display.setCursor(0, 20);
  display.println(statusLine);
  display.setCursor(0, 32);
  display.println(detailLine);

  // Barra de progreso
  int barW = 120;
  int fillW = map(constrain(progressPct, 0, 100), 0, 100, 0, barW - 4);
  display.drawRect(4, 48, barW, 10, SSD1306_WHITE);
  if (fillW > 0) {
    display.fillRect(6, 50, fillW, 6, SSD1306_WHITE);
  }

  display.display();
}

void drawWeatherIcon(int x, int y, const String& iconType) {
  if (iconType == "clear") {
    display.drawCircle(x + 16, y + 16, 7, SSD1306_WHITE);
    display.drawLine(x + 16, y + 3,  x + 16, y + 6,  SSD1306_WHITE);
    display.drawLine(x + 16, y + 26, x + 16, y + 29, SSD1306_WHITE);
    display.drawLine(x + 3,  y + 16, x + 6,  y + 16, SSD1306_WHITE);
    display.drawLine(x + 26, y + 16, x + 29, y + 16, SSD1306_WHITE);
    display.drawLine(x + 7,  y + 7,  x + 9,  y + 9,  SSD1306_WHITE);
    display.drawLine(x + 23, y + 23, x + 25, y + 25, SSD1306_WHITE);
    display.drawLine(x + 25, y + 7,  x + 23, y + 9,  SSD1306_WHITE);
    display.drawLine(x + 9,  y + 23, x + 7,  y + 25, SSD1306_WHITE);
    return;
  }

  display.fillCircle(x + 11, y + 13, 5, SSD1306_WHITE);
  display.fillCircle(x + 18, y + 11, 6, SSD1306_WHITE);
  display.fillCircle(x + 24, y + 14, 4, SSD1306_WHITE);
  display.fillRect(x + 10, y + 13, 15, 6, SSD1306_WHITE);

  if (iconType == "rain_light") {
    display.drawLine(x + 12, y + 22, x + 10, y + 26, SSD1306_WHITE);
    display.drawLine(x + 20, y + 22, x + 18, y + 26, SSD1306_WHITE);
  } else if (iconType == "rain_heavy") {
    display.drawLine(x + 10, y + 21, x + 7,  y + 28, SSD1306_WHITE);
    display.drawLine(x + 15, y + 21, x + 12, y + 28, SSD1306_WHITE);
    display.drawLine(x + 20, y + 21, x + 17, y + 28, SSD1306_WHITE);
    display.drawLine(x + 25, y + 21, x + 22, y + 28, SSD1306_WHITE);
  } else if (iconType == "thunder") {
    display.drawLine(x + 17, y + 19, x + 13, y + 25, SSD1306_WHITE);
    display.drawLine(x + 13, y + 25, x + 18, y + 25, SSD1306_WHITE);
    display.drawLine(x + 18, y + 25, x + 14, y + 31, SSD1306_WHITE);
    display.drawLine(x + 9,  y + 22, x + 7,  y + 27, SSD1306_WHITE);
    display.drawLine(x + 24, y + 22, x + 22, y + 27, SSD1306_WHITE);
  }
}

void drawStatusMessage(const char* line1, const char* line2 = "", const char* line3 = "") {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 18);
  display.println(line1);
  if (strlen(line2) > 0) { display.setCursor(0, 32); display.println(line2); }
  if (strlen(line3) > 0) { display.setCursor(0, 46); display.println(line3); }
  display.display();
}

void setupOTA() {
  ArduinoOTA.setHostname(OTA_HOSTNAME);
  ArduinoOTA.onStart([]() {
    otaPriorityMode = true;
    drawStatusMessage("RECIBIENDO OTA...", "No desconectar", "ni apagar placa");
  });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    char buf[24];
    snprintf(buf, sizeof(buf), "Progreso: %d%%", (total > 0) ? (progress * 100 / total) : 0);
    drawStatusMessage("ACTUALIZANDO OTA", buf);
  });
  ArduinoOTA.onEnd([]() { drawStatusMessage("OTA COMPLETA!", "Reiniciando..."); });
  ArduinoOTA.onError([](ota_error_t error) {
    (void)error;
    otaPriorityMode = false;
    drawStatusMessage("ERROR EN OTA", "Reintentando...");
    delay(1200);
  });
  ArduinoOTA.begin();
}

bool fetchStatusFromUbuntu() {
  if (WiFi.status() != WL_CONNECTED) { apiOk = false; return false; }

  WiFiClient client;
  HTTPClient http;
  String url = "http://" + String(UBUNTU_HOST) + ":" + String(UBUNTU_PORT) + "/status";

  http.setTimeout(3000);
  if (!http.begin(client, url)) { apiOk = false; return false; }

  int httpCode = http.GET();
  lastHttpCode = httpCode;
  if (httpCode != HTTP_CODE_OK) { apiOk = false; http.end(); return false; }

  String payload = http.getString();
  http.end();

  JsonDocument doc;
  if (deserializeJson(doc, payload)) { apiOk = false; return false; }

  ocTokens     = doc["opencode"]["tokens"]  | "--";
  ocContext    = doc["opencode"]["context"] | "--%";
  ocModel      = doc["opencode"]["model"]   | "Sin datos";
  mailUnread   = doc["mail"]["unread"]      | "0";
  mailToday    = doc["mail"]["today"]       | "0";
  mailSender   = doc["mail"]["sender"]      | "Nadie";
  mailTop      = doc["mail"]["top"]         | "Sin correos";
  calTodayCnt  = doc["calendar"]["today_count"] | "0";
  calNext      = doc["calendar"]["next"]    | "Sin eventos";
  calTime      = doc["calendar"]["time"]    | "--:--";
  bool alert   = doc["calendar"]["alert"]   | false;
  weatherTemp  = doc["weather"]["temp"]     | "--C";
  weatherDesc  = doc["weather"]["desc"]     | "Clima";
  weatherSub   = doc["weather"]["sub"]      | "--";
  weatherIcon  = doc["weather"]["icon"]     | "clear";
  mediaPlaying = doc["media"]["playing"]    | false;
  mediaState   = doc["media"]["state"]      | "Detenido";
  mediaTitle   = doc["media"]["title"]      | "Sin reproduccion";
  mediaArtist  = doc["media"]["artist"]     | "";

  String eventKey = calTime + "_" + calNext;
  if (alert && eventKey != lastDismissedEventKey) {
    calAlertActive = true;
    inSubmenu = false;
    currentView = VIEW_CALENDAR;
  } else if (!alert) {
    calAlertActive = false;
  }

  if (!calAlertActive && !inSubmenu && !pomRunning && mediaPlaying && millis() >= manualPauseUntilMs) {
    currentView = VIEW_MEDIA;
  }

  projectCount = 0;
  JsonArray arr = doc["opencode"]["projects"].as<JsonArray>();
  if (!arr.isNull()) {
    for (JsonVariant v : arr) {
      if (projectCount < MAX_PROJECTS && v.is<const char*>()) {
        projects[projectCount++] = String(v.as<const char*>());
      }
    }
  }
  if (submenuIndex >= projectCount) submenuIndex = 0;

  apiOk = true;
  lastSuccessMs = millis();
  return true;
}

void sendActionToUbuntu(const String& viewName, const String& itemArg = "") {
  if (WiFi.status() != WL_CONNECTED) return;
  WiFiClient client;
  HTTPClient http;
  String url = "http://" + String(UBUNTU_HOST) + ":" + String(UBUNTU_PORT) + "/action?view=" + viewName;
  if (itemArg.length() > 0) {
    String encoded = itemArg;
    encoded.replace(" ", "%20");
    url += "&item=" + encoded;
  }
  http.setTimeout(2500);
  http.begin(client, url);
  int code = http.GET();
  http.end();

  if (viewName != "media") {
    drawStatusMessage(code == 200 ? "Accion enviada" : "Error conexion", itemArg.c_str());
    delay(450);
  }
}

void drawDashboard() {
  if (otaPriorityMode) return;

  bool wifiConnected = (WiFi.status() == WL_CONNECTED);

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);

  // Franja amarilla superior
  display.setCursor(0, 1);
  if (pomAlertBreak) {
    display.print("!! HORA DE DESCANSO !!");
  } else if (calAlertActive) {
    display.print("!! EVENTO PROXIMO !!");
  } else {
    const char* titles[] = {
      "1/8 OPENCODE", "2/8 CORREO", "3/8 AGENDA", "4/8 CLIMA",
      "5/8 MEDIA", "6/8 POMODORO", "7/8 EQUIPO", "8/8 OTA"
    };
    display.print(titles[currentView]);

    display.setCursor(86, 1);
    if (mediaPlaying && currentView == VIEW_MEDIA) display.print("PLAY ");
    else if (autoRotateEnabled && millis() >= manualPauseUntilMs) display.print("A ");
    else display.print("M ");

    if (!wifiConnected) display.print("NoWiFi");
    else if (apiOk) display.print("OK");
    else display.print("ERR");
  }

  // Alerta de descanso Pomodoro
  if (pomAlertBreak) {
    display.drawRect(0, 16, 128, 48, SSD1306_WHITE);
    display.setCursor(6, 20);
    display.setTextSize(2);
    display.println("DESCANSO");
    display.setTextSize(1);
    display.setCursor(6, 41);
    display.println("Pausa 5 min lista");
    display.setCursor(6, 52);
    display.println("Pulsa boton para OK");
    display.display();
    return;
  }

  // Popup de evento proximo
  if (calAlertActive) {
    display.drawRect(0, 16, 128, 48, SSD1306_WHITE);
    display.setCursor(6, 20);
    display.setTextSize(2);
    display.println(calTime);
    display.setTextSize(1);
    display.setCursor(6, 40);
    display.println(calNext.substring(0, 19));
    display.setCursor(6, 52);
    display.println("Pulsa boton para OK");
    display.display();
    return;
  }

  // Aviso si no hay WiFi o no responde server.py en vistas que dependen del servidor
  bool needsBackend = (currentView == VIEW_OPENCODE || currentView == VIEW_MAIL ||
                       currentView == VIEW_CALENDAR || currentView == VIEW_WEATHER ||
                       currentView == VIEW_MEDIA);
  if (needsBackend && (!wifiConnected || !apiOk)) {
    display.drawRect(0, 16, 128, 48, SSD1306_WHITE);
    display.setCursor(6, 21);
    display.setTextSize(1);
    if (!wifiConnected) {
      display.println("SIN CONEXION WIFI");
      display.setCursor(6, 34);
      display.print("Red: ");
      display.println(WIFI_SSID);
      display.setCursor(6, 47);
      display.println("Reconectando...");
    } else {
      display.println("SIN CONEXION SERVER");
      display.setCursor(6, 34);
      display.printf("%s:%d", UBUNTU_HOST, UBUNTU_PORT);
      display.setCursor(6, 47);
      display.println("Inicia server.py");
    }
    display.display();
    return;
  }

  // Submenu proyectos OpenCode
  if (inSubmenu && currentView == VIEW_OPENCODE) {
    display.setCursor(0, 16);
    display.println("Abrir proyecto:");
    if (projectCount == 0) {
      display.setCursor(0, 30);
      display.println("Sin carpetas");
    } else {
      int startIdx = (submenuIndex >= 4) ? (submenuIndex - 3) : 0;
      for (int row = 0; row < 4 && (startIdx + row) < projectCount; row++) {
        int idx = startIdx + row;
        display.setCursor(0, 27 + row * 9);
        display.print(idx == submenuIndex ? "> " : "  ");
        display.println(projects[idx].substring(0, 18));
      }
    }
    display.display();
    return;
  }

  switch (currentView) {
    case VIEW_OPENCODE:
      display.setCursor(0, 17);
      display.setTextSize(2);
      display.print(ocTokens);
      display.print(" ");
      display.println(ocContext);
      display.setTextSize(1);
      display.setCursor(0, 38);
      display.print("Mod: ");
      display.println(ocModel.substring(0, 16));
      display.setCursor(0, 51);
      display.printf("Proyectos disp: %d", projectCount);
      break;

    case VIEW_MAIL:
      display.setCursor(0, 17);
      display.setTextSize(2);
      display.print(mailUnread);
      display.setTextSize(1);
      display.setCursor(62, 21);
      display.print("Hoy: ");
      display.println(mailToday);
      display.setCursor(0, 38);
      display.print("De: ");
      display.println(mailSender.substring(0, 17));
      display.setCursor(0, 51);
      display.println(mailTop.substring(0, 21));
      break;

    case VIEW_CALENDAR:
      display.setCursor(0, 17);
      display.setTextSize(2);
      display.print(calTime);
      display.setTextSize(1);
      display.setCursor(68, 21);
      display.print("Hoy: ");
      display.println(calTodayCnt);
      display.setCursor(0, 39);
      display.println("Proximo evento:");
      display.setCursor(0, 51);
      display.println(calNext.substring(0, 21));
      break;

    case VIEW_WEATHER:
      display.setCursor(0, 17);
      display.setTextSize(2);
      display.println(weatherTemp);
      display.setTextSize(1);
      display.setCursor(0, 39);
      display.println(weatherDesc.substring(0, 15));
      display.setCursor(0, 51);
      display.println(weatherSub.substring(0, 16));
      drawWeatherIcon(92, 18, weatherIcon);
      break;

    case VIEW_MEDIA:
      display.setCursor(0, 17);
      display.setTextSize(1);
      display.print(mediaPlaying ? "> " : "|| ");
      display.println(mediaState.substring(0, 18));
      display.setCursor(0, 30);
      display.println(mediaTitle.substring(0, 21));
      display.setCursor(0, 42);
      display.println(mediaArtist.length() > 0 ? mediaArtist.substring(0, 21) : "");
      display.setCursor(0, 54);
      display.println("<< Mantener | Mant >>");
      break;

    case VIEW_POMODORO: {
      int mins = pomRemainingSec / 60;
      int secs = pomRemainingSec % 60;
      int totalPhaseSec = pomBreakPhase ? (5 * 60) : (25 * 60);
      int barFill = map(constrain(pomRemainingSec, 0, totalPhaseSec), 0, totalPhaseSec, 0, 124);

      display.setCursor(0, 17);
      display.setTextSize(1);
      display.print(pomBreakPhase ? "DESCANSO" : "TRABAJO");
      display.setCursor(74, 17);
      display.print(pomRunning ? "[ACTIVO]" : "[PAUSA]");

      display.setCursor(34, 30);
      display.setTextSize(2);
      display.printf("%02d:%02d", mins, secs);

      display.drawRect(0, 52, 128, 8, SSD1306_WHITE);
      if (barFill > 0) {
        display.fillRect(2, 54, barFill, 4, SSD1306_WHITE);
      }
      break;
    }

    case VIEW_DEVICE: {
      float volts = 0.0f;
      int batPct = readBatteryPercent(&volts);
      unsigned long ageSec = apiOk ? ((millis() - lastSuccessMs) / 1000) : 0;

      display.setCursor(0, 17);
      display.setTextSize(1);
      display.print("IP: ");
      display.println(wifiConnected ? WiFi.localIP().toString() : "Sin WiFi");
      display.setCursor(0, 28);
      if (!wifiConnected) display.println("WiFi desconectado");
      else if (apiOk) display.printf("%d dBm | Sync: %lus", WiFi.RSSI(), ageSec);
      else display.printf("%d dBm | Sin server", WiFi.RSSI());
      display.setCursor(0, 42);
      display.setTextSize(2);
      if (batPct >= 0) display.printf("Bat: %d%%", batPct);
      else display.println("USB 5V");
      break;
    }

    case VIEW_OTA:
      display.setCursor(0, 18);
      display.setTextSize(1);
      display.println("MODO ACTUALIZACION");
      display.setCursor(0, 31);
      display.println(wifiConnected ? WiFi.localIP().toString() : "Sin WiFi");
      display.setCursor(0, 44);
      display.print("Host: ");
      display.println(OTA_HOSTNAME);
      break;
  }

  display.display();
}

void onNextShortPress() {
  unsigned long now = millis();
  otaPriorityMode = false;
  manualPauseUntilMs = now + MANUAL_PAUSE_MS;

  if (pomAlertBreak) {
    pomAlertBreak = false;
    drawDashboard();
    return;
  }

  if (calAlertActive) {
    calAlertActive = false;
    lastDismissedEventKey = calTime + "_" + calNext;
    drawDashboard();
    return;
  }

  if (inSubmenu && currentView == VIEW_OPENCODE) {
    if (projectCount > 0) submenuIndex = (submenuIndex + 1) % projectCount;
    else inSubmenu = false;
  } else {
    inSubmenu = false;
    submenuIndex = 0;
    currentView = (currentView + 1) % VIEW_COUNT;
  }
  drawDashboard();
}

void onNextLongPress() {
  unsigned long now = millis();
  manualPauseUntilMs = now + MANUAL_PAUSE_MS;

  if (currentView == VIEW_MEDIA) {
    sendActionToUbuntu("media", "previous");
    delay(180);
    fetchStatusFromUbuntu();
    drawDashboard();
  }
}

void onSelectShortPress() {
  unsigned long now = millis();
  manualPauseUntilMs = now + MANUAL_PAUSE_MS;

  if (pomAlertBreak) {
    pomAlertBreak = false;
    drawDashboard();
    return;
  }

  if (calAlertActive) {
    calAlertActive = false;
    lastDismissedEventKey = calTime + "_" + calNext;
    sendActionToUbuntu("calendar");
    drawDashboard();
    return;
  }

  if (currentView == VIEW_OPENCODE) {
    if (!inSubmenu) {
      if (projectCount > 0) { inSubmenu = true; submenuIndex = 0; }
      else sendActionToUbuntu("opencode", "default");
    } else {
      String chosen = projects[submenuIndex];
      inSubmenu = false;
      sendActionToUbuntu("opencode", chosen);
    }
  } else if (currentView == VIEW_MAIL) {
    sendActionToUbuntu("mail");
  } else if (currentView == VIEW_CALENDAR) {
    sendActionToUbuntu("calendar");
  } else if (currentView == VIEW_WEATHER) {
    sendActionToUbuntu("weather");
  } else if (currentView == VIEW_MEDIA) {
    sendActionToUbuntu("media", "play-pause");
    delay(150);
    fetchStatusFromUbuntu();
  } else if (currentView == VIEW_POMODORO) {
    pomRunning = !pomRunning;
    lastPomTickMs = now;
  } else if (currentView == VIEW_DEVICE) {
    autoRotateEnabled = !autoRotateEnabled;
    drawStatusMessage("Auto-rotacion:", autoRotateEnabled ? "ACTIVADA" : "DESACTIVADA");
    delay(500);
  } else if (currentView == VIEW_OTA) {
    drawStatusMessage("OTA LISTO", "Sube desde VS Code", "o Arduino IDE");
    delay(700);
  }
  drawDashboard();
}

void onSelectLongPress() {
  unsigned long now = millis();
  manualPauseUntilMs = now + MANUAL_PAUSE_MS;

  if (currentView == VIEW_MEDIA) {
    sendActionToUbuntu("media", "next");
    delay(180);
    fetchStatusFromUbuntu();
    drawDashboard();
  }
}

void handleButtons() {
  unsigned long now = millis();

  // --- BOTON SIGUIENTE (D7) ---
  bool nextIsDown = (digitalRead(BTN_NEXT) == LOW);
  if (nextIsDown && !nextBtnWasDown) {
    nextBtnWasDown = true;
    nextLongFired = false;
    nextDownMs = now;
  } else if (nextIsDown && nextBtnWasDown && !nextLongFired && (now - nextDownMs >= LONG_PRESS_MS)) {
    nextLongFired = true;
    onNextLongPress();
  } else if (!nextIsDown && nextBtnWasDown) {
    nextBtnWasDown = false;
    if (!nextLongFired && (now - nextDownMs >= DEBOUNCE_MS)) {
      onNextShortPress();
    }
  }

  // --- BOTON SELECCIONAR (D2) ---
  bool selIsDown = (digitalRead(BTN_SELECT) == LOW);
  if (selIsDown && !selBtnWasDown) {
    selBtnWasDown = true;
    selLongFired = false;
    selDownMs = now;
  } else if (selIsDown && selBtnWasDown && !selLongFired && (now - selDownMs >= LONG_PRESS_MS)) {
    selLongFired = true;
    onSelectLongPress();
  } else if (!selIsDown && selBtnWasDown) {
    selBtnWasDown = false;
    if (!selLongFired && (now - selDownMs >= DEBOUNCE_MS)) {
      onSelectShortPress();
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(BTN_NEXT, INPUT_PULLUP);
  pinMode(BTN_SELECT, INPUT_PULLUP);

  Wire.begin(OLED_SDA, OLED_SCL);
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)) for (;;);

  drawBootScreen("Iniciando sistema...", WIFI_SSID, 10);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  int retries = 0;
  while (WiFi.status() != WL_CONNECTED && retries < 40) {
    delay(250);
    retries++;
    int pct = 15 + (retries * 60 / 40);
    drawBootScreen("Conectando WiFi...", WIFI_SSID, pct);
  }

  if (WiFi.status() == WL_CONNECTED) {
    drawBootScreen("WiFi conectado!", WiFi.localIP().toString().c_str(), 85);
    setupOTA();
    delay(300);
    drawBootScreen("Sincronizando PC...", UBUNTU_HOST, 95);
    fetchStatusFromUbuntu();
    lastPollMs = millis();
  } else {
    drawBootScreen("Sin conexion WiFi", "Modo local activo", 100);
    delay(900);
  }

  lastAutoSlideMs = millis();
  lastPomTickMs = millis();
  drawDashboard();
}

void loop() {
  ArduinoOTA.handle();
  handleButtons();

  unsigned long now = millis();

  // Conteo de Pomodoro cada segundo
  if (pomRunning && (now - lastPomTickMs >= 1000)) {
    lastPomTickMs = now;
    if (pomRemainingSec > 0) {
      pomRemainingSec--;
    } else {
      if (!pomBreakPhase) {
        pomBreakPhase = true;
        pomRemainingSec = 5 * 60;
        pomAlertBreak = true;
        currentView = VIEW_POMODORO;
      } else {
        pomBreakPhase = false;
        pomRemainingSec = 25 * 60;
        pomRunning = false;
      }
    }
    if (!otaPriorityMode) drawDashboard();
  }

  if (!otaPriorityMode && (now - lastPollMs >= POLL_INTERVAL_MS)) {
    lastPollMs = now;
    fetchStatusFromUbuntu();
    drawDashboard();
  }

  // Cambio automatico de vista (no rota si hay reproduccion activa en VIEW_MEDIA o en OTA)
  if (!otaPriorityMode && !calAlertActive && !pomAlertBreak && !inSubmenu &&
      !(currentView == VIEW_MEDIA && mediaPlaying) &&
      autoRotateEnabled && now >= manualPauseUntilMs &&
      (now - lastAutoSlideMs >= AUTO_SLIDE_INTERVAL_MS)) {
    lastAutoSlideMs = now;
    currentView = (currentView + 1) % (VIEW_COUNT - 1);
    drawDashboard();
  }
}