# Host-side unit tests for lib/pcd_core (Linux/macOS). Windows: use CMakeLists.txt
# or tools/run_tests.ps1.
#   make            build and run
#   make golden     regenerate test/web/layout_golden.json
ROOT := $(abspath ../..)
ARDUINOJSON ?= $(firstword $(wildcard $(ROOT)/.pio/libdeps/core2/ArduinoJson/src) $(ROOT)/test/native/third_party/ArduinoJson/src)
CXX ?= c++
CXXFLAGS ?= -std=c++17 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-maybe-uninitialized
SAN ?= -fsanitize=address,undefined -fno-omit-frame-pointer
SRC := $(wildcard $(ROOT)/lib/pcd_core/src/pcd/*.cpp) $(wildcard tests/*.cpp) test_main.cpp
BUILD := build

all: run

$(ARDUINOJSON):
	git clone --depth 1 -b v7.4.3 https://github.com/bblanchon/ArduinoJson.git $(ROOT)/test/native/third_party/ArduinoJson

$(BUILD)/pcd_tests: $(SRC) $(wildcard $(ROOT)/lib/pcd_core/src/pcd/*.h) pcd_test.h | $(ARDUINOJSON)
	mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(SAN) -DPCD_REPO_ROOT='"$(ROOT)"' -I$(ROOT)/lib/pcd_core/src -I$(ARDUINOJSON) -I. $(SRC) -o $@ -lpthread

run: $(BUILD)/pcd_tests
	./$(BUILD)/pcd_tests

golden: $(BUILD)/pcd_tests
	PCD_WRITE_GOLDEN=1 ./$(BUILD)/pcd_tests layout

clean:
	rm -rf $(BUILD)

.PHONY: all run golden clean
