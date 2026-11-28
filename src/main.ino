#include "DRV8833.h"
#include "carrito.h"
#include "Oled.h"
#include "RTCClock.h"
#include "SDModule.h"
#include "AHTBMP280Sensor.h"
#include "TCRT5000Sensor.h"
#include "HCSR04Sensor.h"
#include "SX1278.h"
#include "GPS.h"
#include <ArduinoJson.h>
#include <math.h>

const int SDA_PIN = 21;
const int SCL_PIN = 22;
const uint8_t SD_CS_PIN = 27;
const int8_t SPI_SCK_PIN = 18;
const int8_t SPI_MISO_PIN = 19;
const int8_t SPI_MOSI_PIN = 23;
const int8_t GPS_RX_PIN = 17;
const int8_t GPS_TX_PIN = 16;
const uint8_t TCRT5000_PIN = 35;
const uint8_t TCRT5000_PINS[] = {TCRT5000_PIN};
const bool HCSR04_ENABLED = true;
const uint8_t HCSR04_TRIGGER_PIN = 1;
const uint8_t HCSR04_ECHO_PIN = 34;
const float DISTANCIA_MINIMA_CM = 20.0f;
const long SX1278_FREQUENCY = 434.5E6;
const uint8_t SX1278_CS_PIN = 5;
const int8_t SX1278_RESET_PIN = -1;
const int8_t SX1278_DIO0_PIN = 14;
HardwareSerial gpsSerial(2);
OLEDI2C oled(0x3C, 128, 64, 2, SDA_PIN, SCL_PIN);
RTCClock rtc(SDA_PIN, SCL_PIN, RTCClock::LANG_ES);
SDModule sd(SD_CS_PIN, SPI_SCK_PIN, SPI_MISO_PIN, SPI_MOSI_PIN);
AHTBMP280Sensor ahtbmp(0x38, 0x76, SDA_PIN, SCL_PIN);
GPS gps(gpsSerial, GPS_RX_PIN, GPS_TX_PIN);
TCRT5000Sensor tcrt5000(TCRT5000_PINS, 1, false);
HCSR04Sensor hcsr04(HCSR04_TRIGGER_PIN, HCSR04_ECHO_PIN);
SX1278 sx1278;

// Llanta trasera izquierda
// BOUT1: rojo; BOUT2: negro

// Llanta delantera izquierda
// AOUT1: rojo; AOUT2: negro

DRV8833 ladoIzquierdo(
    4, // AIN1
    2, // AIN2
    15, // BIN1
    32, // BIN2
    false, false, 20000, 8, 0);

// Llanta trasera derecha
// AOUT1: rojo; AOUT2: negro

// Llanta delantera derecha
// BOUT1: rojo; BOUT2: negro
DRV8833 ladoDerecho(
    25, // AIN1
    33, // AIN2
    26, // BIN1
    13, // BIN2
    false, false, 20000, 8, 4);

Carrito carrito(ladoIzquierdo, ladoDerecho);

bool rtcAvailable = false;
bool carritoAvailable = false;
bool oledAvailable = false;
bool sdAvailable = false;
bool ahtbmpAvailable = false;
bool tcrt5000Available = false;
bool lastLineDetected = false;
bool hcsr04Available = false;
bool obstacleDetected = false;
bool sx1278Available = false;
bool sx1278SendError = false;
bool gpsAvailable = false;
bool sdWriteError = false;
bool buscandoLineaDespuesDeObstaculo = false;
bool avanceManualActivo = false;
bool carritoEnMovimiento = false;
int velocidadManual = 180;
const char *estadoMovimientoCarrito = "DETENIDO";
// Activar para probar las instrucciones escribiendolas en el monitor serial.
bool modoPruebaTerminal = false;

unsigned long lastDisplayUpdate = 0;
unsigned long lastLogUpdate = 0;
unsigned long lastDistanceRead = 0;

const char *DATA_LOG = "/data";
const char *LOCATION_LOG = "/ubicacion.log";
const char *ENVIRONMENT_LOG = "/ambiente.log";

enum ModoOperacion
{
    MODO_MANUAL,
    MODO_AUTOMATICO
};

ModoOperacion modoActual = MODO_MANUAL;

// Duración total de la prueba: 4 fases x (2300 ms movimiento + 200 ms pausa) = 10 s
const unsigned long DURACION_FASE_MS = 2300;
const unsigned long PAUSA_ENTRE_FASES_MS = 200;
const int VELOCIDAD_PRUEBA = 200;

// Declaraciones adelantadas
void pruebaMotores();
void ejecutarFasePrueba(const char *nombre, const char *evento, void (Carrito::*accion)(int));
void updateDisplay();
void delayWithDisplay(unsigned long durationMs);
void logStatus();
void logEvent(const char *path, const String &event);
String timestamp();
const char *modeName();
String getInstruction();
bool evitarObstaculo();

void setup()
{
    if (modoPruebaTerminal)
        Serial.begin(115200, SERIAL_8N1, 3, -1);

    oledAvailable = oled.begin();
    if (oledAvailable)
    {
        oled.setTextScale(1);
        oled.setAutoDisplay(false);
        oled.printCentered(0, "INICIANDO...");
        oled.refresh();
    }

    gps.begin();
    gpsAvailable = true;

    carritoAvailable = carrito.begin();
    sdAvailable = sd.begin();
    delay(2000);
    rtcAvailable = rtc.begin();
    ahtbmpAvailable = ahtbmp.begin();
    tcrt5000Available = tcrt5000.begin();
    if (HCSR04_ENABLED)
    {
        hcsr04.begin();
        hcsr04Available = true;
    }

    while (!sx1278Available)
    {
        sx1278Available = sx1278.begin(
            SX1278_FREQUENCY,
            SX1278_CS_PIN,
            SX1278_RESET_PIN,
            SX1278_DIO0_PIN,
            SPI_SCK_PIN,
            SPI_MISO_PIN,
            SPI_MOSI_PIN);

        if (oledAvailable)
        {
            lastDisplayUpdate = millis();
            updateDisplay();
        }

        if (!sx1278Available)
            delayWithDisplay(1000);
    }

    if (oledAvailable)
    {
        lastDisplayUpdate = millis();
        updateDisplay();
    }

    pruebaMotores();
}

void loop()
{
    gps.update();
    evitarObstaculo();

    String instruction;
    if (modoActual != MODO_AUTOMATICO || modoPruebaTerminal)
    {
        instruction = getInstruction();
    }

    if (instruction.length() > 0)
    {
        if (velocidadManual == 0 && instruction != "stop")
        {
            carrito.detener();
            estadoMovimientoCarrito = "DETENIDO";
            avanceManualActivo = false;
            carritoEnMovimiento = false;
        }
        else if (instruction == "W")
        {
            if (!obstacleDetected)
            {
                carrito.avanzar(velocidadManual);
                estadoMovimientoCarrito = "AVANZA";
                avanceManualActivo = true;
                carritoEnMovimiento = true;
            }
            else
            {
                carrito.detener();
                estadoMovimientoCarrito = "BLOQUEADO";
                avanceManualActivo = false;
                carritoEnMovimiento = false;
            }
        }
        else if (instruction == "A")
        {
            carrito.girarIzquierda(velocidadManual);
            estadoMovimientoCarrito = "GIRA IZQ";
            avanceManualActivo = false;
            carritoEnMovimiento = true;
        }
        else if (instruction == "S")
        {

            carrito.reversa(velocidadManual);
            estadoMovimientoCarrito = "REVERSA";
            avanceManualActivo = false;
            carritoEnMovimiento = true;
        }
        else if (instruction == "D")
        {
            carrito.girarDerecha(velocidadManual);
            estadoMovimientoCarrito = "GIRA DER";
            avanceManualActivo = false;
            carritoEnMovimiento = true;
        }
        else if (instruction == "stop")
        {
            carrito.detener();
            estadoMovimientoCarrito = "DETENIDO";
            avanceManualActivo = false;
            carritoEnMovimiento = false;
        }
    }
    else if (modoActual == MODO_AUTOMATICO && tcrt5000Available)
    {
        bool lineDetected = tcrt5000.isLineDetected(0);
        lastLineDetected = lineDetected;

        if (obstacleDetected || buscandoLineaDespuesDeObstaculo)
        {
            if (obstacleDetected || !lineDetected)
            {
                buscandoLineaDespuesDeObstaculo = true;
                carrito.girarDerecha(180);
                estadoMovimientoCarrito = "GIRA DER";
                carritoEnMovimiento = true;
            }
            else
            {
                buscandoLineaDespuesDeObstaculo = false;
                carrito.avanzar(180);
                estadoMovimientoCarrito = "AVANZA";
                carritoEnMovimiento = true;
            }
        }
        else if (lineDetected)
        {
            carrito.avanzar(180);
            estadoMovimientoCarrito = "AVANZA";
            carritoEnMovimiento = true;
        }
        else
        {
            carrito.detener();
            estadoMovimientoCarrito = "DETENIDO";
            carritoEnMovimiento = false;
        }
    }

    unsigned long now = millis();
    if (oledAvailable && now - lastDisplayUpdate >= 1000)
    {
        lastDisplayUpdate = now;
        updateDisplay();
    }

    unsigned long logInterval = carritoEnMovimiento ? 3000 : 10000;
    if ((sdAvailable || sx1278Available) &&
        now - lastLogUpdate >= logInterval)
    {
        lastLogUpdate = now;
        logStatus();
    }
}

// ---------------------------------------------------------------------------
// Prueba de motores (solo se llama desde setup)
// ---------------------------------------------------------------------------

void pruebaMotores()
{
    if (!carritoAvailable)
        return;

    modoActual = MODO_AUTOMATICO;

    estadoMovimientoCarrito = "AVANZA";
    carritoEnMovimiento = true;
    carrito.avanzar(255);
    lastDisplayUpdate = millis();
    updateDisplay();
    delayWithDisplay(5000);

    carrito.detener();
    estadoMovimientoCarrito = "DETENIDO";
    carritoEnMovimiento = false;
    lastDisplayUpdate = millis();
    updateDisplay();
    delayWithDisplay(3000);

    estadoMovimientoCarrito = "REVERSA";
    carritoEnMovimiento = true;
    carrito.reversa(255);
    lastDisplayUpdate = millis();
    updateDisplay();
    delayWithDisplay(5000);

    carrito.detener();
    estadoMovimientoCarrito = "DETENIDO";
    carritoEnMovimiento = false;
    lastDisplayUpdate = millis();
    updateDisplay();
    delayWithDisplay(3000);

    estadoMovimientoCarrito = "GIRA DER";
    carritoEnMovimiento = true;
    carrito.girarDerecha(255);
    lastDisplayUpdate = millis();
    updateDisplay();
    delayWithDisplay(5000);

    carrito.detener();
    estadoMovimientoCarrito = "DETENIDO";
    carritoEnMovimiento = false;
    lastDisplayUpdate = millis();
    updateDisplay();
    delayWithDisplay(3000);

    estadoMovimientoCarrito = "GIRA IZQ";
    carritoEnMovimiento = true;
    carrito.girarIzquierda(255);
    lastDisplayUpdate = millis();
    updateDisplay();
    delayWithDisplay(5000);

    carrito.detener();
    estadoMovimientoCarrito = "DETENIDO";
    carritoEnMovimiento = false;
    modoActual = MODO_MANUAL;
    lastDisplayUpdate = millis();
    updateDisplay();
}

// ---------------------------------------------------------------------------
// Pantalla y registros
// ---------------------------------------------------------------------------

void updateDisplay()
{
    if (!oledAvailable)
        return;

    bool environmentFresh =
        ahtbmpAvailable && (ahtbmp.update() || ahtbmp.isFresh());
    float distanceCm = NAN;
    if (hcsr04Available)
    {
        distanceCm = hcsr04.readCentimeters();
        obstacleDetected =
            !isnan(distanceCm) && distanceCm <= DISTANCIA_MINIMA_CM;
    }
    if (tcrt5000Available)
        lastLineDetected = tcrt5000.isLineDetected(0);

    String dateTime = rtcAvailable
                          ? rtc.getDateShort() + " " + rtc.getTime24()
                          : "FECHA/HORA: RTC NO";
    String movement = "MOV:";
    movement += estadoMovimientoCarrito;
    movement += modoActual == MODO_AUTOMATICO ? " M:AUTO" : " M:MAN";

    String vehicleAndClock = "CAR:";
    vehicleAndClock += carritoAvailable ? "OK" : "ERR";
    vehicleAndClock += " RTC:";
    vehicleAndClock += rtcAvailable ? "OK" : "ERR";
    vehicleAndClock += " SD:";
    vehicleAndClock += sdAvailable && !sdWriteError ? "OK" : "ERR";

    String otherDevices = "O:";
    otherDevices += oledAvailable ? "OK" : "ER";
    otherDevices += " SX:";
    otherDevices += sx1278Available && !sx1278SendError ? "OK" : "ER";
    otherDevices += " GPS:";
    if (!gpsAvailable)
        otherDevices += "--";
    else
    {
        otherDevices += String(gps.satellites());
        otherDevices += gps.hasFix() ? "FIX" : "WAIT";
    }

    String environmentDevices = "AHT:";
    environmentDevices += ahtbmpAvailable && ahtbmp.hasAHT() ? "OK" : "ERR";
    environmentDevices += " BMP:";
    environmentDevices += ahtbmpAvailable && ahtbmp.hasBMP() ? "OK" : "ERR";
    environmentDevices += " L:";
    environmentDevices += !tcrt5000Available
                              ? "ERR"
                              : (lastLineDetected ? "SI" : "NO");

    String distanceStatus = "HC:";
    if (!HCSR04_ENABLED)
    {
        distanceStatus += "OFF OBST:--";
    }
    else if (!hcsr04Available)
    {
        distanceStatus += "ERR OBST:--";
    }
    else if (isnan(distanceCm))
    {
        distanceStatus += "SIN ECO OBST:--";
    }
    else
    {
        distanceStatus += String(distanceCm, 0) + "cm OBST:";
        distanceStatus += obstacleDetected ? "SI" : "NO";
    }

    String temperatureHumidity = "T:-- H:--";
    if (environmentFresh)
    {
        if ((ahtbmp.hasAHT() || ahtbmp.hasBMP()) &&
            !isnan(ahtbmp.getTemperature()))
            temperatureHumidity = "T:" + String(ahtbmp.getTemperature(), 1) + "C";
        if (ahtbmp.hasAHT() && !isnan(ahtbmp.getHumidity()))
            temperatureHumidity += " H:" + String(ahtbmp.getHumidity(), 0) + "%";
    }

    String pressure = "P:--";
    if (environmentFresh && ahtbmp.hasBMP() &&
        !isnan(ahtbmp.getPressureHpa()))
        pressure = "P:" + String(ahtbmp.getPressureHpa(), 1) + "hPa";

    oled.printCentered(0, dateTime);
    oled.printCentered(1, movement);
    oled.printCentered(2, vehicleAndClock);
    oled.printCentered(3, otherDevices);
    oled.printCentered(4, environmentDevices);
    oled.printCentered(5, distanceStatus);
    oled.printCentered(6, temperatureHumidity);
    oled.printCentered(7, pressure);
    oled.refresh();
}

void delayWithDisplay(unsigned long durationMs)
{
    unsigned long startedAt = millis();
    while (millis() - startedAt < durationMs)
    {
        gps.update();
        unsigned long now = millis();
        if (oledAvailable && now - lastDisplayUpdate >= 1000)
        {
            lastDisplayUpdate = now;
            updateDisplay();
        }
        delay(20);
    }
}

void logStatus()
{
    bool sensorUpdated = ahtbmpAvailable && ahtbmp.update();
    bool gpsFix = gpsAvailable && gps.hasFix();
    if (tcrt5000Available)
        lastLineDetected = tcrt5000.isLineDetected(0);

    JsonDocument telemetry;
    if (sensorUpdated && (ahtbmp.hasAHT() || ahtbmp.hasBMP()) &&
        !isnan(ahtbmp.getTemperature()))
        telemetry["temp"] =
            static_cast<int>(lroundf(ahtbmp.getTemperature()));
    else
        telemetry["temp"] = nullptr;

    if (sensorUpdated && ahtbmp.hasAHT() && !isnan(ahtbmp.getHumidity()))
        telemetry["hum"] = static_cast<int>(lroundf(ahtbmp.getHumidity()));
    else
        telemetry["hum"] = nullptr;

    if (sensorUpdated && ahtbmp.hasBMP() &&
        !isnan(ahtbmp.getPressureHpa()))
        telemetry["pres"] =
            static_cast<int>(lroundf(ahtbmp.getPressureHpa()));
    else
        telemetry["pres"] = nullptr;

    if (rtcAvailable)
        telemetry["datetime"] = timestamp();
    else
        telemetry["datetime"] = nullptr;

    telemetry["modo"] = modeName();
    telemetry["linea"] = lastLineDetected;

    if (gpsFix)
    {
        telemetry["x"] = static_cast<int32_t>(
            lround(gps.latitude() * 1000000.0));
        telemetry["y"] = static_cast<int32_t>(
            lround(gps.longitude() * 1000000.0));
    }
    else
    {
        telemetry["x"] = nullptr;
        telemetry["y"] = nullptr;
    }

    if (sx1278Available)
    {
        String telemetryPayload;
        sx1278SendError = serializeJson(telemetry, telemetryPayload) == 0 ||
                          !sx1278.send(telemetryPayload);
    }

    if (!rtcAvailable || !sdAvailable)
        return;

    JsonDocument document;
    document["timestamp"] = timestamp();
    document["carrito"] = carritoAvailable ? "listo" : "error";
    document["modo"] = modeName();
    document["gps_fix"] = gpsFix;
    document["gps_satellites"] = gpsAvailable ? gps.satellites() : 0;

    if (gpsFix)
    {
        document["latitud"] = gps.latitude();
        document["longitud"] = gps.longitude();
    }
    else
    {
        document["latitud"] = nullptr;
        document["longitud"] = nullptr;
    }

    if (sensorUpdated && (ahtbmp.hasAHT() || ahtbmp.hasBMP()) &&
        !isnan(ahtbmp.getTemperature()))
        document["temperatura"] = ahtbmp.getTemperature();
    else
        document["temperatura"] = nullptr;

    if (sensorUpdated && ahtbmp.hasAHT() && !isnan(ahtbmp.getHumidity()))
        document["humedad"] = ahtbmp.getHumidity();
    else
        document["humedad"] = nullptr;

    if (sensorUpdated && ahtbmp.hasBMP() && !isnan(ahtbmp.getPressureHpa()))
        document["presion_hpa"] = ahtbmp.getPressureHpa();
    else
        document["presion_hpa"] = nullptr;

    String line;
    if (serializeJson(document, line) == 0 ||
        !sd.appendLine(DATA_LOG, line))
    {
        sdWriteError = true;
        return;
    }

    sdWriteError = false;
}

bool evitarObstaculo()
{
    if (!hcsr04Available)
        return false;

    unsigned long now = millis();
    if (now - lastDistanceRead < 100)
        return obstacleDetected;

    lastDistanceRead = now;
    float distanceCm = hcsr04.readCentimeters();
    bool newObstacleDetected =
        !isnan(distanceCm) && distanceCm <= DISTANCIA_MINIMA_CM;

    if (newObstacleDetected != obstacleDetected)
    {
        obstacleDetected = newObstacleDetected;
    }

    if (obstacleDetected && modoActual == MODO_AUTOMATICO)
    {
        carrito.detener();
        buscandoLineaDespuesDeObstaculo = true;
    }
    else if (obstacleDetected && avanceManualActivo)
    {
        carrito.detener();
        estadoMovimientoCarrito = "BLOQUEADO";
        avanceManualActivo = false;
        carritoEnMovimiento = false;
    }

    return obstacleDetected;
}

String getInstruction()
{
    if (modoPruebaTerminal)
    {
        static String terminalInstruction;

        while (Serial.available() > 0)
        {
            char character = static_cast<char>(Serial.read());
            if (character == '\n' || character == '\r')
            {
                if (terminalInstruction.length() == 0)
                    continue;

                String command = terminalInstruction;
                terminalInstruction = "";
                command.trim();
                if (command == "W" || command == "A" || command == "S" ||
                    command == "D" || command == "stop")
                    return command;

                return "";
            }

            if (terminalInstruction.length() < 32)
                terminalInstruction += character;
        }

        return "";
    }

    if (!sx1278Available)
        return "";

    uint8_t payload[256];
    int16_t length = sx1278.receive(payload, sizeof(payload) - 1);
    if (length == SX1278::RECEIVE_NONE)
        return "";

    if (length < 0)
        return "";

    payload[length] = '\0';
    JsonDocument document;
    DeserializationError error = deserializeJson(document, payload, length);
    if (error)
        return "";

    JsonVariant velocidad = document["velocidad"];
    if (!velocidad.isNull())
    {
        if (!velocidad.is<int>())
            return "";

        int nuevaVelocidad = velocidad.as<int>();
        if (nuevaVelocidad < 0 || nuevaVelocidad > 255)
            return "";

        velocidadManual = nuevaVelocidad;
    }

    JsonVariant instruction = document["goto"];
    if (instruction.isNull())
        return "";

    String command = instruction.as<String>();
    if (command != "W" && command != "A" && command != "S" &&
        command != "D" && command != "stop")
        return "";

    return command;
}

void logEvent(const char *path, const String &event)
{
    if (!sdAvailable)
        return;

    String line = rtcAvailable ? timestamp() : "sin_rtc";
    line += ",";
    line += event;
    sd.appendLine(path, line);
}

String timestamp()
{
    return rtc.getDateTimeLatin();
}

const char *modeName()
{
    switch (modoActual)
    {
    case MODO_MANUAL:
        return "manual";
    case MODO_AUTOMATICO:
        return "automatico";
    default:
        return "desconocido";
    }
}
