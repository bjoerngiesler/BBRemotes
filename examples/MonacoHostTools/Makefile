# Builds BBRemotes and the Monaco host tools for the PC (macOS, Linux). No Arduino needed.
#   make            build monaco_rx, monaco_tx and monaco_simbridge
#   make check      an unpaired sender must be ignored; a receiver and a transmitter for a few seconds;
#                   the receiver, restarted, must still know the transmitter
#   make SAN=1      build with AddressSanitizer and UBSan
LIB      := ../../src
HOST     := ../../host
BUILD    := build
CXX      ?= c++
CXXFLAGS := -std=gnu++17 -g -O1 -Wall -Wno-unused -MMD -MP -DBBR_HOST=1 -I$(HOST)/include -I$(LIB)
ifeq ($(STATIC),1)
LDFLAGS  += -static-libstdc++ -static-libgcc   # release builds: run without the build machine's C++ runtime
endif
ifeq ($(SAN),1)
CXXFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer
LDFLAGS  += -fsanitize=address,undefined
endif

LIBSRC   := $(shell find $(LIB) -name '*.cpp') $(HOST)/arduino_host.cpp
LIBOBJ   := $(patsubst ../../%.cpp,$(BUILD)/%.o,$(LIBSRC))
# Bluetooth LE backend: CoreBluetooth on macOS (with the Info.plist it needs), BlueZ on Linux (needs libsystemd:
# dnf install systemd-devel / apt install libsystemd-dev), else none. "make BLE=0": without BLE
ifeq ($(shell uname),Darwin)
LIBOBJ   += $(BUILD)/host/ble_macos.o
LDFLAGS  += -framework CoreBluetooth -framework Foundation -Wl,-sectcreate,__TEXT,__info_plist,$(HOST)/Info.plist
else ifeq ($(BLE)$(shell pkg-config --exists libsystemd && echo yes),yes)
LIBOBJ   += $(BUILD)/host/ble_bluez.o
CXXFLAGS += $(shell pkg-config --cflags libsystemd)
LDFLAGS  += $(shell pkg-config --libs libsystemd)
else
LIBOBJ   += $(BUILD)/host/ble_none.o
endif

all: monaco_rx monaco_tx monaco_simbridge

$(BUILD)/%.o: ../../%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/%.o: ../../%.mm
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -fobjc-arc -c $< -o $@

$(BUILD)/examples/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

monaco_rx: $(BUILD)/examples/monaco_rx.o $(LIBOBJ)
	$(CXX) $^ $(LDFLAGS) -o $@

monaco_tx: $(BUILD)/examples/monaco_tx.o $(LIBOBJ)
	$(CXX) $^ $(LDFLAGS) -o $@

monaco_simbridge: $(BUILD)/examples/monaco_simbridge.o $(LIBOBJ)
	$(CXX) $^ $(LDFLAGS) -o $@

check: monaco_rx monaco_tx
	@rm -f monaco_rx_CheckRx_udp_state.bin; BBR_UDP_PORT=7731 ./monaco_rx CheckRx 4 > $(BUILD)/rx0.log 2>&1 & rxpid=$$!; \
	BBR_UDP_PORT=7732 BBR_UNPAIRED=1 ./monaco_tx CheckRx 3 > $(BUILD)/tx0.log 2>&1; wait $$rxpid; rx=$$?; \
	grep -hE "unpaired|Ignoring|Rejecting|RX done" $(BUILD)/tx0.log $(BUILD)/rx0.log; \
	if [ $$rx -ne 2 ] || grep -q "RX from" $(BUILD)/rx0.log; then echo "check FAILED: the receiver accepted an unpaired sender"; exit 1; fi
	@rm -f monaco_rx_CheckRx_udp_state.bin; BBR_UDP_PORT=7731 ./monaco_rx CheckRx 6 > $(BUILD)/rx.log 2>&1 & rxpid=$$!; \
	BBR_UDP_PORT=7732 BBR_INVERT_VEL=1 ./monaco_tx CheckRx 4 > $(BUILD)/tx.log 2>&1; tx=$$?; wait $$rxpid; rx=$$?; \
	grep -hE "paired|RX from|telemetry|done" $(BUILD)/rx.log $(BUILD)/tx.log; \
	if [ $$tx -eq 0 ] && [ $$rx -eq 0 ]; then echo "check PASSED"; else echo "check FAILED (tx $$tx, rx $$rx)"; exit 1; fi
	@# Extended telemetry: model and channel list, stream of complete frames with plausible values
	@rm -f monaco_rx_TelRx_udp_state.bin; BBR_UDP_PORT=7733 ./monaco_rx TelRx 7 > $(BUILD)/rxt.log 2>&1 & rxpid=$$!; \
	BBR_UDP_PORT=7734 BBR_TELEM=1 ./monaco_tx TelRx 5 > $(BUILD)/txt.log 2>&1; tx=$$?; wait $$rxpid; \
	grep -hE "TX model|telemetry channels|telemetry stream|Telemetry stream" $(BUILD)/txt.log $(BUILD)/rxt.log; \
	if [ $$tx -eq 0 ]; then echo "telemetry check PASSED"; else echo "telemetry check FAILED (tx $$tx)"; exit 1; fi
	@# Pairing and the changed mix survive a restart: a receiver started again accepts the same transmitter
	@# without pairing, with vel still inverted
	@BBR_UDP_PORT=7731 ./monaco_rx CheckRx 4 > $(BUILD)/rx2.log 2>&1 & rxpid=$$!; \
	BBR_UDP_PORT=7732 BBR_UNPAIRED=1 ./monaco_tx CheckRx 3 > $(BUILD)/tx2.log 2>&1; wait $$rxpid; \
	grep -hE "Still paired|vel mix|RX done" $(BUILD)/rx2.log; \
	if ! grep -q "RX from" $(BUILD)/rx2.log; then echo "check FAILED: pairing not kept across a restart"; exit 1; fi; \
	if ! grep -q "vel mix: axis 1, inverted" $(BUILD)/rx2.log; then echo "check FAILED: mix not kept across a restart"; exit 1; fi; \
	echo "check PASSED"
	@rm -f monaco_rx_CheckRx_udp_state.bin

clean:
	rm -rf $(BUILD) monaco_rx monaco_tx monaco_simbridge

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)

.PHONY: all check clean
