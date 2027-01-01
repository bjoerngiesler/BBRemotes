# Builds BBRemotes and the Monaco host tools for the PC (macOS, Linux, Windows with MSYS2 MinGW). No Arduino needed.
#   make            build monaco_rx, monaco_tx and monaco_simbridge
#   make check      an unpaired sender must be ignored; a receiver and a transmitter for a few seconds;
#                   the receiver, restarted, must still know the transmitter
#   make SAN=1      build with AddressSanitizer and UBSan
LIB      := ../../src
HOST     := ../../host
BUILD    := build
CXX      ?= c++
include $(HOST)/platform.mk
CXXFLAGS := -std=gnu++17 -g -O1 -Wall -Wno-unused -MMD -MP -DBBR_HOST=1 -I$(HOST)/include -I$(LIB) $(PLATFORM_CXXFLAGS)
LDFLAGS  += $(STATIC_LDFLAGS) $(PLATFORM_LDFLAGS)   # STATIC=1, release builds: run without the build machine's C++ runtime
ifeq ($(SAN),1)
CXXFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer
LDFLAGS  += -fsanitize=address,undefined
endif

LIBSRC   := $(shell find $(LIB) -name '*.cpp') $(HOST)/arduino_host.cpp
LIBOBJ   := $(patsubst ../../%.cpp,$(BUILD)/%.o,$(LIBSRC))
# Bluetooth LE backend (host/platform.mk): CoreBluetooth on macOS, BlueZ on Linux, none on Windows; "make BLE=0": none
LIBOBJ   += $(BUILD)/host/$(BLE_OBJ)
CXXFLAGS += $(BLE_CXXFLAGS)
LDFLAGS  += $(BLE_LDFLAGS)

TOOLS    := monaco_rx monaco_tx monaco_simbridge
all: $(addsuffix $(EXE),$(TOOLS))
ifneq ($(EXE),)
$(TOOLS): %: %$(EXE)   # "make monaco_rx" on Windows too
.PHONY: $(TOOLS)
endif

$(BUILD)/%.o: ../../%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/%.o: ../../%.mm
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -fobjc-arc -c $< -o $@

$(BUILD)/examples/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

monaco_rx$(EXE): $(BUILD)/examples/monaco_rx.o $(LIBOBJ)
	$(CXX) $^ $(LDFLAGS) -o $@

monaco_tx$(EXE): $(BUILD)/examples/monaco_tx.o $(LIBOBJ)
	$(CXX) $^ $(LDFLAGS) -o $@

monaco_simbridge$(EXE): $(BUILD)/examples/monaco_simbridge.o $(LIBOBJ)
	$(CXX) $^ $(LDFLAGS) -o $@

# monaco_rx through MUDPProtocol's WiFiNINA path (MKR WiFi 1010, Nano 33 IoT), with the WiFiNINA stand-in in
# ../../test/host/nina: the whole library once more, into build/nina, because the switch changes the class layout
NINAFLAGS := -DBBR_UDP_WIFININA=1 -I../../test/host/nina
NINAOBJ  := $(patsubst $(BUILD)/%,$(BUILD)/nina/%,$(LIBOBJ))
$(BUILD)/nina/%.o: ../../%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(NINAFLAGS) -c $< -o $@
$(BUILD)/nina/%.o: ../../%.mm
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(NINAFLAGS) -fobjc-arc -c $< -o $@
$(BUILD)/nina/examples/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(NINAFLAGS) -c $< -o $@
monaco_rx_nina$(EXE): $(BUILD)/nina/examples/monaco_rx.o $(NINAOBJ)
	$(CXX) $^ $(LDFLAGS) -o $@

# The WiFiNINA receiver pairs with a normal transmitter, gets its control packets and sends telemetry back
check-nina: export BBR_PASSWORD = check-password
check-nina: export BBR_UDP_IF = 127.0.0.1
check-nina: monaco_rx_nina$(EXE) monaco_tx$(EXE)
	@rm -f monaco_rx_nina_NinaRx_udp_state.bin monaco_rx_NinaRx_udp_state.bin; ./monaco_rx_nina NinaRx 6 > $(BUILD)/rxn.log 2>&1 & rxpid=$$!; \
	BBR_UDP_PORT=7742 BBR_TELEM=1 ./monaco_tx NinaRx 4 > $(BUILD)/txn.log 2>&1; tx=$$?; wait $$rxpid; rx=$$?; \
	grep -hE "UDP: node|paired|RX from|telemetry|done" $(BUILD)/rxn.log $(BUILD)/txn.log; \
	if [ $$tx -eq 0 ] && [ $$rx -eq 0 ] && grep -q "RX from" $(BUILD)/rxn.log; then echo "WiFiNINA check PASSED"; \
	else echo "WiFiNINA check FAILED (tx $$tx, rx $$rx)"; exit 1; fi
	@rm -f monaco_rx_nina_NinaRx_udp_state.bin monaco_rx_NinaRx_udp_state.bin

# All nodes of the check share one password (pairing needs one; Transport.h reads BBR_PASSWORD)
check: export BBR_PASSWORD = check-password
check: export BBR_UDP_IF = 127.0.0.1   # loopback: independent of the machine's network (CI runners)
check: monaco_rx$(EXE) monaco_tx$(EXE)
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
	@# Failsafe and arming: a transmitter drives, then stops -- the timeout sets vel and turn to neutral. A
	@# transmitter that comes back with the stick deflected doesn't move vel until the stick was centered.
	@rm -f monaco_rx_FsRx_udp_state.bin; BBR_UDP_PORT=7735 BBR_ARM_CHECK=1 ./monaco_rx FsRx 10 > $(BUILD)/rxf.log 2>&1 & rxpid=$$!; \
	BBR_UDP_PORT=7736 ./monaco_tx FsRx 3 > $(BUILD)/txf1.log 2>&1; sleep 1; \
	BBR_UDP_PORT=7736 BBR_DEFLECT=1 ./monaco_tx FsRx 5 > $(BUILD)/txf2.log 2>&1; wait $$rxpid; \
	grep -hE "timeout|armed|arm check" $(BUILD)/rxf.log; \
	if grep "RX timeout" $(BUILD)/rxf.log | grep -qv "vel=0.000 turn=0.000"; then echo "failsafe check FAILED: inputs not neutral on timeout"; exit 1; fi; \
	if [ $$(grep -c 'Input "vel" armed' $(BUILD)/rxf.log) -lt 2 ]; then echo "failsafe check FAILED: vel not re-armed"; exit 1; fi; \
	if ! grep -qE "arm check: [1-9][0-9]+ packets while vel was disarmed, 0 with" $(BUILD)/rxf.log; then echo "failsafe check FAILED: vel moved while disarmed"; exit 1; fi; \
	echo "failsafe check PASSED"
	@rm -f monaco_rx_FsRx_udp_state.bin
	@# E-stop: the transmitter sets it while driving; the receiver latches, vel goes to 0 and stays there
	@rm -f monaco_rx_EsRx_udp_state.bin; BBR_UDP_PORT=7737 ./monaco_rx EsRx 8 > $(BUILD)/rxe.log 2>&1 & rxpid=$$!; \
	BBR_UDP_PORT=7738 BBR_ESTOP=1 ./monaco_tx EsRx 6 > $(BUILD)/txe.log 2>&1; wait $$rxpid; \
	grep -hE "E-stop|E-STOP" $(BUILD)/txe.log $(BUILD)/rxe.log; \
	if ! grep -q "RX E-stop: vel=0.000" $(BUILD)/rxe.log; then echo "estop check FAILED: no E-stop, or inputs not at failsafe"; exit 1; fi; \
	if ! grep -q "still latched at the end, max |vel| after it 0.00" $(BUILD)/rxe.log; then echo "estop check FAILED: not latched, or vel moved"; exit 1; fi; \
	echo "estop check PASSED"
	@rm -f monaco_rx_EsRx_udp_state.bin
	@# Actions over UDP: the transmitter lists them and fires them; the receiver runs them, and stops the hold
	@# that isn't renewed
	@rm -f monaco_rx_AcRx_udp_state.bin; BBR_UDP_PORT=7739 ./monaco_rx AcRx 7 > $(BUILD)/rxa.log 2>&1 & rxpid=$$!; \
	BBR_UDP_PORT=7740 BBR_ACTIONS=1 ./monaco_tx AcRx 5 > $(BUILD)/txa.log 2>&1; wait $$rxpid; \
	grep -hE "action|Action" $(BUILD)/txa.log $(BUILD)/rxa.log; \
	for m in "RX action: Wave" "RX action: Door open" "RX action: Extend started" "RX action: Extend stopped"; do \
	  if ! grep -q "$$m" $(BUILD)/rxa.log; then echo "actions check FAILED: no \"$$m\""; exit 1; fi; done; \
	echo "actions check PASSED"
	@rm -f monaco_rx_AcRx_udp_state.bin

clean:
	rm -rf $(BUILD) $(TOOLS) $(addsuffix .exe,$(TOOLS)) monaco_rx_nina monaco_rx_nina.exe

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)

.PHONY: all check check-nina clean
