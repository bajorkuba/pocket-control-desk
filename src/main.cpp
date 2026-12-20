// Pocket Control Deck firmware entry point.
// All logic lives in modules; see docs/ARCHITECTURE.md.
#include <Arduino.h>
#include <esp_heap_caps.h>

#include "app/App.h"

void setup() {
  // The framework keeps every allocation of up to 4 KB in internal RAM and
  // reserves none of it for Wi-Fi/TCP. The deck's own data (configuration,
  // entity states, JSON, strings) then fills and fragments the memory the
  // network stack needs for new connections (seen on hardware: 50 KB free but
  // no block above 5.6 KB, Home Assistant never connected). Send everything
  // above 64 bytes to the 8 MB PSRAM instead. Wi-Fi, lwIP, task stacks and DMA
  // buffers allocate internal memory explicitly and are not affected.
  if (psramFound()) heap_caps_malloc_extmem_enable(64);
  pcd::App::instance().setup();
}

void loop() { pcd::App::instance().loop(); }
