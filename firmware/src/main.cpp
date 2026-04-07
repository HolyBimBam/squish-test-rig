/**
 * Squish Test Rig
 *
 * Compression testing for material samples using HX711 load cell.
 * Web interface for monitoring force readings, calibration, and data logging.
 *
 * Hardware:
 * - ESP32 DevKit
 * - HX711 24-bit ADC with load cell
 */

#include <Arduino.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include <HX711.h>

// =============================================================================
// PIN DEFINITIONS
// =============================================================================

// HX711 Load Cell ADC
#define PIN_HX711_D0    5   // Data (D0)
#define PIN_HX711_CLK   4   // Clock (CLK)

// Status LED (built-in on most ESP32 devkits)
#define PIN_LED         2

// =============================================================================
// CONSTANTS
// =============================================================================

// HX711 settings
constexpr int HX711_GAIN = 128;          // Gain for channel A (128 or 64)
constexpr int HX711_SAMPLES = 10;        // Samples for averaging

// WiFi - Station mode (connect to existing network)
const char* WIFI_SSID = "FW Studio";
const char* WIFI_PASS = "Kupferfabrik";
const char* MDNS_HOSTNAME = "squishrig";
constexpr int WIFI_CONNECT_TIMEOUT = 15;  // seconds

// WiFi - AP mode (fallback)
const char* AP_SSID = "SquishRig";
const char* AP_PASS = "testrig123";

// Data logging
constexpr int MAX_LOG_POINTS = 1000;     // Max data points per test
constexpr int LOG_INTERVAL_MS = 100;     // Logging interval during test

// =============================================================================
// GLOBAL OBJECTS
// =============================================================================

// Load cell
HX711 loadCell;

// Web server
AsyncWebServer server(80);

// Settings storage
Preferences prefs;

// WiFi state
bool wifiStationMode = false;

// =============================================================================
// TEST STATE
// =============================================================================

enum class TestState {
    IDLE,
    RUNNING,
    PAUSED,
    COMPLETED
};

struct TestConfig {
    int targetDurationS = 60;         // Test duration in seconds
    float maxForceN = 100.0f;         // Force limit (for safety)
    String sampleName = "sample";     // Sample identifier
};

struct DataPoint {
    unsigned long timestamp;          // ms since test start
    float forceN;                     // Force in Newtons
};

volatile TestState currentState = TestState::IDLE;
TestConfig testConfig;
std::vector<DataPoint> testData;
unsigned long testStartTime = 0;
unsigned long lastLogTime = 0;
int testNumber = 0;

// =============================================================================
// LOAD CELL
// =============================================================================

float loadCellCalibrationFactor = 1.0f;  // Raw units per Newton
float loadCellZeroOffset = 0.0f;
bool loadCellPresent = false;
float lastForceReading = 0.0f;  // Cached reading

// Tare/calibrate requests from web handlers (processed in loop())
volatile bool tareRequested = false;
volatile bool calibrateRequested = false;
volatile float calibrateForceN = 0.0f;
volatile bool tareComplete = false;
volatile bool calibrateComplete = false;

bool initLoadCell() {
    loadCell.begin(PIN_HX711_D0, PIN_HX711_CLK);

    // Check if HX711 is responding
    if (!loadCell.wait_ready_timeout(1000)) {
        Serial.println("[LOAD] HX711 not found!");
        loadCellPresent = false;
        return false;
    }

    loadCell.set_gain(HX711_GAIN);

    loadCellPresent = true;
    Serial.println("[LOAD] HX711 initialized");
    return true;
}

float readForceN() {
    if (!loadCellPresent) {
        return 0.0f;
    }

    // Use wait_ready with short timeout, then read
    if (loadCell.wait_ready_timeout(50)) {
        long raw = loadCell.read();
        lastForceReading = (raw - loadCellZeroOffset) / loadCellCalibrationFactor;
    }

    return lastForceReading;
}

float readForceNSmooth() {
    if (!loadCellPresent || !loadCell.is_ready()) {
        return 0.0f;
    }

    long raw = loadCell.read_average(HX711_SAMPLES);
    return (raw - loadCellZeroOffset) / loadCellCalibrationFactor;
}

void tareLoadCell() {
    if (!loadCellPresent) return;

    loadCellZeroOffset = loadCell.read_average(20);
    Serial.printf("[LOAD] Tared at offset: %.0f\n", loadCellZeroOffset);
}

void calibrateLoadCell(float knownForceN) {
    if (!loadCellPresent || knownForceN <= 0) return;

    long raw = loadCell.read_average(20);
    loadCellCalibrationFactor = (raw - loadCellZeroOffset) / knownForceN;
    Serial.printf("[LOAD] Calibrated: factor = %.4f\n", loadCellCalibrationFactor);
}

// Process tare/calibrate requests from web handlers (called from loop only)
void processLoadCellRequests() {
    if (tareRequested) {
        tareRequested = false;
        tareLoadCell();

        prefs.begin("squish", false);
        prefs.putFloat("cal_offset", loadCellZeroOffset);
        prefs.end();

        tareComplete = true;
    }

    if (calibrateRequested) {
        calibrateRequested = false;
        calibrateLoadCell(calibrateForceN);

        prefs.begin("squish", false);
        prefs.putFloat("cal_factor", loadCellCalibrationFactor);
        prefs.putFloat("cal_offset", loadCellZeroOffset);
        prefs.end();

        calibrateComplete = true;
    }
}

// =============================================================================
// DATA LOGGING
// =============================================================================

void startTest() {
    testData.clear();
    testData.reserve(MAX_LOG_POINTS);
    testStartTime = millis();
    lastLogTime = testStartTime;
    currentState = TestState::RUNNING;
    testNumber++;

    Serial.printf("[TEST] Started test #%d: %s\n", testNumber, testConfig.sampleName.c_str());
}

void logDataPoint() {
    if (currentState != TestState::RUNNING) return;
    if (testData.size() >= MAX_LOG_POINTS) return;

    unsigned long now = millis();
    if (now - lastLogTime < LOG_INTERVAL_MS) return;

    DataPoint dp;
    dp.timestamp = now - testStartTime;
    dp.forceN = readForceN();
    testData.push_back(dp);

    lastLogTime = now;
}

void stopTest() {
    currentState = TestState::COMPLETED;
    Serial.printf("[TEST] Completed with %d data points\n", testData.size());
}

String getTestDataCSV() {
    String csv = "timestamp_ms,force_N\n";
    for (const auto& dp : testData) {
        csv += String(dp.timestamp) + "," + String(dp.forceN, 4) + "\n";
    }
    return csv;
}

void saveTestToFile() {
    if (testData.empty()) return;

    // Create filename with timestamp
    char filename[64];
    snprintf(filename, sizeof(filename), "/logs/test_%04d_%s.csv",
             testNumber, testConfig.sampleName.c_str());

    File file = LittleFS.open(filename, "w");
    if (!file) {
        Serial.println("[FS] Failed to create log file");
        return;
    }

    // Write header
    file.println("timestamp_ms,force_N");

    // Write data
    for (const auto& dp : testData) {
        file.printf("%lu,%.4f\n", dp.timestamp, dp.forceN);
    }

    file.close();
    Serial.printf("[FS] Saved test data to %s\n", filename);
}

// =============================================================================
// WEB SERVER
// =============================================================================

void setupWebServer() {
    // Serve static files from LittleFS
    server.serveStatic("/", LittleFS, "/").setDefaultFile("index.html");

    // API: Status
    server.on("/api/status", HTTP_GET, [](AsyncWebServerRequest* request) {
        JsonDocument doc;
        doc["state"] = (int)currentState;
        doc["testNumber"] = testNumber;
        doc["dataPoints"] = testData.size();

        if (currentState == TestState::RUNNING) {
            doc["elapsedS"] = (millis() - testStartTime) / 1000.0f;
        }

        // Load cell (return cached reading — never read HX711 from async context)
        doc["loadCellPresent"] = loadCellPresent;
        if (loadCellPresent) {
            doc["forceN"] = lastForceReading;
        }

        // WiFi info
        doc["wifiMode"] = wifiStationMode ? "station" : "ap";
        doc["ip"] = wifiStationMode ? WiFi.localIP().toString() : WiFi.softAPIP().toString();

        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    // API: Start test
    server.on("/api/start", HTTP_POST, [](AsyncWebServerRequest* request) {
        if (currentState == TestState::IDLE || currentState == TestState::COMPLETED) {
            // Get sample name if provided
            if (request->hasParam("sample", true)) {
                testConfig.sampleName = request->getParam("sample", true)->value();
            }
            startTest();
            request->send(200, "application/json", "{\"status\":\"started\"}");
        } else {
            request->send(400, "application/json", "{\"error\":\"test already running\"}");
        }
    });

    // API: Stop test
    server.on("/api/stop", HTTP_POST, [](AsyncWebServerRequest* request) {
        if (currentState == TestState::RUNNING || currentState == TestState::PAUSED) {
            stopTest();
            saveTestToFile();
            request->send(200, "application/json", "{\"status\":\"stopped\"}");
        } else {
            request->send(400, "application/json", "{\"error\":\"no test running\"}");
        }
    });

    // API: Pause test
    server.on("/api/pause", HTTP_POST, [](AsyncWebServerRequest* request) {
        if (currentState == TestState::RUNNING) {
            currentState = TestState::PAUSED;
            request->send(200, "application/json", "{\"status\":\"paused\"}");
        } else {
            request->send(400, "application/json", "{\"error\":\"not running\"}");
        }
    });

    // API: Resume test
    server.on("/api/resume", HTTP_POST, [](AsyncWebServerRequest* request) {
        if (currentState == TestState::PAUSED) {
            currentState = TestState::RUNNING;
            request->send(200, "application/json", "{\"status\":\"resumed\"}");
        } else {
            request->send(400, "application/json", "{\"error\":\"not paused\"}");
        }
    });

    // API: Get current test data
    server.on("/api/data", HTTP_GET, [](AsyncWebServerRequest* request) {
        // Return last N points for live chart
        int count = 100;
        if (request->hasParam("count")) {
            count = request->getParam("count")->value().toInt();
        }

        JsonDocument doc;
        JsonArray timestamps = doc["timestamps"].to<JsonArray>();
        JsonArray forces = doc["forces"].to<JsonArray>();

        int start = max(0, (int)testData.size() - count);
        for (int i = start; i < (int)testData.size(); i++) {
            timestamps.add(testData[i].timestamp);
            forces.add(testData[i].forceN);
        }

        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    // API: Download test data as CSV
    server.on("/api/data/csv", HTTP_GET, [](AsyncWebServerRequest* request) {
        String csv = getTestDataCSV();
        AsyncWebServerResponse* response = request->beginResponse(200, "text/csv", csv);
        response->addHeader("Content-Disposition", "attachment; filename=test_data.csv");
        request->send(response);
    });

    // API: Load cell tare (request flag, processed in loop)
    server.on("/api/load-cell/tare", HTTP_POST, [](AsyncWebServerRequest* request) {
        tareComplete = false;
        tareRequested = true;

        // Return immediately — tare happens in loop()
        JsonDocument doc;
        doc["status"] = "tared";
        doc["offset"] = loadCellZeroOffset;

        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    // API: Load cell calibrate (request flag, processed in loop)
    server.on("/api/load-cell/calibrate", HTTP_POST, [](AsyncWebServerRequest* request) {
        if (!request->hasParam("force", true)) {
            request->send(400, "application/json", "{\"error\":\"missing force parameter\"}");
            return;
        }

        float knownForce = request->getParam("force", true)->value().toFloat();
        if (knownForce <= 0) {
            request->send(400, "application/json", "{\"error\":\"invalid force value\"}");
            return;
        }

        calibrateComplete = false;
        calibrateForceN = knownForce;
        calibrateRequested = true;

        // Return immediately — calibration happens in loop()
        JsonDocument doc;
        doc["status"] = "calibrated";
        doc["factor"] = loadCellCalibrationFactor;

        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    // API: List log files
    server.on("/api/logs", HTTP_GET, [](AsyncWebServerRequest* request) {
        JsonDocument doc;
        JsonArray files = doc["files"].to<JsonArray>();

        File root = LittleFS.open("/logs");
        if (root && root.isDirectory()) {
            File file = root.openNextFile();
            while (file) {
                if (!file.isDirectory()) {
                    JsonObject f = files.add<JsonObject>();
                    f["name"] = String(file.name());
                    f["size"] = file.size();
                }
                file = root.openNextFile();
            }
        }

        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    // API: Download log file
    server.on("/api/logs/download", HTTP_GET, [](AsyncWebServerRequest* request) {
        if (!request->hasParam("file")) {
            request->send(400, "text/plain", "Missing file parameter");
            return;
        }

        String filename = request->getParam("file")->value();
        String path = "/logs/" + filename;

        if (!LittleFS.exists(path)) {
            request->send(404, "text/plain", "File not found");
            return;
        }

        request->send(LittleFS, path, "text/csv", true);
    });

    // API: Delete log file
    server.on("/api/logs/delete", HTTP_DELETE, [](AsyncWebServerRequest* request) {
        if (!request->hasParam("file")) {
            request->send(400, "application/json", "{\"error\":\"missing file\"}");
            return;
        }

        String filename = request->getParam("file")->value();
        String path = "/logs/" + filename;

        if (LittleFS.exists(path)) {
            LittleFS.remove(path);
            request->send(200, "application/json", "{\"status\":\"deleted\"}");
        } else {
            request->send(404, "application/json", "{\"error\":\"file not found\"}");
        }
    });

    // API: Delete all logs
    server.on("/api/logs/delete-all", HTTP_DELETE, [](AsyncWebServerRequest* request) {
        File root = LittleFS.open("/logs");
        if (root && root.isDirectory()) {
            File file = root.openNextFile();
            while (file) {
                String path = String("/logs/") + file.name();
                file.close();
                LittleFS.remove(path);
                file = root.openNextFile();
            }
        }
        request->send(200, "application/json", "{\"status\":\"all deleted\"}");
    });

    // API: Settings
    server.on("/api/settings", HTTP_GET, [](AsyncWebServerRequest* request) {
        JsonDocument doc;

        doc["wifi"]["mode"] = wifiStationMode ? "station" : "ap";
        doc["wifi"]["ssid"] = wifiStationMode ? WIFI_SSID : AP_SSID;
        doc["wifi"]["apSSID"] = AP_SSID;
        doc["ip"] = wifiStationMode ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
        doc["hostname"] = MDNS_HOSTNAME;

        doc["loadCell"]["factor"] = loadCellCalibrationFactor;
        doc["loadCell"]["offset"] = loadCellZeroOffset;

        String response;
        serializeJson(doc, response);
        request->send(200, "application/json", response);
    });

    // API: Reboot
    server.on("/api/reboot", HTTP_POST, [](AsyncWebServerRequest* request) {
        request->send(200, "application/json", "{\"status\":\"rebooting\"}");
        delay(500);
        ESP.restart();
    });

    server.begin();
    Serial.println("[WEB] Server started");
}

// =============================================================================
// WIFI SETUP
// =============================================================================

void setupWiFi() {
    Serial.printf("[WIFI] Connecting to %s...\n", WIFI_SSID);

    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);

    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < WIFI_CONNECT_TIMEOUT * 2) {
        delay(500);
        Serial.print(".");
        attempts++;
    }
    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {
        wifiStationMode = true;
        Serial.printf("[WIFI] Connected to %s\n", WIFI_SSID);
        Serial.printf("[WIFI] IP: %s\n", WiFi.localIP().toString().c_str());

        if (MDNS.begin(MDNS_HOSTNAME)) {
            MDNS.addService("http", "tcp", 80);
            Serial.printf("[WIFI] mDNS: http://%s.local\n", MDNS_HOSTNAME);
        }
    } else {
        wifiStationMode = false;
        Serial.println("[WIFI] Connection failed, starting AP mode");

        WiFi.mode(WIFI_AP);
        WiFi.softAP(AP_SSID, AP_PASS);

        Serial.printf("[WIFI] AP started: %s\n", AP_SSID);
        Serial.printf("[WIFI] IP: %s\n", WiFi.softAPIP().toString().c_str());
    }
}

// =============================================================================
// MAIN
// =============================================================================

void setup() {
    Serial.begin(115200);
    delay(1000);
    Serial.println("\n=== Squish Test Rig ===\n");

    // LED
    pinMode(PIN_LED, OUTPUT);
    digitalWrite(PIN_LED, LOW);

    // Initialize load cell
    if (!initLoadCell()) {
        Serial.println("[ERROR] Load cell init failed!");
    }

    // File system
    if (!LittleFS.begin(true)) {
        Serial.println("[FS] LittleFS mount failed!");
    } else {
        if (!LittleFS.exists("/logs")) {
            LittleFS.mkdir("/logs");
            Serial.println("[FS] Created /logs directory");
        }
    }

    // Load saved calibration
    prefs.begin("squish", true);
    loadCellCalibrationFactor = prefs.getFloat("cal_factor", 1.0f);
    loadCellZeroOffset = prefs.getFloat("cal_offset", 0.0f);
    prefs.end();
    Serial.printf("[LOAD] Calibration loaded: factor=%.4f, offset=%.0f\n",
                  loadCellCalibrationFactor, loadCellZeroOffset);

    // WiFi and web server
    setupWiFi();
    setupWebServer();

    Serial.println("\n[SETUP] Complete!\n");
    digitalWrite(PIN_LED, HIGH);
}

void loop() {
    // Process any tare/calibrate requests from web handlers
    processLoadCellRequests();

    // Update force reading (caches latest value)
    readForceN();

    // Log data during test
    if (currentState == TestState::RUNNING) {
        logDataPoint();

        // Check duration limit
        if (testConfig.targetDurationS > 0) {
            float elapsedS = (millis() - testStartTime) / 1000.0f;
            if (elapsedS >= testConfig.targetDurationS) {
                stopTest();
                saveTestToFile();
            }
        }
    }

    // LED heartbeat
    static unsigned long lastBlink = 0;
    if (millis() - lastBlink > (currentState == TestState::RUNNING ? 100 : 500)) {
        digitalWrite(PIN_LED, !digitalRead(PIN_LED));
        lastBlink = millis();
    }

    delay(10);
}
