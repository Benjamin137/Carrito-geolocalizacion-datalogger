#include "DRV8833.h"
#include "carrito.h"
#include "Oled.h"
#include "RTCClock.h"
#include "SDModule.h"
#include "AHTBMP280Sensor.h"
#include "TCRT5000Sensor.h"
#include "HCSR04Sensor.h"
#include "SX1278.h"
#include <ArduinoJson.h>

const int SDA_PIN = 21;
const int SCL_PIN = 22;
const uint8_t SD_CS_PIN = 27;
const int8_t SPI_SCK_PIN = 18;
const int8_t SPI_MISO_PIN = 19;
const int8_t SPI_MOSI_PIN = 23;
const uint8_t TCRT5000_PIN = 35;
const uint8_t TCRT5000_PINS[] = {TCRT5000_PIN};
const uint8_t HCSR04_TRIGGER_PIN = 1;
const uint8_t HCSR04_ECHO_PIN = 34;
const float DISTANCIA_MINIMA_CM = 20.0f;
const long SX1278_FREQUENCY = 433000000L;
const uint8_t SX1278_CS_PIN = 5;
const int8_t SX1278_RESET_PIN = -1;
const int8_t SX1278_DIO0_PIN = 14;

OLEDI2C oled(0x3C, 128, 64, 2, SDA_PIN, SCL_PIN);
RTCClock rtc(SDA_PIN, SCL_PIN, RTCClock::LANG_ES);
SDModule sd(SD_CS_PIN, SPI_SCK_PIN, SPI_MISO_PIN, SPI_MOSI_PIN);
AHTBMP280Sensor ahtbmp(0x38, 0x76, SDA_PIN, SCL_PIN);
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
bool sdWriteError = false;
bool buscandoLineaDespuesDeObstaculo = false;
bool avanceManualActivo = false;
bool carritoEnMovimiento = false;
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
    Serial.begin(115200);

    oledAvailable = oled.begin();
    if (oledAvailable)
    {
        oled.setTextScale(1);
        oled.setAutoDisplay(false);
        oled.printCentered(0, "INICIANDO...");
        oled.refresh();
    }

    carritoAvailable = carrito.begin();
    sdAvailable = sd.begin();
    delay(2000);
    rtcAvailable = rtc.begin();
    ahtbmpAvailable = ahtbmp.begin();
    tcrt5000Available = tcrt5000.begin();
    hcsr04.begin();
    hcsr04Available = true;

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

    String instruction;
    if (modoActual != MODO_AUTOMATICO || modoPruebaTerminal)
    {
        instruction = getInstruction();
    }

    if (instruction.length() > 0)
    {
        if (instruction == "W")
        {
            if (!obstacleDetected)
            {
                carrito.avanzar(180);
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
            carrito.girarIzquierda(180);
            estadoMovimientoCarrito = "GIRA IZQ";
            avanceManualActivo = false;
            carritoEnMovimiento = true;
        }
        else if (instruction == "S")
        {
            carrito.reversa(180);
            estadoMovimientoCarrito = "REVERSA";
            avanceManualActivo = false;
            carritoEnMovimiento = true;
        }
        else if (instruction == "D")
        {
            carrito.girarDerecha(180);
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
    if (sdAvailable && now - lastLogUpdate >= logInterval)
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
    carrito.avanzar(200);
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
    carrito.reversa(200);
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
    carrito.girarDerecha(200);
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
    carrito.girarIzquierda(200);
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

    String otherDevices = "OLED:OK SX:";
    otherDevices += sx1278Available ? "OK" : "ERR";
    otherDevices += " TCRT:";
    otherDevices += tcrt5000Available ? "OK" : "ER";

    String environmentDevices = "AHT:";
    environmentDevices += ahtbmpAvailable && ahtbmp.hasAHT() ? "OK" : "ERR";
    environmentDevices += " BMP:";
    environmentDevices += ahtbmpAvailable && ahtbmp.hasBMP() ? "OK" : "ERR";
    environmentDevices += " L:";
    environmentDevices += !tcrt5000Available
                              ? "ERR"
                              : (lastLineDetected ? "SI" : "NO");

    String distanceStatus = "HC:";
    if (!hcsr04Available)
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
    if (!rtcAvailable || !sdAvailable)
        return;

    bool sensorUpdated = ahtbmpAvailable && ahtbmp.update();
    JsonDocument document;
    document["timestamp"] = timestamp();
    document["carrito"] = carritoAvailable ? "listo" : "error";
    document["modo"] = modeName();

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
