// Pocket Control Deck firmware entry point.
// All logic lives in modules; see docs/ARCHITECTURE.md.
#include <Arduino.h>

#include "app/App.h"

void setup() { pcd::App::instance().setup(); }

void loop() { pcd::App::instance().loop(); }
