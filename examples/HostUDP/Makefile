# Builds BBRemotes and the UDP examples for the PC (macOS, Linux). No Arduino, no hardware.
#   make            build udp_rx and udp_tx
#   make check      an unpaired sender must be ignored; a receiver and a transmitter for a few seconds;
#                   the receiver, restarted, must still know the transmitter
#   make SAN=1      build with AddressSanitizer and UBSan
LIB      := ../../src
HOST     := ../../host
BUILD    := build
CXX      ?= c++
CXXFLAGS := -std=gnu++17 -g -O1 -Wall -Wno-unused -MMD -MP -DBBR_HOST=1 -I$(HOST)/include -I$(LIB)
ifeq ($(SAN),1)
CXXFLAGS += -fsanitize=address,undefined -fno-omit-frame-pointer
LDFLAGS  += -fsanitize=address,undefined
endif

LIBSRC   := $(shell find $(LIB) -name '*.cpp') $(HOST)/arduino_host.cpp
LIBOBJ   := $(patsubst ../../%.cpp,$(BUILD)/%.o,$(LIBSRC))

all: udp_rx udp_tx udp_simbridge sat_rx

$(BUILD)/%.o: ../../%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/examples/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

udp_rx: $(BUILD)/examples/udp_rx.o $(LIBOBJ)
	$(CXX) $(LDFLAGS) $^ -o $@

udp_tx: $(BUILD)/examples/udp_tx.o $(LIBOBJ)
	$(CXX) $(LDFLAGS) $^ -o $@

udp_simbridge: $(BUILD)/examples/udp_simbridge.o $(LIBOBJ)
	$(CXX) $(LDFLAGS) $^ -o $@

sat_rx: $(BUILD)/examples/sat_rx.o $(LIBOBJ)
	$(CXX) $(LDFLAGS) $^ -o $@

check: udp_rx udp_tx
	@rm -f udp_rx_CheckRx_state.bin; BBR_UDP_PORT=7731 ./udp_rx CheckRx 4 > $(BUILD)/rx0.log 2>&1 & rxpid=$$!; \
	BBR_UDP_PORT=7732 BBR_UNPAIRED=1 ./udp_tx CheckRx 3 > $(BUILD)/tx0.log 2>&1; wait $$rxpid; rx=$$?; \
	grep -hE "unpaired|Ignoring|Rejecting|RX done" $(BUILD)/tx0.log $(BUILD)/rx0.log; \
	if [ $$rx -ne 2 ] || grep -q "RX from" $(BUILD)/rx0.log; then echo "check FAILED: the receiver accepted an unpaired sender"; exit 1; fi
	@rm -f udp_rx_CheckRx_state.bin; BBR_UDP_PORT=7731 ./udp_rx CheckRx 6 > $(BUILD)/rx.log 2>&1 & rxpid=$$!; \
	BBR_UDP_PORT=7732 BBR_INVERT_VEL=1 ./udp_tx CheckRx 4 > $(BUILD)/tx.log 2>&1; tx=$$?; wait $$rxpid; rx=$$?; \
	grep -hE "paired|RX from|telemetry|done" $(BUILD)/rx.log $(BUILD)/tx.log; \
	if [ $$tx -eq 0 ] && [ $$rx -eq 0 ]; then echo "check PASSED"; else echo "check FAILED (tx $$tx, rx $$rx)"; exit 1; fi
	@# Pairing and the changed mix survive a restart: a receiver started again accepts the same transmitter
	@# without pairing, with vel still inverted
	@BBR_UDP_PORT=7731 ./udp_rx CheckRx 4 > $(BUILD)/rx2.log 2>&1 & rxpid=$$!; \
	BBR_UDP_PORT=7732 BBR_UNPAIRED=1 ./udp_tx CheckRx 3 > $(BUILD)/tx2.log 2>&1; wait $$rxpid; \
	grep -hE "Still paired|vel mix|RX done" $(BUILD)/rx2.log; \
	if ! grep -q "RX from" $(BUILD)/rx2.log; then echo "check FAILED: pairing not kept across a restart"; exit 1; fi; \
	if ! grep -q "vel mix: axis 1, inverted" $(BUILD)/rx2.log; then echo "check FAILED: mix not kept across a restart"; exit 1; fi; \
	echo "check PASSED"
	@rm -f udp_rx_CheckRx_state.bin

clean:
	rm -rf $(BUILD) udp_rx udp_tx udp_simbridge sat_rx

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)

.PHONY: all check clean
