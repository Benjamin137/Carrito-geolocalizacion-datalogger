#ifndef GPS_H
#define GPS_H

#include "GPSSensor.h"

class GPS : public GPSSensor {
public:
  using GPSSensor::GPSSensor;

  bool hasFix() {
    unsigned long lastUpdate = getLastUpdateTime();
    return hasLocation() && satellites() > 0 && lastUpdate != 0 &&
           millis() - lastUpdate <= 3000;
  }
};

#endif
