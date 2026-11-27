
#ifndef GY_GPS6MV2_H
#define GY_GPS6MV2_H

#include <Arduino.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

class GYGPS6MV2 {

private:

    HardwareSerial& serial;

    unsigned long baudRate;
    unsigned long lastFixAt;

    char sentence[128];
    size_t sentenceLength;

    bool initialized;
    bool hasValidFix;
    bool debugEnabled;

    double latitudeValue;
    double longitudeValue;
    double altitudeValue;

    float hdopValue;
    float vdopValue;
    float pdopValue;

    float speedKnotsValue;
    float speedKmhValue;
    float courseValue;

    uint8_t satellitesValue;
    uint8_t satellitesVisibleValue;
    uint8_t fixQualityValue;
    uint8_t fixTypeValue;

    char dateValue[7];
    char timeValue[11];

    // ------------------------------------------------
    // Utilidades NMEA
    // ------------------------------------------------

    static bool isHexDigit(char value) {
        return
            (value >= '0' && value <= '9') ||
            (value >= 'A' && value <= 'F') ||
            (value >= 'a' && value <= 'f');
    }

    static uint8_t hexValue(char value) {
        if (value >= '0' && value <= '9')
            return value - '0';

        if (value >= 'A' && value <= 'F')
            return value - 'A' + 10;

        return value - 'a' + 10;
    }

    static bool validChecksum(const char* line) {

        if (line[0] != '$')
            return false;

        const char* checksum = strchr(line, '*');

        if (
            checksum == nullptr ||
            !isHexDigit(checksum[1]) ||
            !isHexDigit(checksum[2])
        ) {
            return false;
        }

        uint8_t calculated = 0;

        for (
            const char* current = line + 1;
            current < checksum;
            current++
        ) {
            calculated ^= static_cast<uint8_t>(*current);
        }

        uint8_t received =
            (hexValue(checksum[1]) << 4) |
            hexValue(checksum[2]);

        return calculated == received;
    }

    static double coordinateToDecimal(
        const char* coordinate,
        const char* direction
    ) {

        if (
            coordinate == nullptr ||
            direction == nullptr ||
            coordinate[0] == '\0' ||
            direction[0] == '\0'
        ) {
            return 0.0;
        }

        double value = atof(coordinate);

        double degrees = floor(value / 100.0);

        double decimal =
            degrees +
            (value - degrees * 100.0) / 60.0;

        if (
            direction[0] == 'S' ||
            direction[0] == 'W'
        ) {
            decimal = -decimal;
        }

        return decimal;
    }

    static uint8_t splitFields(
        char* line,
        char* fields[],
        uint8_t maxFields
    ) {

        uint8_t count = 0;
        char* current = line;

        while (count < maxFields && current != nullptr) {

            fields[count++] = current;

            char* separator = strchr(current, ',');

            if (separator == nullptr)
                break;

            *separator = '\0';
            current = separator + 1;
        }

        if (count > 0) {

            char* checksum = strchr(fields[count - 1], '*');

            if (checksum != nullptr)
                *checksum = '\0';
        }

        return count;
    }

    // ------------------------------------------------
    // Procesamiento NMEA
    // ------------------------------------------------

    bool parseSentence(char* line) {

        if (!validChecksum(line))
            return false;

        char* fields[24];

        uint8_t count = splitFields(
            line + 1,
            fields,
            24
        );

        if (count == 0)
            return false;

        const char* type = fields[0];

        bool isGGA =
            strcmp(type, "GPGGA") == 0 ||
            strcmp(type, "GNGGA") == 0;

        bool isRMC =
            strcmp(type, "GPRMC") == 0 ||
            strcmp(type, "GNRMC") == 0;

        bool isGSA =
            strcmp(type, "GPGSA") == 0 ||
            strcmp(type, "GNGSA") == 0;

        bool isGSV =
            strcmp(type, "GPGSV") == 0 ||
            strcmp(type, "GNGSV") == 0;

        // --------------------------------------------
        // GGA: posicion y satelites utilizados
        // --------------------------------------------

        if (isGGA && count >= 10) {

            fixQualityValue =
                static_cast<uint8_t>(atoi(fields[6]));

            satellitesValue =
                static_cast<uint8_t>(atoi(fields[7]));

            hdopValue = atof(fields[8]);

            if (fixQualityValue == 0) {

                hasValidFix = false;

                latitudeValue = 0;
                longitudeValue = 0;
                altitudeValue = 0;

                return true;
            }

            latitudeValue =
                coordinateToDecimal(fields[2], fields[3]);

            longitudeValue =
                coordinateToDecimal(fields[4], fields[5]);

            altitudeValue = atof(fields[9]);

            hasValidFix = true;
            lastFixAt = millis();

            return true;
        }

        // --------------------------------------------
        // RMC: velocidad, rumbo, fecha y posicion
        // --------------------------------------------

        if (isRMC && count >= 10) {

            if (fields[2][0] != 'A') {

                hasValidFix = false;

                return true;
            }

            latitudeValue =
                coordinateToDecimal(fields[3], fields[4]);

            longitudeValue =
                coordinateToDecimal(fields[5], fields[6]);

            speedKnotsValue = atof(fields[7]);

            speedKmhValue =
                speedKnotsValue * 1.852f;

            courseValue = atof(fields[8]);

            strncpy(
                dateValue,
                fields[9],
                sizeof(dateValue) - 1
            );

            dateValue[6] = '\0';

            if (count > 1) {

                strncpy(
                    timeValue,
                    fields[1],
                    sizeof(timeValue) - 1
                );

                timeValue[10] = '\0';
            }

            hasValidFix = true;
            lastFixAt = millis();

            return true;
        }

        // --------------------------------------------
        // GSA: calidad geometrica
        // --------------------------------------------

        if (isGSA && count >= 18) {

            fixTypeValue =
                static_cast<uint8_t>(atoi(fields[2]));

            pdopValue = atof(fields[15]);
            hdopValue = atof(fields[16]);
            vdopValue = atof(fields[17]);

            return true;
        }

        // --------------------------------------------
        // GSV: satelites visibles
        // --------------------------------------------

        if (isGSV && count >= 4) {

            satellitesVisibleValue =
                static_cast<uint8_t>(atoi(fields[3]));

            return true;
        }

        return false;
    }

    // ------------------------------------------------
    // Lectura de caracteres
    // ------------------------------------------------

    bool processCharacter(char value) {

        if (value == '$') {
            sentenceLength = 0;
        }

        if (sentenceLength >= sizeof(sentence) - 1) {

            sentenceLength = 0;

            return false;
        }

        sentence[sentenceLength++] = value;

        if (value != '\n')
            return false;

        sentence[sentenceLength - 1] = '\0';

        if (debugEnabled) {

            Serial.print("[NMEA] ");
            Serial.println(sentence);
        }

        bool parsed = parseSentence(sentence);

        sentenceLength = 0;

        return parsed;
    }

public:

    // ------------------------------------------------
    // Constructor
    // ------------------------------------------------

    explicit GYGPS6MV2(
        HardwareSerial& serialPort,
        unsigned long baud = 9600
    )
        : serial(serialPort),
          baudRate(baud),
          lastFixAt(0),
          sentenceLength(0),
          initialized(false),
          hasValidFix(false),
          debugEnabled(false),
          latitudeValue(0),
          longitudeValue(0),
          altitudeValue(0),
          hdopValue(127),
          vdopValue(127),
          pdopValue(127),
          speedKnotsValue(0),
          speedKmhValue(0),
          courseValue(0),
          satellitesValue(0),
          satellitesVisibleValue(0),
          fixQualityValue(0),
          fixTypeValue(1) {

        dateValue[0] = '\0';
        timeValue[0] = '\0';
    }

    GYGPS6MV2(const GYGPS6MV2&) = delete;
    GYGPS6MV2& operator=(const GYGPS6MV2&) = delete;

    // ------------------------------------------------
    // Inicializacion
    // ------------------------------------------------

    bool begin(int8_t rxPin, int8_t txPin) {

        serial.begin(
            baudRate,
            SERIAL_8N1,
            rxPin,
            txPin
        );

        sentenceLength = 0;

        initialized = true;

        return true;
    }

    // ------------------------------------------------
    // Actualizacion
    // ------------------------------------------------

    bool update() {

        if (!initialized)
            return false;

        bool parsed = false;

        while (serial.available() > 0) {

            if (
                processCharacter(
                    static_cast<char>(serial.read())
                )
            ) {
                parsed = true;
            }
        }

        return parsed;
    }

    // ------------------------------------------------
    // Estado
    // ------------------------------------------------

    bool hasFix() const {

        return hasValidFix &&
            lastFixAt != 0 &&
            millis() - lastFixAt < 3000;
    }

    unsigned long lastFixMillis() const {
        return lastFixAt;
    }

    void setDebug(bool enabled) {
        debugEnabled = enabled;
    }

    // ------------------------------------------------
    // Posicion
    // ------------------------------------------------

    double latitude() const {
        return latitudeValue;
    }

    double longitude() const {
        return longitudeValue;
    }

    double altitude() const {
        return altitudeValue;
    }

    // ------------------------------------------------
    // Satelites
    // ------------------------------------------------

    uint8_t satellites() const {
        return satellitesValue;
    }

    uint8_t satellitesVisible() const {
        return satellitesVisibleValue;
    }

    uint8_t fixQuality() const {
        return fixQualityValue;
    }

    uint8_t fixType() const {
        return fixTypeValue;
    }

    // ------------------------------------------------
    // Precision
    // ------------------------------------------------

    float hdop() const {
        return hdopValue;
    }

    float vdop() const {
        return vdopValue;
    }

    float pdop() const {
        return pdopValue;
    }

    // ------------------------------------------------
    // Movimiento
    // ------------------------------------------------

    float speedKnots() const {
        return speedKnotsValue;
    }

    float speedKmh() const {
        return speedKmhValue;
    }

    float course() const {
        return courseValue;
    }

    // ------------------------------------------------
    // Fecha y hora
    // ------------------------------------------------

    const char* date() const {
        return dateValue;
    }

    const char* time() const {
        return timeValue;
    }
};

#endif
