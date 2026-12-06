# Monaco Deck -- builds on macOS and Linux (SDL3 required: brew install sdl3 / dnf install SDL3-devel).
#   make            build monaco_deck
#   make STATIC=1   release build for Linux: SDL3 and the C++ runtime linked in
#   make check      headless test: transmitter -> monaco_rx over loopback, including changing a mapping and
#                   parameters (needs ../../examples/MonacoHostTools)
#   make clean
APP      := monaco_deck
LIB      := ../../src
HOST     := ../../host
IMGUI    := third_party/imgui
BUILD    := build
CXX      ?= c++

SDL_CFLAGS := $(shell pkg-config --cflags sdl3 2>/dev/null || (test -d /opt/homebrew/include/SDL3 && echo -I/opt/homebrew/include) || (test -d /usr/local/include/SDL3 && echo -I/usr/local/include))
SDL_LIBS   := $(shell pkg-config --libs sdl3 2>/dev/null || (test -d /opt/homebrew/lib && echo -L/opt/homebrew/lib -Wl,-rpath,/opt/homebrew/lib -lSDL3) || echo -lSDL3)
# STATIC=1 (release builds, Linux): SDL3 and the C++ runtime linked in -- the binary then only needs glibc (and
# libsystemd for Bluetooth), so one build runs on Bazzite, SteamOS and other distributions.
ifeq ($(STATIC),1)
SDL_LIBS   := $(shell pkg-config --static --libs sdl3)
LDFLAGS    += -static-libstdc++ -static-libgcc
endif

# 32-bit draw list indices: the droid model alone has more vertices than 16 bits can address
CXXFLAGS := -std=gnu++17 -O2 -g -Wall -Wno-unused -MMD -MP -DBBR_HOST=1 '-DImDrawIdx=unsigned int' -I$(HOST)/include -I$(LIB) -I$(IMGUI) -I$(IMGUI)/backends -Isrc -I$(BUILD)/gen $(SDL_CFLAGS)
LDFLAGS  += $(SDL_LIBS) -lpthread

LIBSRC   := $(shell find $(LIB) -name '*.cpp') $(HOST)/arduino_host.cpp
IMGUISRC := $(IMGUI)/imgui.cpp $(IMGUI)/imgui_draw.cpp $(IMGUI)/imgui_tables.cpp $(IMGUI)/imgui_widgets.cpp \
            $(IMGUI)/backends/imgui_impl_sdl3.cpp $(IMGUI)/backends/imgui_impl_sdlrenderer3.cpp
APPSRC   := src/main.cpp src/Link.cpp src/DroidView.cpp src/UrdfModel.cpp src/ModelAnimator.cpp src/TelemetryPlayback.cpp src/SettingsUI.cpp src/Setups.cpp src/About.cpp
OBJ      := $(patsubst ../../%.cpp,$(BUILD)/bbr/%.o,$(LIBSRC)) $(patsubst %.cpp,$(BUILD)/%.o,$(IMGUISRC) $(APPSRC))
# Bluetooth LE backend: CoreBluetooth on macOS (with the Info.plist it needs), BlueZ on Linux (needs libsystemd:
# dnf install systemd-devel / apt install libsystemd-dev), else none. "make BLE=0": without BLE
ifeq ($(shell uname),Darwin)
OBJ      += $(BUILD)/bbr/host/ble_macos.o
LDFLAGS  += -framework CoreBluetooth -framework Foundation -Wl,-sectcreate,__TEXT,__info_plist,$(HOST)/Info.plist
else ifeq ($(BLE)$(shell pkg-config --exists libsystemd && echo yes),yes)
OBJ      += $(BUILD)/bbr/host/ble_bluez.o
CXXFLAGS += $(shell pkg-config --cflags libsystemd)
LDFLAGS  += $(shell pkg-config --libs libsystemd)
else
OBJ      += $(BUILD)/bbr/host/ble_none.o
endif

all: $(APP)

# Objects depend on this Makefile: changed flags (e.g. ImDrawIdx) must rebuild everything
$(BUILD)/bbr/%.o: ../../%.cpp Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -w -c $< -o $@

$(BUILD)/bbr/%.o: ../../%.mm Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -fobjc-arc -w -c $< -o $@

$(BUILD)/third_party/%.o: third_party/%.cpp Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -w -c $< -o $@

$(BUILD)/src/%.o: src/%.cpp Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

# Generated headers: the logos (assets/*.png as byte arrays) and the version. version.h is replaced only when
# the version changes, so About.cpp is compiled again exactly then.
GEN_VERSION := $(shell git describe --tags --always --dirty 2>/dev/null || echo unknown)
$(BUILD)/gen/logos.h: assets/bavarian_builders_logo.png assets/ddc_logo.png Makefile
	@mkdir -p $(dir $@)
	@( echo "static const unsigned char logo_bb[] = {"; xxd -i < assets/bavarian_builders_logo.png; echo "};"; \
	   echo "static const unsigned logo_bb_len = sizeof(logo_bb);"; \
	   echo "static const unsigned char logo_ddc[] = {"; xxd -i < assets/ddc_logo.png; echo "};"; \
	   echo "static const unsigned logo_ddc_len = sizeof(logo_ddc);" ) > $@
$(BUILD)/gen/version.h: FORCE
	@mkdir -p $(dir $@)
	@printf '#define MONACO_VERSION "%s"\n#define MONACO_BUILD_DATE "%s"\n' "$(GEN_VERSION)" "$$(date -u +%Y-%m-%d)" > $(BUILD)/gen/version.new
	@cmp -s $(BUILD)/gen/version.new $@ || cp $(BUILD)/gen/version.new $@
$(BUILD)/src/About.o: $(BUILD)/gen/logos.h $(BUILD)/gen/version.h
$(BUILD)/src/main.o: $(BUILD)/gen/version.h

$(APP): $(OBJ)
	$(CXX) $^ $(LDFLAGS) -o $@

check: $(APP)
	@$(MAKE) -s -C ../../examples/MonacoHostTools monaco_rx
	@rm -f $(BUILD)/monaco_rx_TxCheck_*.par $(BUILD)/monaco_rx_TxCheck_udp_state.bin; (cd $(BUILD) && ../../../examples/MonacoHostTools/monaco_rx --password check-password TxCheck 9 > rx.log 2>&1) & rxpid=$$!; \
	BBR_UDP_IF=127.0.0.1 ./$(APP) --headless --loopback --password check-password --pair TxCheck --config-test --seconds 4 > $(BUILD)/tx.log 2>&1; tx=$$?; wait $$rxpid; rx=$$?; \
	grep -hE "Paired|^  |config test|RX from|done|telemetry" $(BUILD)/tx.log $(BUILD)/rx.log | head -24; \
	if [ $$tx -eq 0 ] && [ $$rx -eq 0 ]; then echo "check PASSED"; else echo "check FAILED (tx $$tx, rx $$rx)"; exit 1; fi

clean:
	rm -rf $(BUILD) $(APP)

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)

.PHONY: all check clean FORCE
FORCE:
