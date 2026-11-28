#include <Arduino.h>
#include <stdint.h>
#include <stdlib.h>
#include <WiFi.h>
#include <LiquidCrystal_I2C.h>
#include <AccelStepper.h>
#include <Adafruit_MAX31865.h>
#include <Adafruit_MCP23X17.h>
#include <Adafruit_VL53L0X.h>
#include <HX711.h>
#include "STATE_MACHINE.h"
#include "FirebaseConfig.h"


// GLOBAL VARIABLES 

float currentWeight = 0.0;
float tareWeight = 0.0;
float soilWeight = 0.0;
float foodWeight = 0.0;
float soilLevel = 0.0;//NEAREST 10%
float foodLevel = 0.0;//NEAREST 10%
bool coverOpeningDetectedFlag = false;
bool processingBatch = false;
bool batchProcessingStarted = false;
bool isGateClosed = false;
bool isFoodAdded = false;
bool isSoilAdded = false;
bool isMixingDone = false;
bool isMixerAtSafePosition = false;
bool isSensorProbeLowered = false;
bool isMixtureDroppedToContainer = false;
bool isDataUploadedToDatabase = false;
float mixtureTemperature = 0;
int mixtureMoisture = 0;

int soilAddingAttempt = 0;
int foodAddingAttempt = 0;
const int maxFoodAddingAttempt = 10;
const int maxSoilAddingAttempt = 10;
bool failedToAddSoilError = false;
bool failedToAddFoodError = false;
bool isSoilMoistureOk = false;
bool isSoilTemperatureOk = false;
float soilMoistureLevel = 0.0;
float soilTemperature = 0.0;
int soilMoistureAttempt = 0;
int soilTemperatureAttempt = 0;
const int maxSoilMoistureAttempt = 3;
const int maxSoilTemperatureAttempt = 3;


// ACTIVITY LIST
const char *ActivityNames[] = {
    "Idle",
    "Adding Food Waste",
    "Adding Soil",
    "Mixing",
    "Getting Batch Data",
    "Dropping Mixture",
    "Uploading Data",
    "Finishing Batch"
};

// ACTIVITY DESCRIPTIONS
const char *ActivityDescriptions[] = {
    "System is ready",
    "Grinding food waste into the mixer",
    "Adding loam soil into the mixer",
    "Mixing the food waste and loam soil mixture",
    "Getting moisture and temperature of the mixture",
    "Dropping the mixture to compost container",
    "Writing data to database",
    "Finishing batch process"
};

// ACTIVITY COUNT
const int ACTIVITY_COUNT = sizeof(ActivityNames) / sizeof(ActivityNames[0]);

// COMPILE-TIME VALIDATION
static_assert(
    (sizeof(ActivityNames) / sizeof(ActivityNames[0])) ==
    (sizeof(ActivityDescriptions) / sizeof(ActivityDescriptions[0])),
    "BUILD ERROR: ActivityNames and ActivityDescriptions must have equal element counts!"
);

/**
 * @brief Gets the index of an activity by its name.
 * @param activity Activity name to search for.
 * @return Activity index, or -1 if not found.
 */
int getActivityIndex(const String &activity) {
    for (int i = 0; i < ACTIVITY_COUNT; i++) {
        if (activity == ActivityNames[i]) {
            return i;
        }
    }

    return -1;
}

/**
 * @brief Gets the activity name at a specified index.
 * @param index Activity index.
 * @return Activity name, or empty string if invalid.
 */
String getActivityName(int index) {
    if (index < 0 || index >= ACTIVITY_COUNT) {
        return "";
    }

    return ActivityNames[index];
}

/**
 * @brief Gets the activity description at a specified index.
 * @param index Activity index.
 * @return Activity description, or empty string if invalid.
 */
String getActivityDescription(int index) {
    if (index < 0 || index >= ACTIVITY_COUNT) {
        return "";
    }

    return ActivityDescriptions[index];
}

/**
 * @brief Gets all activity names as a comma-separated string.
 * @return Comma-separated activity names.
 */
String getActivityNameListString() {
    String activityList = "";

    for (int i = 0; i < ACTIVITY_COUNT; i++) {
        if (i > 0) activityList += ", ";
        activityList += ActivityNames[i];
    }

    Serial.printf("[MACHINE] ACTIVITY NAME LIST: %s\n", activityList.c_str());

    return activityList;
}

/**
 * @brief Gets all activity descriptions as a comma-separated string.
 * @return Comma-separated activity descriptions.
 */
String getActivityDescriptionListString() {
    String activityList = "";

    for (int i = 0; i < ACTIVITY_COUNT; i++) {
        if (i > 0) activityList += ", ";
        activityList += ActivityDescriptions[i];
    }

    Serial.printf("[MACHINE] ACTIVITY DESCRIPTION LIST: %s\n", activityList.c_str());

    return activityList;
}


// MCP23017 CONTROLLER

#define MCP23017_RELAY_ADDRESS 0x21

#define RELAY_SOIL_DISPENSER_POSITIVE 13 // GPB5
#define RELAY_SOIL_DISPENSER_NEGATIVE 5  // GPA5
// #define RELAY_BUZZER 9                   // GPB3 // DEV MODE
// #define RELAY_MEAT_GRINDER 10            // GPB4 // DEV MODE
#define RELAY_BUZZER 11               // GPB3 // REAL WIRING
#define RELAY_MEAT_GRINDER 12 // GPB4 // REAL WIRING

Adafruit_MCP23X17 mcpRelay;

void initMcp(Adafruit_MCP23X17 &mcp, uint8_t address, const char *name)
{
  if (!mcp.begin_I2C(address))
  {
    Serial.printf("[MCP23017] Failed to initialize MCP23017 for %s at address 0x%02X!\n", name, address);
  }
  else
  {
    Serial.printf("[MCP23017] Initialized MCP23017 for %s at address 0x%02X\n", name, address);
  }
}

void setupMcp23017()
{
  Serial.println("\n------------------------------------------------------------------------");
  initMcp(mcpRelay, MCP23017_RELAY_ADDRESS, "RELAY");
  
  mcpRelay.pinMode(RELAY_SOIL_DISPENSER_POSITIVE, OUTPUT);
  mcpRelay.pinMode(RELAY_SOIL_DISPENSER_NEGATIVE, OUTPUT);
  mcpRelay.pinMode(RELAY_BUZZER, OUTPUT);
  mcpRelay.pinMode(RELAY_MEAT_GRINDER, OUTPUT);
  
  mcpRelay.digitalWrite(RELAY_SOIL_DISPENSER_POSITIVE, HIGH);
  mcpRelay.digitalWrite(RELAY_SOIL_DISPENSER_NEGATIVE, HIGH);
  mcpRelay.digitalWrite(RELAY_BUZZER, HIGH);
  mcpRelay.digitalWrite(RELAY_MEAT_GRINDER, HIGH);
  Serial.println("------------------------------------------------------------------------\n");
}



void turnOnSoilDispenser(){
  mcpRelay.digitalWrite(RELAY_SOIL_DISPENSER_POSITIVE, LOW);
  mcpRelay.digitalWrite(RELAY_SOIL_DISPENSER_NEGATIVE, LOW);
}

void turnOffSoilDispenser(){
  mcpRelay.digitalWrite(RELAY_SOIL_DISPENSER_POSITIVE, HIGH);
  mcpRelay.digitalWrite(RELAY_SOIL_DISPENSER_NEGATIVE, HIGH);
}

void turnOnFoodGrinder(){
  mcpRelay.digitalWrite(RELAY_MEAT_GRINDER, LOW);
}

void turnOffFoodGrinder(){
  mcpRelay.digitalWrite(RELAY_MEAT_GRINDER, HIGH);
}

void turnOnBuzzer(){
  mcpRelay.digitalWrite(RELAY_BUZZER, LOW);
}

void turnOffBuzzer(){
  mcpRelay.digitalWrite(RELAY_BUZZER, HIGH);
}

void BuzzerController(){

}





/* ----------------- RANGE SENSOR CONTROLLER ------------------------- */

#define SOIL_TOF_XSHUT_PIN 15
#define FOOD_TOF_XSHUT_PIN 2

Adafruit_VL53L0X soilTof = Adafruit_VL53L0X();
Adafruit_VL53L0X foodTof = Adafruit_VL53L0X();

VL53L0X_RangingMeasurementData_t foodRange;
VL53L0X_RangingMeasurementData_t soilRange;

const float soilRangeMaxRangeMm = 140.0f; // Max range for soil sensor in mm (100% of the soil level)
const float soilRangeMinRangeMm = 240.0f; // Min range for soil sensor in mm (0% of the soil level)

const float foodRangeMaxRangeMm = 50.0f; // Max range for food sensor in mm (100% of the food level)
const float foodRangeToGrindRangeMm = 170.0f; // Food level should be higher than this range to grind the food. If the food level is lower than this range, the machine will not grind the food.
const float foodRangeMinRangeMm = 200.0f; // Min range for food sensor in mm (0% of the food level)

void setupTofSensors()
{
  pinMode(SOIL_TOF_XSHUT_PIN, OUTPUT);
  pinMode(FOOD_TOF_XSHUT_PIN, OUTPUT);

  digitalWrite(SOIL_TOF_XSHUT_PIN, LOW);
  digitalWrite(FOOD_TOF_XSHUT_PIN, LOW);
}

float getFoodRange()
{
  digitalWrite(FOOD_TOF_XSHUT_PIN, HIGH);
  digitalWrite(SOIL_TOF_XSHUT_PIN, LOW);
  float foodRangeMm = 0.0f;
  delay(1000);

  if (!foodTof.begin())
  {
    Serial.println("Failed to boot food ToF sensor");
    return -1.0f;
  }
  else
  {
    Serial.println("Food ToF sensor booted successfully");
    foodTof.rangingTest(&foodRange, false);
    foodRangeMm = static_cast<float>(foodRange.RangeMilliMeter);
    Serial.printf("Food ToF Range: %.2f mm\n", foodRangeMm);
    return foodRangeMm;
  }

}

float getSoilRange()
{
  float soilRangeMm = 0.0f;
  digitalWrite(SOIL_TOF_XSHUT_PIN, HIGH);
  digitalWrite(FOOD_TOF_XSHUT_PIN, LOW);
  delay(1000);
  if (!soilTof.begin())
  {
    Serial.println("Failed to boot soil ToF sensor");
    return -1.0f;
  }
  else
  {
    Serial.println("Soil ToF sensor booted successfully");
    soilTof.rangingTest(&soilRange, false);
    soilRangeMm = static_cast<float>(soilRange.RangeMilliMeter);
    Serial.printf("Soil ToF Range: %.2f mm\n", soilRangeMm);
    return soilRangeMm;
  }
}



float getSoilLevel()
{
    const float rangeMm = getSoilRange();

    if (rangeMm < 0.0f) return -1.0f;

    const float level =
        (soilRangeMinRangeMm - rangeMm) /
        (soilRangeMinRangeMm - soilRangeMaxRangeMm) * 100.0f;

    return roundf(constrain(level, 0.0f, 100.0f) / 10.0f) * 10.0f;
}

float getFoodLevel()
{
    const float rangeMm = getFoodRange();

    if (rangeMm < 0.0f) return -1.0f;

    const float level =
        (foodRangeMinRangeMm - rangeMm) /
        (foodRangeMinRangeMm - foodRangeMaxRangeMm) * 100.0f;

    return roundf(constrain(level, 0.0f, 100.0f) / 10.0f) * 10.0f;
}




/* ----------------- MOISTURE SENSOR CONTROLLER ------------------------- */

#define SOIL_MOISTURE_SENSOR_ANALOG_PIN 35

// Calibration data
#define UPPER_MOISTURE_RAW_VALUE 800
#define LOWER_MOISTURE_RAW_VALUE 1800

#define UPPER_MOISTURE_PERCENTAGE 60.0f
#define LOWER_MOISTURE_PERCENTAGE 20.0f

/**
 * @brief Initializes the soil moisture sensor.
 */
void setupSoilMoistureSensor() {
  pinMode(SOIL_MOISTURE_SENSOR_ANALOG_PIN, INPUT);
}

/**
 * @brief Reads the soil moisture sensor ADC value.
 * @return Raw ADC reading.
 */
int getSoilMoistureRawValue() {
    return analogRead(SOIL_MOISTURE_SENSOR_ANALOG_PIN);
}

/**
 * @brief Converts the raw ADC reading into a moisture percentage.
 * @details Uses linear interpolation based on the upper and lower
 *          calibration values.
 * @return Moisture percentage, constrained between 0 and 100%.
 */
float getSoilMoistureLevel() {
    const int rawValue = getSoilMoistureRawValue();

    const float moisturePercentage =
        LOWER_MOISTURE_PERCENTAGE +
        ((float)(LOWER_MOISTURE_RAW_VALUE - rawValue) /
         (LOWER_MOISTURE_RAW_VALUE - UPPER_MOISTURE_RAW_VALUE)) *
        (UPPER_MOISTURE_PERCENTAGE - LOWER_MOISTURE_PERCENTAGE);

    return constrain(moisturePercentage, 0.0f, 100.0f);
}



/* -----------------WEIGHING SCALE CONTROLLER------------------------- */
#define SCALE_DATA_PIN 16
#define SCALE_CLOCK_PIN 4
#define SCALE_CALIBRATION_OFFSET 452721
#define SCALE_CALIBRATION_FACTOR 43.109375
#define TO_CALIBRATE 0
#define MIN_WEIGHT_VALID_GRAMS -20.0f
#define MAX_WEIGHT_VALID_GRAMS 2000.0f

float targetFoodWeight = 100;
float targetSoilWeight = 900;


HX711 scale;



/**
 * @brief Reads and averages valid weight measurements.
 * @param validSample Number of valid readings required.
 * @param tolerance Maximum deviation from the first valid reading.
 * @return Average weight in grams, or 0 if no valid readings.
 */
float getWeight(int validSample = 10, float tolerance = 20.0f) 
{
    float referenceWeight = 0.0f;
    float totalWeight = 0.0f;
    float newWeight = 0.0;

    int validCount = 0;
    int attempts = 0;
    const int MAX_ATTEMPTS = validSample * 5;

    while (validCount < validSample && attempts < MAX_ATTEMPTS) {
        attempts++;

        newWeight = scale.get_units(5);
        delay(10);

        // Reject readings outside valid weight range
        if (newWeight < MIN_WEIGHT_VALID_GRAMS ||
            newWeight > MAX_WEIGHT_VALID_GRAMS) {
            continue;
        }

        // Establish reference using first valid reading
        if (validCount == 0) {
            referenceWeight = newWeight;
        }

        // Reject readings outside tolerance
        if (fabs(newWeight - referenceWeight) > tolerance) {
            continue;
        }

        totalWeight += newWeight;
        validCount++;
    }

    if (validCount == 0) {
        Serial.println("[WEIGHT] No valid readings.");
        return 0.0f;
    }

    float average = totalWeight / validCount;

    Serial.printf(
        "[WEIGHT] Average: %.2fg | Valid: %d/%d | Attempts: %d\n",
        average,
        validCount,
        validSample,
        attempts
    );

    return average;
}

void setTareWeight (){
  // tareWeight = getWeight();
  tareWeight = 0;
  Serial.printf("[SCALE] TARE WEIGHT SET TO %.2f\n", tareWeight);
}


void setupScale() {
  scale.begin(SCALE_DATA_PIN, SCALE_CLOCK_PIN);
  scale.set_offset(SCALE_CALIBRATION_OFFSET);
  scale.set_scale(SCALE_CALIBRATION_FACTOR);
  
  // scale.tare();
  setTareWeight();
}



void calibrateScale()
{
  if (!TO_CALIBRATE)
  {
    return;
  }

  Serial.println("\n\nCALIBRATION");
  Serial.println("===========");
  Serial.println("remove all weight from the loadcell");
  while (Serial.available())
  {
    Serial.read();
  }
  Serial.println("and press enter\n");

  while (Serial.available() == 0)
  {
  }

  Serial.println("Determine zero weight offset");
  scale.tare(20);
  int32_t offset = scale.get_offset();

  Serial.print("OFFSET: ");
  Serial.println(offset);
  Serial.println();

  Serial.println("place a weight on the loadcell");
  while (Serial.available())
  {
    Serial.read();
  }
  Serial.println("enter the weight in (whole) grams and press enter");

  uint32_t weight = 0;
  while (Serial.peek() != '\n')
  {
    if (Serial.available())
    {
      char ch = Serial.read();
      if (isdigit(ch))
      {
        weight *= 10;
        weight += static_cast<uint32_t>(ch - '0');
      }
    }
  }

  Serial.print("WEIGHT: ");
  Serial.println(weight);
  scale.calibrate_scale(weight, 20);
  float scaleFactor = scale.get_scale();

  Serial.printf("#define SCALE_CALIBRATION_OFFSET %ld\n", static_cast<long>(offset));
  Serial.printf("#define SCALE_CALIBRATION_FACTOR %.6f\n", scaleFactor);
  Serial.println();
}



float getFoodWeight() {
  currentWeight = getWeight();
  foodWeight = currentWeight - tareWeight;
  return foodWeight;
}

float getSoilWeight() {
  currentWeight = getWeight();
  soilWeight = currentWeight - tareWeight - foodWeight;
  return soilWeight;
}

bool isFoodWeightEnough(){
  float currentFoodWeight = getFoodWeight();

  if(currentFoodWeight >= targetFoodWeight){
    foodWeight = currentFoodWeight;
    return true;
  }
  return false;
}

bool isSoilWeightEnough(){
  float currentSoilWeight = getSoilWeight();
  if (currentSoilWeight >= targetSoilWeight){
    soilWeight = currentSoilWeight;
    return true;
  }
  return false;
}


/* -----------------WIFI CONTROLLER------------------------- */
#define WIFI_SSID     "TP-Link_DADB"
#define WIFI_PASSWORD "24446666678"

// #define WIFI_SSID     "yourWifiSsid"
// #define WIFI_PASSWORD "yourWifiPassword"

/* ----------------- WIFI SETTINGS ---------------------- */
#define WIFI_CONNECTION_TIMEOUT 60000UL
#define WIFI_RECONNECT_INTERVAL 60000UL
#define WIFI_CHECK_INTERVAL     1000UL

bool isConnectedToWifi = false;

/**
 * @brief Initializes Wi-Fi and attempts initial connection.
 * @details Blocks for a maximum of 60 seconds.
 */
void setupWifi() {
  Serial.println("\n------------------------------------------------------------------------");
    isConnectedToWifi = false;

    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    unsigned long startTime = millis();

    Serial.printf("[WIFI] Connecting to %s...", WIFI_SSID);

    while (WiFi.status() != WL_CONNECTED) 
    {
        if (millis() - startTime >= WIFI_CONNECTION_TIMEOUT) 
        {
            Serial.println("\n[WIFI] Connection timeout (60 seconds).");
            return;
        }
        Serial.print(".");
        delay(1000);
    }

    isConnectedToWifi = true;

    Serial.printf(
        "\n[WIFI] Connected to %s | IP: %s\n",
        WIFI_SSID,
        WiFi.localIP().toString().c_str()
    );

  Serial.println("------------------------------------------------------------------------\n");
}

/**
 * @brief Monitors Wi-Fi and handles automatic reconnection.
 * @details Non-blocking. Call continuously inside loop().
 */
void loopWifi() {
    static unsigned long lastCheck = 0;
    static unsigned long lastReconnect = 0;

    unsigned long currentTime = millis();

    // Check interval
    if (currentTime - lastCheck < WIFI_CHECK_INTERVAL) return;
    lastCheck = currentTime;

    // Check connection status
    bool wifiStatus = (WiFi.status() == WL_CONNECTED);

    // Connected
    if (wifiStatus) {
        if (!isConnectedToWifi) {
            isConnectedToWifi = true;

            Serial.printf(
                "\n[WIFI] Connected to %s | IP: %s\n",
                WIFI_SSID,
                WiFi.localIP().toString().c_str()
            );
        }

        return;
    }

    // Disconnected
    if (isConnectedToWifi) {
        isConnectedToWifi = false;
        Serial.println("\n[WIFI] Connection lost.");
    }

    // Reconnection interval
    if (currentTime - lastReconnect < WIFI_RECONNECT_INTERVAL) return;
    lastReconnect = currentTime;

    Serial.printf("[WIFI] Reconnecting to %s...\n", WIFI_SSID);

    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}


// FIREBASE CONTROLLER

#define ENABLE_USER_AUTH
#define ENABLE_DATABASE
#include <FirebaseClient.h>
#include "ExampleFunctions.h" // Provides SSL_CLIENT and set_ssl_client_insecure_and_buffer()
#include "FirebaseConfig.h"

SSL_CLIENT sslClient;
using AsyncClient = AsyncClientClass;
AsyncClient firebaseAsyncClient(sslClient);
UserAuth firebaseUserAuth(FIREBASE_WEB_API_KEY, FIREBASE_USER_EMAIL, FIREBASE_USER_PASSWORD, 3000);
FirebaseApp firebaseApp;
RealtimeDatabase firebaseDatabase;

unsigned long getEpochSeconds(unsigned long timeoutMs = 10000);

bool firebaseAuthFailed = false;
bool isConnectedToFirebase = false;
String lastDatabaseWritePath = "/LastDatabaseWrite";


// Prints auth events and flags the first error so setupFirebase() can stop retrying.
void firebaseAuthCallback(AsyncResult &aResult)
{
  auth_debug_print(aResult);
  if (aResult.isError())
  {
    firebaseAuthFailed = true;
  }
}

/**
 * @brief Initializes Firebase authentication and waits for readiness.
 * @param timeoutMs Maximum authentication wait time.
 */
void setupFirebase(unsigned long timeoutMs = 30000)
{

  Serial.println("\n------------------------------------------------------------------------");

    isConnectedToFirebase = false;
    firebaseAuthFailed = false;

    // Check Wi-Fi connection
    if (!isConnectedToWifi) {
        Serial.println("[FIREBASE] WiFi not connected. Skipping Firebase setup.\n");
        return;
    }

    Serial.println("[FIREBASE] WiFi connected. Starting Firebase setup.\n");

    // Synchronize system time
    if (getEpochSeconds(20000) == 0) {
        Serial.println("[FIREBASE] NTP time sync failed. Skipping Firebase setup.");
        return;
    }

    // Initialize Firebase
    set_ssl_client_insecure_and_buffer(sslClient);

    initializeApp(
        firebaseAsyncClient,
        firebaseApp,
        getAuth(firebaseUserAuth),
        firebaseAuthCallback,
        "[FIREBASE]"
    );

    firebaseApp.getApp<RealtimeDatabase>(firebaseDatabase);
    firebaseDatabase.url(FIREBASE_DATABASE_URL);

    Serial.println("[FIREBASE] Authenticating...");

    unsigned long start = millis();

    while ( !firebaseApp.ready() && !firebaseAuthFailed && millis() - start < timeoutMs) 
    {
      firebaseApp.loop();
      delay(10);
    }

    // Verify Firebase readiness
    if (!firebaseApp.ready()) {
      Serial.println(
          firebaseAuthFailed
              ? "[FIREBASE] Authentication failed."
              : "[FIREBASE] Authentication timeout."
      );

      isConnectedToFirebase = false;
      return;
    }

    isConnectedToFirebase = true;

    Serial.printf("\n[FIREBASE] Connected to Realtime Database as %s.\n",
        FIREBASE_USER_EMAIL
    );

  Serial.println("------------------------------------------------------------------------\n");

}


unsigned long getEpochSeconds(unsigned long timeoutMs)
{
  configTime(0, 0, "pool.ntp.org", "time.nist.gov");

  unsigned long start = millis();
  time_t now = time(nullptr);
  while (now < 1700000000L && millis() - start < timeoutMs)
  {
    delay(200);
    now = time(nullptr);
  }

  return now < 1700000000L ? 0 : static_cast<unsigned long>(now);
}


/**
 * @brief Gets the current Unix epoch timestamp in milliseconds.
 * @param timeoutMs Maximum time to wait for NTP synchronization.
 * @return Unix epoch milliseconds, or 0 if synchronization fails.
 */
unsigned long long getEpochMilliseconds(unsigned long timeoutMs)
{
    configTime(0, 0, "pool.ntp.org", "time.nist.gov");

    unsigned long start = millis();
    struct timeval tv;

    while (
        gettimeofday(&tv, nullptr) != 0 ||
        tv.tv_sec < 1700000000L
    ) {
        if (millis() - start >= timeoutMs) {
            return 0;
        }

        delay(200);
    }

    return (static_cast<unsigned long long>(tv.tv_sec) * 1000ULL)
         + (tv.tv_usec / 1000ULL);
}


// Record validation limits
#define RECORD_TIMESTAMP_START_EPOCH_MS 1700000000000ULL
#define RECORD_TIMESTAMP_END_EPOCH_MS 4102444800000ULL
#define RECORD_TEMPERATURE_MIN -50.0f
#define RECORD_TEMPERATURE_MAX 150.0f
#define RECORD_MOISTURE_MIN 0.0f
#define RECORD_MOISTURE_MAX 100.0f

#define FIREBASE_WRITE_MAX_ATTEMPTS 3

// Values stored in the batch record (record format: "EC-001,<epoch>,<temperature>,<moisture>")
float recordTemperature = 0.0f;
float recordMoisture = 0.0f;



bool firebaseWriteString(const String &path, const String &value)
{
  for (uint8_t attempt = 1; attempt <= FIREBASE_WRITE_MAX_ATTEMPTS; ++attempt)
  {
    if (firebaseDatabase.set<String>(firebaseAsyncClient, path, value))
    {
      return true;
    }
    Serial.printf("[FIREBASE] Write attempt %u/%u failed.\n", attempt, FIREBASE_WRITE_MAX_ATTEMPTS);
  }
  return false;
}

bool writeActivityNameListToFirebase() 
{
    String activityNameList = getActivityNameListString();

    if (firebaseWriteString("/ActivityNameList", activityNameList)) 
    {
        Serial.printf("[FIREBASE] ACTIVITY NAME LIST UPDATED: %s\n", activityNameList.c_str());
        return true;
    }

    Serial.println("[FIREBASE] FAILED TO UPDATE ACTIVITY NAME LIST.");
    return false;
}

bool writeActivityDescriptionListToFirebase() 
{
    String activityDescriptionList = getActivityDescriptionListString();
    if (firebaseWriteString("/ActivityDescriptionList", activityDescriptionList)) 
    {
        Serial.printf("[FIREBASE] ACTIVITY DESCRIPTION LIST UPDATED: %s\n", activityDescriptionList.c_str());
        return true;
    }

    Serial.println("[FIREBASE] FAILED TO UPDATE ACTIVITY DESCRIPTION LIST.");
    return false;
}

bool firebaseWriteUInt64(const String &path, uint64_t value)
{
  for (uint8_t attempt = 1; attempt <= FIREBASE_WRITE_MAX_ATTEMPTS; ++attempt)
  {
    if (firebaseDatabase.set<uint64_t>(firebaseAsyncClient, path, value))
    {
      return true;
    }
    Serial.printf("[FIREBASE] Numeric write attempt %u/%u failed.\n", attempt, FIREBASE_WRITE_MAX_ATTEMPTS);
  }
  return false;
}

bool firebaseWriteInt(const String &path, uint64_t value)
{
  for (uint8_t attempt = 1; attempt <= FIREBASE_WRITE_MAX_ATTEMPTS; ++attempt)
  {
    if (firebaseDatabase.set<int>(firebaseAsyncClient, path, value))
    {
      return true;
    }
    Serial.printf("[FIREBASE] Numeric write attempt %u/%u failed.\n", attempt, FIREBASE_WRITE_MAX_ATTEMPTS);
  }
  return false;
}


bool parseUnixTimestampMilliseconds(const String &timestampText, uint64_t &timestampMilliseconds)
{
  const size_t digitCount = timestampText.length();
  if (digitCount != 10 && digitCount != 13)
    return false;

  String normalizedTimestamp = timestampText;
  for (size_t i = 0; i < digitCount; ++i)
  {
    if (timestampText[i] < '0' || timestampText[i] > '9')
      return false;
  }

  if (digitCount == 10)
    normalizedTimestamp += "000";

  timestampMilliseconds = strtoull(normalizedTimestamp.c_str(), nullptr, 10);
  return true;
}

String makeBatchPath(const String &batchNumber)
{
  return "/records/" + batchNumber;
}

String nextBatchCode(const String &latestBatch)
{
  if (latestBatch == "EC-000" || latestBatch.length() == 0 || !latestBatch.startsWith("EC-") || latestBatch.length() <= 3)
    return "EC-001";

  int batchNumber = latestBatch.substring(3).toInt();
  if (batchNumber <= 0)
    return "EC-001";

  char padded[8];
  snprintf(padded, sizeof(padded), "EC-%03d", batchNumber + 1);
  return String(padded);
}

bool isValidBatchRecord(const String &batchKey, const String &recordValue)
{
  if (recordValue.length() == 0 || recordValue == "null" || recordValue == "{}" || recordValue == "[]")
    return false;

  int firstComma = recordValue.indexOf(',');
  int secondComma = firstComma >= 0 ? recordValue.indexOf(',', firstComma + 1) : -1;
  int thirdComma = secondComma >= 0 ? recordValue.indexOf(',', secondComma + 1) : -1;

  if (firstComma <= 0 || secondComma <= firstComma || thirdComma <= secondComma || recordValue.indexOf(',', thirdComma + 1) >= 0)
    return false;

  String storedBatch = recordValue.substring(0, firstComma);
  String timestampText = recordValue.substring(firstComma + 1, secondComma);
  String temperatureText = recordValue.substring(secondComma + 1, thirdComma);
  String moistureText = recordValue.substring(thirdComma + 1);

  if (storedBatch != batchKey)
    return false;

  uint64_t timestampMilliseconds = 0;
  if (!parseUnixTimestampMilliseconds(timestampText, timestampMilliseconds) ||
      timestampMilliseconds < RECORD_TIMESTAMP_START_EPOCH_MS ||
      timestampMilliseconds > RECORD_TIMESTAMP_END_EPOCH_MS)
    return false;

  float temperature = temperatureText.toFloat();
  float moisture = moistureText.toFloat();

  if (temperature < RECORD_TEMPERATURE_MIN || temperature > RECORD_TEMPERATURE_MAX)
    return false;

  if (moisture < RECORD_MOISTURE_MIN || moisture > RECORD_MOISTURE_MAX)
    return false;

  return true;
}

String getLatestBatchNodeName()
{
  String recordsJson = firebaseDatabase.get<String>(firebaseAsyncClient, "/records");

  if (recordsJson.length() == 0 || recordsJson == "null" || recordsJson == "{}" || recordsJson == "[]")
  {
    Serial.println("[FIREBASE] /records empty => EC-000");
    return "EC-000";
  }

  String latestBatch = "EC-000";
  int latestNumber = 0;

  int index = 0;
  while (index < recordsJson.length())
  {
    int quoteStart = recordsJson.indexOf('"', index);
    if (quoteStart < 0)
      break;

    int quoteEnd = recordsJson.indexOf('"', quoteStart + 1);
    if (quoteEnd < 0)
      break;

    String token = recordsJson.substring(quoteStart + 1, quoteEnd);

    int nextCharIndex = quoteEnd + 1;
    while (nextCharIndex < recordsJson.length() && isSpace(recordsJson[nextCharIndex]))
      ++nextCharIndex;

    bool isKey = nextCharIndex < recordsJson.length() && recordsJson[nextCharIndex] == ':';

    if (isKey && token.startsWith("EC-") && token.length() > 3)
    {
      String numericPart = token.substring(3);
      if (numericPart.length() > 0 && numericPart.indexOf(" ") < 0)
      {
        int batchNumber = numericPart.toInt();
        String batchValue = firebaseDatabase.get<String>(firebaseAsyncClient, "/records/" + token);

        if (isValidBatchRecord(token, batchValue))
        {
          if (batchNumber > latestNumber)
          {
            latestNumber = batchNumber;
            latestBatch = token;
          }
        }
        else
        {
          Serial.print("[FIREBASE] Skip invalid record: ");
          Serial.println(token);
        }
      }
    }

    index = quoteEnd + 1;
  }

  Serial.print("[FIREBASE] Latest valid batch: ");
  Serial.println(latestBatch);
  return latestBatch;
}

String makeRecordCsv(const String &batchCode, unsigned long timestamp, float temperature, float moisture)
{
  return batchCode + "," + String(timestamp) + "," + String(temperature, 1) + "," + String(moisture, 1);
}

String formatEpoch(unsigned long epochSeconds, const char *format)
{
  time_t t = (time_t)epochSeconds;
  struct tm timeinfo;
  localtime_r(&t, &timeinfo);

  char buffer[32];
  strftime(buffer, sizeof(buffer), format, &timeinfo);
  return String(buffer);
}

void prettyPrintRecord(const String &dataCsv)
{
  int firstComma = dataCsv.indexOf(',');
  int secondComma = firstComma >= 0 ? dataCsv.indexOf(',', firstComma + 1) : -1;
  int thirdComma = secondComma >= 0 ? dataCsv.indexOf(',', secondComma + 1) : -1;

  if (firstComma < 0 || secondComma < 0 || thirdComma < 0)
  {
    Serial.print("CSV record: ");
    Serial.println(dataCsv);
    return;
  }

  uint64_t epochMilliseconds = 0;
  if (!parseUnixTimestampMilliseconds(dataCsv.substring(firstComma + 1, secondComma), epochMilliseconds))
  {
    Serial.print("CSV record: ");
    Serial.println(dataCsv);
    return;
  }
  unsigned long epochSeconds = static_cast<unsigned long>(epochMilliseconds / 1000ULL);

  Serial.println("_________________________");
  Serial.println("Data");
  Serial.print("Batch Number: ");
  Serial.println(dataCsv.substring(0, firstComma));
  Serial.print("Date: ");
  Serial.println(formatEpoch(epochSeconds, "%Y-%m-%d"));
  Serial.print("Time: ");
  Serial.println(formatEpoch(epochSeconds, "%H:%M:%S"));
  Serial.print("Temperature: ");
  Serial.print(dataCsv.substring(secondComma + 1, thirdComma).toFloat(), 1);
  Serial.println(" C");
  Serial.print("Moisture: ");
  Serial.print(dataCsv.substring(thirdComma + 1).toFloat(), 1);
  Serial.println(" %");
  Serial.println("_________________________");
}

// Writes a new batch record (next EC-xxx) using the global recordTemperature and recordMoisture values,
// then reads it back to verify.
bool writeBatchRecord()
{
  if (!isConnectedToWifi){
    Serial.println("[WIFI] Machine not connected to WiFi network. Skipping batch record write for now.");
    return false;
  }

  if (!firebaseApp.ready())
  {
    Serial.println("[FIREBASE] Not ready. Batch record write skipped.");
    return false;
  }

  String batchCode = nextBatchCode(getLatestBatchNodeName());
  String recordPath = makeBatchPath(batchCode);
  String csvRecord = makeRecordCsv(batchCode, getEpochSeconds(), mixtureTemperature, mixtureMoisture);
  
  Serial.print("[FIREBASE] Writing ");
  Serial.print(recordPath);
  Serial.print(" = ");
  Serial.println(csvRecord);
  
  if (!firebaseWriteString(recordPath, csvRecord))
  {
    Serial.println("[FIREBASE] Batch record write FAILED.");
    return false;
  }
  
  // const uint64_t updateEpochMillisecond = getEpochMilliseconds(1000);
  // if (!firebaseWriteUInt64(lastDatabaseWritePath, updateEpochMillisecond))
  // {
  //   Serial.println("[FIREBASE] LAST DATABASE WRITE UPDATE FAILED");
  //   return false;
  // } 

  Serial.println("[FIREBASE] Batch record write OK.");
  prettyPrintRecord(firebaseDatabase.get<String>(firebaseAsyncClient, recordPath));
  return true;
}

/**
 * @brief Updates Firebase heartbeat every minute.
 * @details Non-blocking. Call continuously inside loop().
 */
void firebaseHeartbeat() {
    static unsigned long lastHeartbeat = 0;
    const unsigned long HEARTBEAT_INTERVAL = 60000UL;

    if (!isConnectedToFirebase) return;
    if (millis() - lastHeartbeat < HEARTBEAT_INTERVAL) return;

    lastHeartbeat = millis();

    const uint64_t updateEpochMillisecond = getEpochMilliseconds(1000);

    if (updateEpochMillisecond == 0) {
        Serial.println("[FIREBASE] HEARTBEAT FAILED: INVALID EPOCH TIMESTAMP");
        return;
    }

    if (!firebaseWriteUInt64(lastDatabaseWritePath, updateEpochMillisecond)) {
        Serial.println("[FIREBASE] LAST DATABASE WRITE UPDATE FAILED");
        return;
    }

    Serial.printf("[FIREBASE] HEARTBEAT UPDATED | EPOCH: %llu\n", updateEpochMillisecond);
}

bool updateFoodLevelToFirebase()
{
  if (firebaseWriteInt("/food_level", foodLevel)){
    Serial.println("UPDATE FOOD LEVEL SUCCESSFUL");
    return true;
  }
  return false;
}

bool updateSoilLevelToFirebase()
{
  if (firebaseWriteInt("/soil_level", soilLevel)){
    Serial.println("UPDATE SOIL LEVEL SUCCESSFUL");
    return true;
  }
  return false;
}

bool updateActivityToFirebase(String activityName) {
    int activityIndex = getActivityIndex(activityName);
    if (activityIndex == -1) 
    {
        Serial.printf("[ERROR] CURRENT ACTIVITY: %s | INDEX: UNKNOWN\n", activityName.c_str());
        return false;
    }

    Serial.printf("[FIREBASE] CURRENT ACTIVITY: %s | INDEX: %d\n", activityName.c_str(), activityIndex);

    if (firebaseWriteInt("/Activity", activityIndex)) 
    {
        Serial.println("[FIREBASE] CURRENT ACTIVITY UPDATED SUCCESSFULLY.");
        return true;
    }

    Serial.println("[FIREBASE] FAILED TO UPDATE CURRENT ACTIVITY.");
    return false;
}


//THERMOMETER CONTROLLER
#define THERMOMETER_CS_PIN 5
#define RREF 430.0     // Reference resistor value in ohms
#define RNOMINAL 100.0 // Nominal resistance of PT100 at 0°C in ohms

Adafruit_MAX31865 thermometer = Adafruit_MAX31865(THERMOMETER_CS_PIN);

void setupThermometer(){
  thermometer.begin(MAX31865_3WIRE);
}

float getTemperature()
{
    // Read raw RTD measurement
    uint16_t rtd = thermometer.readRTD();

    // Calculate resistance
    float ratio = static_cast<float>(rtd) / 32768.0f;
    float resistance = RREF * ratio;

    // Check sensor faults
    uint8_t fault = thermometer.readFault();

    if (fault)
    {
        Serial.printf("[PT100] FAULT: 0x%02X\n", fault);

        if (fault & MAX31865_FAULT_HIGHTHRESH)
            Serial.println("[PT100] RTD High Threshold");

        if (fault & MAX31865_FAULT_LOWTHRESH)
            Serial.println("[PT100] RTD Low Threshold");

        if (fault & MAX31865_FAULT_REFINLOW)
            Serial.println("[PT100] REFIN- > 0.85 x Bias");

        if (fault & MAX31865_FAULT_REFINHIGH)
            Serial.println("[PT100] REFIN- < 0.85 x Bias - FORCE- open");

        if (fault & MAX31865_FAULT_RTDINLOW)
            Serial.println("[PT100] RTDIN- < 0.85 x Bias - FORCE- open");

        if (fault & MAX31865_FAULT_OVUV)
            Serial.println("[PT100] Under/Over voltage");

        thermometer.clearFault();

        return NAN;
    }

    // Calculate temperature
    float temperature = thermometer.temperature(RNOMINAL, RREF);

    // Print diagnostics
    // Serial.printf(
    //     "[PT100] RTD: %u | RATIO: %.5f | RESISTANCE: %.2f | TEMPERATURE: %.2f C\n",
    //     static_cast<unsigned int>(rtd),
    //     ratio,
    //     resistance,
    //     temperature
    // );

    return temperature;
}

void thermometerController()
{
  // static unsigned long lastReadTime = 0;
  // unsigned long currentTime = millis();

  // if (currentTime - lastReadTime >= 1000)
  // {
  //   lastReadTime = currentTime;
  
  //   float temperature = getTemperature();
  //   Serial.printf("Current Temperature: %.2f °C\n", temperature);
  // }
}  




//MACHINE FEEDBACK CONTROLLER

#define MIXER_STEPPER_HOME_PIN 13 // NOT YET WORKING
#define GATE_STEPPER_HOME_PIN 25
#define SENSOR_STEPPER_HOME_PIN 34
#define SOIL_COVER_LIMIT_SWITCH_PIN 36 // VP
#define FOOD_COVER_LIMIT_SWITCH_PIN 39 // VN


volatile bool foodCoverOpenedFlag = false;
volatile bool foodCoverOpenedAndClosedFlag = false;

volatile bool soilCoverOpenedFlag = false;
volatile bool soilCoverOpenedAndClosedFlag = false;


void IRAM_ATTR foodCoverISR() {
    if (digitalRead(FOOD_COVER_LIMIT_SWITCH_PIN) == LOW) {
      foodCoverOpenedAndClosedFlag = false;
      foodCoverOpenedFlag = true;
    } else {
      if(foodCoverOpenedFlag){
        foodCoverOpenedFlag = false;
        foodCoverOpenedAndClosedFlag = true;
      }
    }
}

void IRAM_ATTR soilCoverISR() {
    if (digitalRead(SOIL_COVER_LIMIT_SWITCH_PIN) == LOW) {
        soilCoverOpenedAndClosedFlag = false;
        soilCoverOpenedFlag = true;
    } else {
        if (soilCoverOpenedFlag){
          soilCoverOpenedFlag = false;
          soilCoverOpenedAndClosedFlag = true;
        }
    }
}


void setupMachineFeedback() {
    pinMode(FOOD_COVER_LIMIT_SWITCH_PIN, INPUT);
    pinMode(SOIL_COVER_LIMIT_SWITCH_PIN, INPUT);
    pinMode(GATE_STEPPER_HOME_PIN, INPUT);
    pinMode(SENSOR_STEPPER_HOME_PIN, INPUT);

    pinMode(MIXER_STEPPER_HOME_PIN, INPUT);

    // Initialize cover interrupts
    attachInterrupt(
        digitalPinToInterrupt(FOOD_COVER_LIMIT_SWITCH_PIN),
        foodCoverISR,
        CHANGE
    );

    attachInterrupt(
        digitalPinToInterrupt(SOIL_COVER_LIMIT_SWITCH_PIN),
        soilCoverISR,
        CHANGE
    );

    Serial.println("Machine feedback setup complete.");
}

bool isFoodCoverClose() {
    return digitalRead(FOOD_COVER_LIMIT_SWITCH_PIN) == HIGH;
}

bool isSoilCoverClose() {
    return digitalRead(SOIL_COVER_LIMIT_SWITCH_PIN) == HIGH;
}

bool isGateStepperAtHome() {
    return digitalRead(GATE_STEPPER_HOME_PIN) == HIGH;
}

bool isMixerStepperAtHome() {
    return digitalRead(MIXER_STEPPER_HOME_PIN) == HIGH;
}

bool isSensorStepperAtHome() {
    return digitalRead(SENSOR_STEPPER_HOME_PIN) == HIGH;
}


//STEPPER MOTOR CONTROLLER
#define SENSOR_STEPPER_PULSE_PIN 32
#define SENSOR_STEPPER_DIR_PIN 33
#define MIXER_STEPPER_PULSE_PIN 26
#define MIXER_STEPPER_DIR_PIN 27
#define GATE_STEPPER_PULSE_PIN 12
#define GATE_STEPPER_DIR_PIN 14

#define SENSOR_STEPPER_MAX_SPEED 500
#define SENSOR_STEPPER_ACCELERATION 100
#define GATE_STEPPER_MAX_SPEED 1000
#define GATE_STEPPER_ACCELERATION 500
#define MIXER_STEPPER_MAX_SPEED 50 // DITO BABAGUHIN BILIS NG MIXER
#define MIXER_STEPPER_ACCELERATION 10

#define MIXER_STEPPER_MIXING_SPEED 5
#define MIXER_STEPPER_MIXING_ACCELERATION 5
#define MIXER_STEPPER_DROPPING_SPEED 5
#define MIXER_STEPPER_DROPPING_ACCELERATION 5

#define MIXER_STEPPER_HOMING_SPEED 5
#define MIXER_STEPPER_HOMING_ACCELERATION 1

#define SENSOR_STEPPER_MAX_STEPS 24000
#define GATE_STEPPER_MAX_STEPS 8000
#define MIXER_STEPPER_MAX_STEPS 8000
#define MIXER_STEPPER_MIXING_STEPS 100    // DITO MABABAGO GAANO KATAGAL MAGMIX YUNG MIXER
#define MIXER_STEPPER_DROPPING_STEPS 100  // DITO MABABAGO GAANO KATAGAL IIKOT YUNG MIXER PARA MAG DROP NG LAMAN

// #define MIXER_STEPPER_MIXING_STEPS 5000    // DITO MABABAGO GAANO KATAGAL MAGMIX YUNG MIXER
// #define MIXER_STEPPER_DROPPING_STEPS 5000  // DITO MABABAGO GAANO KATAGAL IIKOT YUNG MIXER PARA MAG DROP NG LAMAN

AccelStepper sensorStepper(AccelStepper::DRIVER, SENSOR_STEPPER_PULSE_PIN, SENSOR_STEPPER_DIR_PIN);
AccelStepper mixerStepper(AccelStepper::DRIVER, MIXER_STEPPER_PULSE_PIN, MIXER_STEPPER_DIR_PIN);
AccelStepper gateStepper(AccelStepper::DRIVER, GATE_STEPPER_PULSE_PIN, GATE_STEPPER_DIR_PIN);


void setupStepperMotors() {
  sensorStepper.setMaxSpeed(SENSOR_STEPPER_MAX_SPEED);
  sensorStepper.setAcceleration(SENSOR_STEPPER_ACCELERATION);
  sensorStepper.setCurrentPosition(0);

  mixerStepper.setMaxSpeed(MIXER_STEPPER_HOMING_SPEED);
  mixerStepper.setAcceleration(MIXER_STEPPER_ACCELERATION);
  mixerStepper.setCurrentPosition(0);

  gateStepper.setMaxSpeed(GATE_STEPPER_MAX_SPEED);
  gateStepper.setAcceleration(GATE_STEPPER_ACCELERATION);
  gateStepper.setCurrentPosition(0);

  Serial.println("Steppers setup complete.");
}  
/**
 * @brief Moves a stepper motor toward its home position.
 * @param stepper Reference to the AccelStepper instance.
 * @param name Stepper motor name for serial monitoring.
 * @param isHomeFunc Function that returns true when the home position is reached.
 * @param stepperMaxSteps Maximum steps allowed during homing.
 */
void homeStepper(AccelStepper& stepper, const char* name, bool (*isHomeFunc)(), long stepperMaxSteps) {

    Serial.printf("[STEPPER] HOMING: %s\n", name);

    // Check if the home position has already been reached.
    if (isHomeFunc()) {
        Serial.printf("[STEPPER] %s ALREADY AT HOME\n", name);
        stepper.setCurrentPosition(0);
        return;
    }

    // Set the homing target.
    stepper.moveTo(-stepperMaxSteps);
    // Serial.printf("[STEPPER] HOMING: %s MOVING BACKWARD STEPS: %ld\n", name, stepperMaxSteps);

    // Move until the home switch is triggered or maximum steps are reached.
    while (stepper.distanceToGo() != 0) {
        if (isHomeFunc()) {
            delay(20);
            if (isHomeFunc()) {
                break;   // still HIGH after 50ms → treat as home
            }
        }
        stepper.run();
    }

    // Stop the motor and reset its position if home is reached.
    stepper.stop();

    if (isHomeFunc()) {
        stepper.setCurrentPosition(0);
        Serial.printf("[STEPPER] %s HOMING SUCCESSFUL\n", name);
    } else {
        Serial.printf("[STEPPER] %s HOMING FAILED: MAXIMUM STEPS REACHED\n", name);
    }

    delay(1000);
}

/**
 * @brief Controls the homing sequence of all stepper motors.
 */
void homeSteppers() {
  Serial.println("\n------------------------------------------------------------------------");
  Serial.println("[STEPPER] HOMING ALL STEPPER MOTORS");
  
  homeStepper(sensorStepper, "SENSOR", isSensorStepperAtHome, SENSOR_STEPPER_MAX_STEPS);
  homeStepper(mixerStepper, "MIXER", isMixerStepperAtHome, MIXER_STEPPER_MAX_STEPS);
  homeStepper(gateStepper, "GATE", isGateStepperAtHome, GATE_STEPPER_MAX_STEPS * 2);

  Serial.println("[STEPPER] HOMING SEQUENCE COMPLETED");
  Serial.println("------------------------------------------------------------------------\n");
}

void closeGate(){
  Serial.println("CLOSING GATE INITIALIZED");
  homeStepper(gateStepper, "GATE", isGateStepperAtHome, GATE_STEPPER_MAX_STEPS);

  gateStepper.moveTo(GATE_STEPPER_MAX_STEPS);
  Serial.println("[MIXER] CLOSING GATE");

  while (gateStepper.distanceToGo() != 0){
    gateStepper.run();
  }
    gateStepper.stop();
    Serial.println("GATE CLOSED");
    isGateClosed = true;
}

void openGate() {
  Serial.println("[STEPPER] OPENING GATE FOR DROPPING MIXTURE");
    for (uint8_t attempt = 1; attempt <= 3 && !isGateStepperAtHome(); attempt++) {
        Serial.printf("[GATE] HOMING ATTEMPT: %u/3\n", attempt);
        homeStepper(gateStepper, "GATE", isGateStepperAtHome, GATE_STEPPER_MAX_STEPS);
    }
}

void mixFoodAndSoil(int rotation = 2) {
    Serial.println("[MIXER] MIXING FOOD AND SOIL MIXTURE");

    mixerStepper.setMaxSpeed(MIXER_STEPPER_MIXING_SPEED);
    mixerStepper.setAcceleration(MIXER_STEPPER_MIXING_ACCELERATION);
    mixerStepper.setCurrentPosition(0);

    // for (int i = 0; i < rotation; i++) {
    //     Serial.printf("[MIXER] ROTATION %d/%d - FORWARD\n", i + 1, rotation);

    //     mixerStepper.moveTo(MIXER_STEPPER_MIXING_STEPS);

    //     while (mixerStepper.distanceToGo() != 0) {
    //         mixerStepper.run();
    //     }

    //     Serial.printf("[MIXER] ROTATION %d/%d - REVERSE\n", i + 1, rotation);

    //     mixerStepper.moveTo(-MIXER_STEPPER_MIXING_STEPS);

    //     while (mixerStepper.distanceToGo() != 0) {
    //         mixerStepper.run();
    //     }
    // }

    
    mixerStepper.moveTo(1000);

    while (mixerStepper.distanceToGo() != 0) {
        mixerStepper.run();
    }


    Serial.println("[MIXER] MIXING COMPLETE");
}

void dropFoodAndSoilMixture(){
  Serial.println("DROPPING FOOD AND SOIL MIXTURE.");

  openGate();

  mixerStepper.setMaxSpeed(MIXER_STEPPER_DROPPING_SPEED);
  mixerStepper.setAcceleration(MIXER_STEPPER_DROPPING_ACCELERATION);
  mixerStepper.setCurrentPosition(0);
  mixerStepper.move(-MIXER_STEPPER_MIXING_STEPS);

  while (mixerStepper.distanceToGo() != 0){
    mixerStepper.run();
  }
}

void lowerSensorProbe(){
  if(!isSensorStepperAtHome()){
    homeStepper(sensorStepper, "SENSOR", isSensorStepperAtHome, SENSOR_STEPPER_MAX_STEPS);
  }

  sensorStepper.moveTo(SENSOR_STEPPER_MAX_STEPS);
  while (sensorStepper.distanceToGo() != 0){
    sensorStepper.run();
  }
}

void raiseSensorProbe(){
  if(!isSensorStepperAtHome()){
    homeStepper(sensorStepper, "SENSOR", isSensorStepperAtHome, SENSOR_STEPPER_MAX_STEPS);
  }
}




//SERIAL MONITOR CONTROLLER
const unsigned long printInterval = 3000; // Print every 1 second

void serialMonitorController() {

    static unsigned long lastPrintTime = 0;
    const unsigned long currentTime = millis();

    if (currentTime - lastPrintTime >= printInterval) {
        lastPrintTime = currentTime;

        Serial.printf(
            "%lu \t| WIFI: %d FIREBASE: %d| FC:%d SC:%d MH:%d GH:%d SH:%d | TEMP: %.2f°C MOISTURE: %.2f %%| CURRENT WT: %.2f FOOD WT: %.2f SOIL WT: %.2f | FOOD HOPPER: %.2f %%, SOIL HOPPER: %.2f %%\n",
            currentTime,
            isConnectedToWifi,
            isConnectedToFirebase,
            isFoodCoverClose(),
            isSoilCoverClose(),
            isMixerStepperAtHome(),
            isGateStepperAtHome(),
            isSensorStepperAtHome(),
            getTemperature(),
            getSoilMoistureLevel(),
            getWeight(),
            foodWeight,
            soilWeight,
            foodLevel,
            soilLevel
        );
    }
}


// LCD CONTROLLER
#define LCD_I2C_ADDRESS 0x27
#define LCD_COLUMNS 20
#define LCD_ROWS 4
LiquidCrystal_I2C lcd(LCD_I2C_ADDRESS, LCD_COLUMNS, LCD_ROWS);

/**
 * @brief Updates the LCD with food and soil hopper levels.
 * @details Displays three-character integer percentages without decimals.
 * @note Values are padded with leading spaces instead of zeros.
 */
void lcdUpdateHopperLevel(float foodLevel, float soilLevel)
{
    static bool firstRun = false;

    if (!firstRun)
    {
        lcd.setCursor(0, 1);
        lcd.print("FOOD:   % SOIL:   %");
        firstRun = true;
    }

    lcd.setCursor(5, 1);
    lcd.printf("%3d", (int)foodLevel);

    lcd.setCursor(15, 1);
    lcd.printf("%3d", (int)soilLevel);
}

/**
 * @brief Updates LCD with food and soil weight readings.
 * @details Displays four-character integer weights in grams.
 * @note Values are padded with leading spaces instead of zeros.
 */
void lcdUpdateWeight(float foodWeight, float soilWeight)
{
    static bool firstRun = false;

    if (!firstRun)
    {
        lcd.setCursor(0, 2);
        lcd.print("FOOD:0000 SOIL:0000");
        firstRun = true;
    }

  lcd.setCursor(5, 2);
  lcd.printf("%4d", max(0, (int)foodWeight));

  lcd.setCursor(15, 2);
  lcd.printf("%4d", max(0, (int)soilWeight));
}

void lcdUpdateActivity(String activity) {
    int column = (20 - activity.length()) / 2;

    lcd.setCursor(0, 0);
    lcd.print("                    "); // Clear first line

    lcd.setCursor(column, 0);
    lcd.print(activity);
}

/**
 * @brief Updates the LCD with the current machine feedback status on the last line.
 *
 * @details Displays the actual status of the food cover, soil cover,
 * mixer stepper, gate stepper, and sensor stepper.
 *
 * @note '1' = Active/Closed/Homed, '0' = Inactive/Open/Not Homed.
 */
void lcdUpdateFeedback() {
    char lcdFeedback[21];

    snprintf(
        lcdFeedback,
        sizeof(lcdFeedback),
        "FC%c SC%c MH%c GH%c SH%c",
        isFoodCoverClose() ? '1' : '0',
        isSoilCoverClose() ? '1' : '0',
        isMixerStepperAtHome() ? '1' : '0',
        isGateStepperAtHome() ? '1' : '0',
        isSensorStepperAtHome() ? '1' : '0'
    );

    lcd.setCursor(0, 3);
    lcd.print(lcdFeedback);
}

void lcdController()
{
    static unsigned long lastUpdateTime = 0;
    constexpr unsigned long UPDATE_INTERVAL = 500;

    if (millis() - lastUpdateTime < UPDATE_INTERVAL)
        return;

    lastUpdateTime = millis();

    // Update machine feedback
    // lcdUpdateFeedback();

    // Update hopper levels
    lcdUpdateHopperLevel(foodLevel, soilLevel);

    // Update weight percentages
    lcdUpdateWeight(foodWeight, soilWeight);
}

void setupLcd(){
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("ECOCYCLE");
}

// SETUP
void setup() {
  Serial.begin(115200);

  setupWifi();
  setupFirebase();
  setupLcd();
  setupThermometer();
  setupScale();
  setupSoilMoistureSensor();
  setupTofSensors();
  setupMcp23017();

  setupMachineFeedback();
  setupStepperMotors();
  // homeSteppers();

  turnOnSoilDispenser();


  soilLevel = getSoilLevel();
  foodLevel = getFoodLevel();
  mixtureTemperature = getTemperature();
  mixtureMoisture = getSoilMoistureLevel();

  writeBatchRecord();
  updateFoodLevelToFirebase();
  updateSoilLevelToFirebase();
  writeActivityNameListToFirebase();
  writeActivityDescriptionListToFirebase();
  updateActivityToFirebase("Idle");

  // mixerStepper.setMaxSpeed(200);
  // mixerStepper.setAcceleration(10);

  // while (true){
  //   mixerStepper.move(5000);

  //     while (mixerStepper.distanceToGo() != 0) {
  //         mixerStepper.run();
  //     }
  // }


}


void addFood(int onDurationSeconds, int offDurationSeconds)
{
  turnOnFoodGrinder();
  delay(onDurationSeconds * 1000);
  turnOffFoodGrinder();
  delay(offDurationSeconds * 1000);
}

void addSoil(int onDurationSeconds, int offDurationSeconds)
{
  turnOnSoilDispenser();
  delay(onDurationSeconds * 1000);
  turnOffSoilDispenser();
  delay(offDurationSeconds * 1000);
}


bool areBothDataOk ()
{
return isSoilMoistureOk && isSoilTemperatureOk;
}


/**
 * @brief Resets all batch-specific flags, counters, and sensor readings.
 * @details Prepares ECOCYCLE for the next batch.
 */
void resetBatchFlags() {

    Serial.println("[MACHINE] RESETTING BATCH FLAGS");

    // BATCH STATUS
    processingBatch = false;
    batchProcessingStarted = false;

    // GATE STATUS
    isGateClosed = false;

    // FOOD AND SOIL STATUS
    isFoodAdded = false;
    isSoilAdded = false;

    // MIXER STATUS
    isMixingDone = false;
    isMixerAtSafePosition = false;

    // SENSOR PROBE STATUS
    isSensorProbeLowered = false;

    // MIXTURE STATUS
    isMixtureDroppedToContainer = false;

    // DATABASE STATUS
    isDataUploadedToDatabase = false;

    // DISPENSING ATTEMPTS
    foodAddingAttempt = 0;
    soilAddingAttempt = 0;

    // DISPENSING ERRORS
    failedToAddFoodError = false;
    failedToAddSoilError = false;

    // SENSOR VALIDATION
    isSoilMoistureOk = false;
    isSoilTemperatureOk = false;

    // SENSOR RETRY COUNTERS
    soilMoistureAttempt = 0;
    soilTemperatureAttempt = 0;

    // BATCH SENSOR READINGS
    mixtureTemperature = 0.0f;
    mixtureMoisture = 0;

    soilMoistureLevel = 0.0f;
    soilTemperature = 0.0f;

    // BATCH WEIGHT READINGS
    foodWeight = 0.0f;
    soilWeight = 0.0f;

    Serial.println("[MACHINE] BATCH FLAGS RESET COMPLETE");
}


// MAIN CONTROLLER
/**
 * @brief Controls the machine's main and idle state transitions.
 * @details Detects completed food and soil hopper cover opening-closing cycles.
 */
void mainController() {

    switch (machineState) {

        // =====================================================
        // IDLE
        // =====================================================
        case MachineState::IDLE:
            if (foodCoverOpenedAndClosedFlag) {
                Serial.println("FOOD COVER IS OPENED AND CLOSED");
                foodCoverOpenedAndClosedFlag = false;
                coverOpeningDetectedFlag = true;
                return;
            }

            if (soilCoverOpenedAndClosedFlag){
                Serial.println("SOIL COVER IS OPENED AND CLOSED");
                soilCoverOpenedAndClosedFlag = false;
                coverOpeningDetectedFlag = true;
                return;                      
            }

            if (coverOpeningDetectedFlag){
                Serial.println("DOOR OPENING DETECTED. CHECK HOPPER LEVEL");
                coverOpeningDetectedFlag = false;
                foodLevel = getFoodLevel();
                soilLevel = getSoilLevel();
                updateFoodLevelToFirebase();
                updateSoilLevelToFirebase();
                Serial.printf("\nLATEST HOPPER LEVELS | FOOD: %.0f%%, SOIL: %.0f%%\n", foodLevel, soilLevel);
            }

            if (!processingBatch){
                  updateActivityToFirebase("Idle");

                if (foodLevel >= 10.00 && soilLevel >= 10.00){
                  Serial.println (" FOOD AND SOIL LEVEL IS SUFFICIENT. STARTING BATCH PROCESS NOW.");
                  processingBatch = true;
                }
            } else {
              machineState = MachineState::PROCESSING_BATCH;
            }

        break;

        // =====================================================
        // PROCESSING BATCH
        // =====================================================
        case MachineState::PROCESSING_BATCH:

            if (!batchProcessingStarted) {
                lcdUpdateActivity("START BATCH PROCESS");
                updateActivityToFirebase("Adding Food Waste");

                Serial.println("[MIXER] BATCH PROCESSING STARTED");
                batchProcessingStarted = true;
                currentWeight = getWeight();

                
                if (currentWeight >= targetFoodWeight){
                    Serial.println("[MIXER] WEIGHT >= TARGET FOOD WEIGHT. SKIPPING ADDITION OF FOOD");
                  isFoodAdded = true;
                  foodWeight = targetFoodWeight;
                }

                if (currentWeight > targetSoilWeight){
                  Serial.println("[MIXER] WEIGHT >= TARGET SOIL WEIGHT. SKIPPING ADDITION OF SOIL");
                  isSoilAdded = true;
                  soilWeight = targetSoilWeight;
                }

            }

            if (failedToAddSoilError || failedToAddFoodError){
              if (failedToAddFoodError)
              {
                lcdUpdateActivity("ADDING FOOD ERROR.");
              }
              if (failedToAddSoilError)
              {
                lcdUpdateActivity("ADDING SOIL ERROR.");
              }
              break;
            }

            // CLOSE THE GATE BEFORE ADDING FOOD
            if(!isGateClosed){
              lcdUpdateActivity("CLOSING GATE.");
              Serial.println("CLOSING GATE BEFORE ADDING FOOD");
              closeGate();
            }

            // FOOD WEIGHT IS NOT 100grams yet
            if (!isFoodAdded){
              lcdUpdateActivity("ADDING FOOD WASTE");

              if(!isFoodWeightEnough())
              {
                Serial.println("[FOOD GRINDER] FOOD WEIGHT IS NOT YET ENOUGH");

                if (foodAddingAttempt < maxFoodAddingAttempt){
                  foodAddingAttempt++;
                  Serial.printf("[FOOD GRINDER] ADDING FOOD WASTE. ATTEMPT: %d/%d",foodAddingAttempt, maxFoodAddingAttempt);
                  addFood(2, 3);//turn on grinder for 3s and wait for 3s
                } else {
                  Serial.printf("[FOOD GRINDER] FAILED TO REACH TARGET FOOD WEIGHT AFTER %d ATTEMPTS.",maxFoodAddingAttempt);
                  failedToAddFoodError = true;
                }
              } else {
                  Serial.printf("[FOOD GRINDER] TARGET FOOD WEIGHT REACH AFTER %d ATTEMPT%s.",foodAddingAttempt, foodAddingAttempt > 1 ? "S":"");
                  isFoodAdded = true;
                  updateActivityToFirebase("Adding Soil");
              }
              lcdUpdateWeight(foodWeight, soilWeight);
            }

            if(isFoodAdded && !isSoilAdded){
              if(!isSoilWeightEnough()){
                Serial.println("[SOIL DISPENSER] SOIL WEIGHT IS NOT YET ENOUGH");
                lcdUpdateActivity("ADDING SOIL");

                if (soilAddingAttempt < maxSoilAddingAttempt){
                  soilAddingAttempt++;
                  Serial.printf("[SOIL DISPENSER] ADDING SOIL. ATTEMPT: %d/%d",soilAddingAttempt, maxSoilAddingAttempt);
                  addSoil(5,3);//turn on soil dispenser for 3s and wait for 3s
                } else {
                  Serial.printf("[SOIL DISPENSER] FAILED TO REACH TARGET SOIL WEIGHT AFTER %d ATTEMPTS.",maxSoilAddingAttempt);
                  failedToAddSoilError = true;
                }
              } else {
                Serial.printf("[SOIL DISPENSER] TARGET SOIL WEIGHT REACH AFTER %d ATTEMPT%s.",soilAddingAttempt, soilAddingAttempt > 1 ? "S" : "");
                isSoilAdded = true;
              }
              lcdUpdateWeight(foodWeight, soilWeight);
            }

            if (isFoodAdded && isSoilAdded){
              if(!isMixingDone){
                Serial.println("SOIL AND FOOD ADDED. START MIXING NOW.");
                lcdUpdateActivity("MIXING.");
                lcdUpdateWeight(foodWeight, soilWeight);
                updateActivityToFirebase("Mixing");//TODO:
                mixFoodAndSoil();
                isMixingDone = true;
              }
            }

            if (isMixingDone && !isMixerAtSafePosition){
              Serial.println("MIXING DONE. MOVING MIXER TO SAFE POSITION.");
              lcdUpdateActivity("MIXER HOMING");
              homeStepper(mixerStepper, "MIXER", isMixerStepperAtHome, -MIXER_STEPPER_MAX_STEPS);
              isMixerAtSafePosition = isMixerStepperAtHome();
            }

            if (isMixerAtSafePosition && !isSensorProbeLowered){
              lcdUpdateActivity("LOWERING SENSOR");
              updateActivityToFirebase("Getting Batch Data");
              Serial.println("MIXER AT SAFE POSITION. LOWERING SENSOR PROBE.");
              lowerSensorProbe();
              isSensorProbeLowered = true;
            }
            
            if (isSensorProbeLowered && !areBothDataOk())
            {
              Serial.println("SENSOR IS DIPPED IN THE MIXTURE. GETTING SENSOR DATA.");

                if (!isSoilMoistureOk) {

                    if (soilMoistureAttempt < maxSoilMoistureAttempt) 
                    {
                        soilMoistureAttempt++;
                        soilMoistureLevel = getSoilMoistureLevel();
                        // isSoilMoistureOk = soilMoistureLevel != 0;
                        isSoilMoistureOk = true;
                        Serial.printf("[SENSOR] SOIL MOISTURE: %.2f%% | ATTEMPT: %d/%d\n", soilMoistureLevel, soilMoistureAttempt, maxSoilMoistureAttempt);
                    }

                    if (!isSoilMoistureOk && soilMoistureAttempt >= maxSoilMoistureAttempt) 
                    {
                        Serial.println("[SENSOR] Soil moisture reading failed after 3 attempts.");
                    }
                }

              if (!isSoilTemperatureOk) 
              {
                static int maxSoilTemperatureAttempt = 3;
                static int soilTemperatureAttempt = 0;

                if (soilTemperatureAttempt < maxSoilTemperatureAttempt)
                {
                    soilTemperatureAttempt++;

                    soilTemperature = getTemperature();
                    isSoilTemperatureOk = (soilTemperature >= 0 && soilTemperature <= 50);

                    Serial.printf("[SENSOR] SOIL TEMPERATURE: %.2f C | ATTEMPT: %d/%d\n", soilTemperature, soilTemperatureAttempt, maxSoilTemperatureAttempt
                    );
                }

                  if (!isSoilTemperatureOk && soilTemperatureAttempt >= maxSoilTemperatureAttempt)
                  {
                      Serial.println("[SENSOR] Soil temperature reading failed after 3 attempts.");
                  }
            }

          }
            

            if (isSensorProbeLowered && areBothDataOk()){
              if(!isMixtureDroppedToContainer)
              {
                updateActivityToFirebase("Dropping Mixture");
                lcdUpdateActivity("RAISING SENSOR PROBE");
                Serial.println("[SENSOR] SENSOR DATA OK. RAISE SENSOR PROBE.");
                raiseSensorProbe();
              }
            }

            if (isSensorProbeLowered && isSensorStepperAtHome() && !isMixtureDroppedToContainer){
              Serial.println("[MIXER] MIXTURE DATA GATHERED. DROPPING MIXTURE TO CONTAINER.");
              dropFoodAndSoilMixture();
              updateActivityToFirebase("Uploading Data");
              isMixtureDroppedToContainer = true;
            }

            if (areBothDataOk() && !isDataUploadedToDatabase){
              Serial.println("[FIREBASE] UPLOADING DATA TO DATABASE");
              isDataUploadedToDatabase = writeBatchRecord();

            }

            if (isDataUploadedToDatabase){
              //reset flags
              resetBatchFlags();
            }


        break;


        // =====================================================
        // ERROR
        // =====================================================
        case MachineState::ERROR:

            Serial.println("[STATE] MACHINE ERROR");
            break;


        default:
            break;
    }
}



void loop() {
  firebaseApp.loop();
  firebaseHeartbeat();

  calibrateScale();
  lcdController();
  serialMonitorController();
  mainController();
  loopWifi();


  
  // put your main code here, to run repeatedly:
}

