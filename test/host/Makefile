# Host unit tests for the BBRemotes core (macOS, Linux, Windows). No radio, no sockets: see test_main.cpp.
#   make check      build and run the tests (with AddressSanitizer and UBSan; not on Windows, where MinGW has neither)
LIB      := ../../src
HOST     := ../../host
BUILD    := build
CXX      ?= c++
include $(HOST)/platform.mk
CXXFLAGS := -std=gnu++17 -g -O1 -Wall -Wno-unused -MMD -MP -DBBR_HOST=1 -I$(HOST)/include -I$(LIB) $(PLATFORM_CXXFLAGS)
LDFLAGS  += $(PLATFORM_LDFLAGS)
ifneq ($(PLATFORM),windows)
CXXFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer
LDFLAGS  += -fsanitize=address,undefined
endif

# The whole library, with the BLE backend that does nothing
LIBSRC   := $(shell find $(LIB) -name '*.cpp') $(HOST)/arduino_host.cpp $(HOST)/ble_none.cpp
LIBOBJ   := $(patsubst ../../%.cpp,$(BUILD)/%.o,$(LIBSRC))

all: $(BUILD)/bbr_tests

$(BUILD)/%.o: ../../%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_main.o: test_main.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/bbr_tests: $(BUILD)/test_main.o $(LIBOBJ)
	$(CXX) $^ $(LDFLAGS) -o $@

check: $(BUILD)/bbr_tests
	./$(BUILD)/bbr_tests

clean:
	rm -rf $(BUILD)

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)

.PHONY: all check clean
