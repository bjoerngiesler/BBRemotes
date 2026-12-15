# Monaco Deck -- builds on macOS, Linux and Windows (SDL3 required: brew install sdl3 / dnf install SDL3-devel /
# in an MSYS2 UCRT64 shell: pacman -S mingw-w64-ucrt-x86_64-{gcc,sdl3,pkgconf} make).
#   make            build MonacoDeck (on macOS also "Monaco Deck.app", the app bundle with icon and models; on Windows
#                   MonacoDeck.exe, with the icon)
#   make app        just the app bundle (macOS)
#   make STATIC=1   release build: SDL3 linked in. The BBRemotes library is always a shared library next to the
#                   program (libbbremotes.dylib / .so, bbremotes.dll), the C++ runtime always shared: plugins use
#                   the same ones (doc/plugins.md)
#   make check      headless test: transmitter -> monaco_rx over loopback, including changing a mapping and
#                   parameters, the battery and radio channel status (needs ../MonacoHostTools)
#   make clean
APP      := MonacoDeck
BUNDLE   := Monaco Deck
LIB      := ../../src
HOST     := ../../host
IMGUI    := third_party/imgui
BUILD    := build
CXX      ?= c++
include $(HOST)/platform.mk

SDL_CFLAGS := $(shell pkg-config --cflags sdl3 2>/dev/null || (test -d /opt/homebrew/include/SDL3 && echo -I/opt/homebrew/include) || (test -d /usr/local/include/SDL3 && echo -I/usr/local/include))
SDL_LIBS   := $(shell pkg-config --libs sdl3 2>/dev/null || (test -d /opt/homebrew/lib && echo -L/opt/homebrew/lib -Wl,-rpath,/opt/homebrew/lib -lSDL3) || echo -lSDL3)
# STATIC=1 (release builds): SDL3 linked in. Not the C++ runtime (unlike the host tools): Deck, the BBRemotes
# library and the plugins must share one -- memory allocated on one side is freed on the other, and every
# std::string crosses. On Linux the system's libstdc++ (backward compatible: a build on an older distribution runs
# on SteamOS and Bazzite); on Windows libstdc++-6.dll, libgcc_s_seh-1.dll and libwinpthread-1.dll go next to the
# .exe (the CI package copies them).
ifeq ($(STATIC),1)
SDL_LIBS   := $(shell pkg-config --static --libs sdl3)
endif

# 32-bit draw list indices: the droid model alone has more vertices than 16 bits can address
CXXFLAGS := -std=gnu++17 -O2 -g -Wall -Wno-unused -MMD -MP -DBBR_HOST=1 '-DImDrawIdx=unsigned int' -I$(HOST)/include -I$(LIB) -I$(IMGUI) -I$(IMGUI)/backends -Isrc -Iplugin -I$(BUILD)/gen $(SDL_CFLAGS) $(PLATFORM_CXXFLAGS)
LDFLAGS  += $(SDL_LIBS) -lpthread $(PLATFORM_LDFLAGS)

LIBSRC   := $(shell find $(LIB) -name '*.cpp') $(HOST)/arduino_host.cpp
IMGUISRC := $(IMGUI)/imgui.cpp $(IMGUI)/imgui_draw.cpp $(IMGUI)/imgui_tables.cpp $(IMGUI)/imgui_widgets.cpp \
            $(IMGUI)/backends/imgui_impl_sdl3.cpp $(IMGUI)/backends/imgui_impl_sdlrenderer3.cpp
APPSRC   := src/main.cpp src/Skin.cpp src/Link.cpp src/DroidView.cpp src/UrdfModel.cpp src/ModelAnimator.cpp src/TelemetryPlayback.cpp src/SettingsUI.cpp src/ChannelsUI.cpp src/Setups.cpp src/Plugins.cpp src/About.cpp src/AppIcon.cpp src/CameraFeed.cpp
OBJ      := $(patsubst %.cpp,$(BUILD)/%.o,$(IMGUISRC) $(APPSRC))
# The BBRemotes library, with the Bluetooth LE backend (host/platform.mk: CoreBluetooth on macOS, BlueZ on Linux,
# none on Windows; "make BLE=0": none), as a shared library: plugins register their protocols in the same
# ProtocolFactory as Deck's own (doc/plugins.md). Every symbol is exported (default visibility; MinGW exports all
# when nothing is marked dllexport).
LIBOBJ   := $(patsubst ../../%.cpp,$(BUILD)/bbr/%.o,$(LIBSRC)) $(BUILD)/bbr/host/$(BLE_OBJ)
CXXFLAGS += $(BLE_CXXFLAGS)
ifeq ($(PLATFORM),macos)
SHLIB    := libbbremotes.dylib
SHLIB_LD := -dynamiclib -install_name @rpath/$(SHLIB)
# next to the program (the build folder), or in the app bundle's Frameworks
APP_RPATH:= -Wl,-rpath,@executable_path -Wl,-rpath,@executable_path/../Frameworks
LINKLIB  := $(SHLIB)
else ifeq ($(PLATFORM),windows)
SHLIB    := bbremotes.dll
SHLIB_LD := -shared -Wl,--out-implib,$(BUILD)/libbbremotes.dll.a
APP_RPATH:=
LINKLIB  := $(BUILD)/libbbremotes.dll.a
else
SHLIB    := libbbremotes.so
SHLIB_LD := -shared -Wl,-soname,$(SHLIB)
APP_RPATH:= '-Wl,-rpath,$$ORIGIN'
LINKLIB  := $(SHLIB)
LIBPIC   := -fPIC
endif
LDFLAGS  += $(BLE_LDFLAGS)
ifeq ($(PLATFORM),linux)
LDFLAGS  += -ldl
endif
# Test plugins (test/plugins, "make check"), built as a plugin author builds one: the header in plugin/, the library's
# headers, linked against the shared library
ifeq ($(PLATFORM),windows)
PLUGEXT  := dll
else ifeq ($(PLATFORM),macos)
PLUGEXT  := dylib
else
PLUGEXT  := so
endif
PLUGDIR  := $(BUILD)/testplugins
TESTPLUGINS := $(PLUGDIR)/hello.$(PLUGEXT) $(PLUGDIR)/udptwo.$(PLUGEXT) $(PLUGDIR)/mismatch.$(PLUGEXT)
PLUGCXX  := -std=gnu++17 -O2 -g -Wall -Wno-unused -DBBR_HOST=1 -fvisibility=hidden $(LIBPIC) -I$(HOST)/include -I$(LIB) -Iplugin $(PLATFORM_CXXFLAGS)
# The example plugin (examples/DeckPlugin), built with Deck: it ships in the app's plugins folder (macOS: in the
# bundle's PlugIns, next to the library in Frameworks), so a package shows that plugins load
EXAMPLEPLUG := $(BUILD)/plugins/example.$(PLUGEXT)
ifeq ($(PLATFORM),macos)
EXAMPLE_RPATH := -Wl,-rpath,@loader_path/../Frameworks
endif
# Windows: a window program (no console window opening with it; output still goes to a file or pipe it is
# redirected to), with the logo as its icon and a manifest (host/windows.manifest: UTF-8 paths)
ifeq ($(PLATFORM),windows)
OBJ      += $(BUILD)/icon.o
LDFLAGS  += -mwindows
endif

all: $(APP)$(EXE) $(EXAMPLEPLUG)

# Objects depend on this Makefile: changed flags (e.g. ImDrawIdx) must rebuild everything
$(BUILD)/bbr/%.o: ../../%.cpp Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(LIBPIC) -w -c $< -o $@

$(BUILD)/bbr/%.o: ../../%.mm Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(LIBPIC) -fobjc-arc -w -c $< -o $@

$(BUILD)/third_party/%.o: third_party/%.cpp Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -w -c $< -o $@

$(BUILD)/src/%.o: src/%.cpp Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

# Generated headers: the logos (assets/*.png as byte arrays) and the version. version.h is replaced only when
# the version changes, so About.cpp is compiled again exactly then. The version is the library's (BBRConfig.h, e.g.
# 1.2.0-pre), the commit says which build of it ("-dirty": with uncommitted changes).
BBR_PRERELEASE := $(shell awk -F'"' '/define BBR_VERSION_PRERELEASE / {print $$2}' $(LIB)/BBRConfig.h)
GEN_VERSION = $(BBR_VERSION)$(if $(BBR_PRERELEASE),-$(BBR_PRERELEASE))
GEN_COMMIT := $(shell git rev-parse --short HEAD 2>/dev/null || echo unknown)$(shell git diff --quiet HEAD -- 2>/dev/null || echo -dirty)
$(BUILD)/gen/logos.h: assets/ddc_logo.png Makefile
	@mkdir -p $(dir $@)
	@( echo "static const unsigned char logo_ddc[] = {"; xxd -i < assets/ddc_logo.png; echo "};"; \
	   echo "static const unsigned logo_ddc_len = sizeof(logo_ddc);" ) > $@
# the Bavarian Builders logo: the About popup and the window icon (AppIcon.cpp, also used by the Simulator)
$(BUILD)/gen/logo_bb.inc: assets/bavarian_builders_logo.png
	@mkdir -p $(dir $@)
	@xxd -i < $< > $@
$(BUILD)/gen/version.h: FORCE
	@mkdir -p $(dir $@)
	@printf '#define MONACO_VERSION "%s"\n#define MONACO_COMMIT "%s"\n#define MONACO_BUILD_DATE "%s"\n' "$(GEN_VERSION)" "$(GEN_COMMIT)" "$$(date -u +%Y-%m-%d)" > $(BUILD)/gen/version.new
	@cmp -s $(BUILD)/gen/version.new $@ || cp $(BUILD)/gen/version.new $@
$(BUILD)/src/About.o: $(BUILD)/gen/logos.h $(BUILD)/gen/version.h
$(BUILD)/src/AppIcon.o: $(BUILD)/gen/logo_bb.inc
$(BUILD)/src/main.o: $(BUILD)/gen/version.h

$(SHLIB): $(LIBOBJ)
	$(CXX) $(SHLIB_LD) $^ $(BLE_LDFLAGS) -lpthread $(PLATFORM_LDFLAGS) -o $@

$(APP)$(EXE): $(OBJ) $(SHLIB)
	$(CXX) $(OBJ) $(LINKLIB) $(APP_RPATH) $(LDFLAGS) -o $@

plugins: $(TESTPLUGINS)
$(PLUGDIR)/%.$(PLUGEXT): test/plugins/%.cpp plugin/MonacoDeckPlugin.h $(SHLIB) Makefile
	@mkdir -p $(PLUGDIR)
	$(CXX) $(PLUGCXX) -shared $< $(LINKLIB) $(PLATFORM_LDFLAGS) -o $@
$(EXAMPLEPLUG): ../../examples/DeckPlugin/ExamplePlugin.cpp plugin/MonacoDeckPlugin.h $(SHLIB) Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(filter-out -g,$(PLUGCXX)) -shared $< $(LINKLIB) $(EXAMPLE_RPATH) $(PLATFORM_LDFLAGS) -o $@   # no -g: no .dSYM in the bundle

$(BUILD)/icon.o: assets/bavarian_builders_logo.ico $(HOST)/windows.manifest
	@mkdir -p $(BUILD)
	@# language neutral, like the default manifest MinGW links in: ld then keeps ours instead of both
	@printf 'LANGUAGE 0, 0\n1 ICON "%s"\n1 24 "%s"\n' $^ > $(BUILD)/icon.rc   # 24: RT_MANIFEST
	$(WINDRES) $(BUILD)/icon.rc -O coff -o $@

# macOS: the app bundle, with the logo as icon and the droid models; rebuilt when the program, a model or the logo
# changes (the stamp, because make can't have a target with a space in its name)
BBR_VERSION := $(shell awk '/define BBR_VERSION_(MAJOR|MINOR|PATCH) / {printf "%s%s", s, $$3; s="."}' $(LIB)/BBRConfig.h)
ifeq ($(PLATFORM),macos)
all: $(BUILD)/bundle.stamp
endif
app: $(BUILD)/bundle.stamp
$(BUILD)/bundle.stamp: $(APP) $(SHLIB) $(EXAMPLEPLUG) ../tools/make_app_bundle.sh assets/bavarian_builders_logo.png $(wildcard ../models/*/*) $(wildcard skins/*/*)
	@rm -rf $(BUILD)/models && mkdir -p $(BUILD)/models
	@for d in ../models/*; do if [ -f $$d/model.urdf ]; then cp -R $$d $(BUILD)/models/; fi; done   # (no trailing / : macOS cp would copy the contents)
	@rm -f $(BUILD)/models/*/*.py
	@rm -rf $(BUILD)/skins && cp -R skins $(BUILD)/skins   # the skins that come with the app (doc/skins.md)
	@../tools/make_app_bundle.sh . "$(BUNDLE)" $(APP) org.bavarianbuilders.MonacoDeck $(BBR_VERSION) assets/bavarian_builders_logo.png \
	    $(SHLIB)=Frameworks/$(SHLIB) $(BUILD)/plugins=PlugIns $(BUILD)/models=Resources/models $(BUILD)/skins=Resources/skins
	@touch $@

check: $(APP)$(EXE) $(TESTPLUGINS) $(EXAMPLEPLUG)
	@# the skins that come with the app: read without a warning
	@for d in skins/*/; do ./$(APP) --skin-check $$d || exit 1; done
	@$(MAKE) -s -C ../MonacoHostTools monaco_rx
	@rm -f $(BUILD)/monaco_rx_TxCheck_*.par $(BUILD)/monaco_rx_TxCheck_udp_state.bin; (cd $(BUILD) && ../../MonacoHostTools/monaco_rx --password check-password --battery 7.4,low TxCheck 9 > rx.log 2>&1) & rxpid=$$!; \
	BBR_UDP_IF=127.0.0.1 ./$(APP) --headless --loopback --password check-password --pair TxCheck --config-test --seconds 4 > $(BUILD)/tx.log 2>&1; tx=$$?; wait $$rxpid; rx=$$?; \
	grep -hE "Paired|^  |config test|RX from|done|telemetry|battery|radio channels" $(BUILD)/tx.log $(BUILD)/rx.log | head -28; \
	if [ $$tx -eq 0 ] && [ $$rx -eq 0 ]; then echo "check PASSED"; else echo "check FAILED (tx $$tx, rx $$rx)"; exit 1; fi
	@# The status the main screen and the Channels window show: the droid's battery from its base telemetry, and
	@# over UDP no channel measurement, with the reason
	@grep -q "^battery: low, 7.4 V" $(BUILD)/tx.log && grep -q "^radio channels: no measurement -- Not available for UDP" $(BUILD)/tx.log \
	    && echo "status check PASSED (battery, radio channels)" || { echo "status check FAILED"; grep -hE "battery|radio channels" $(BUILD)/tx.log; exit 1; }
	@# The droid's model with a stored pairing, the Deck started first (as on the handheld: the droid is switched on
	@# later): the model query at start goes unanswered, the Deck must ask again once the droid's telemetry comes in.
	@# The droid on a fixed port, so it comes back where the pairing says; it saves the pairing a moment after it.
	@cd $(BUILD) && rm -f model_state.bin monaco_rx_ModelCheck_*; \
	(../../MonacoHostTools/monaco_rx --loopback --port 7740 --password check-password ModelCheck 7 > model_rx1.log 2>&1) & \
	BBR_UDP_IF=127.0.0.1 ../$(APP) --headless --loopback --password check-password --state model_state.bin --pair ModelCheck --seconds 1 > model_tx1.log 2>&1; \
	wait; \
	BBR_UDP_IF=127.0.0.1 ../$(APP) --headless --loopback --password check-password --state model_state.bin --expect-model HostRx --seconds 15 > model_tx2.log 2>&1 & txpid=$$!; \
	sleep 3; (../../MonacoHostTools/monaco_rx --loopback --port 7740 --password check-password ModelCheck 14 > model_rx2.log 2>&1) & rxpid=$$!; \
	wait $$txpid; tx=$$?; kill $$rxpid 2>/dev/null; wait $$rxpid 2>/dev/null; \
	grep -h "^model" model_tx2.log; \
	if [ $$tx -eq 0 ]; then echo "model check PASSED (droid switched on after the Deck)"; else echo "model check FAILED (tx $$tx)"; grep -hE "Paired|Could not" model_tx1.log; exit 1; fi

	@# Plugins (doc/plugins.md): the test plugins load or are refused as they should, and a droid is driven through a
	@# plugin's protocol -- the same run as above, with mappings, parameters and telemetry. Settings in build/, not yours.
	@rm -rf $(BUILD)/plugpref; MONACO_PREF_DIR=$(BUILD)/plugpref ./$(APP) --plugins $(PLUGDIR) --plugin-list > $(BUILD)/plugins.log 2>&1; \
	grep -q "^plugin hello (Hello): loaded" $(BUILD)/plugins.log && grep -q "^plugin mismatch (-): refused: built against another" $(BUILD)/plugins.log \
	    && grep -q "^  transport udptwo/loopback" $(BUILD)/plugins.log && grep -q "goodbye" $(BUILD)/plugins.log \
	    && MONACO_PREF_DIR=$(BUILD)/plugpref ./$(APP) --plugins $(PLUGDIR) --plugin-list 2>&1 | grep -q "start 2" \
	    && MONACO_PREF_DIR=$(BUILD)/plugpref ./$(APP) --plugins $(BUILD)/plugins --plugin-list 2>&1 | grep -q "^  transport example/udp" \
	    && echo "plugin load check PASSED (loaded, refused, transport, own settings, example)" || { echo "plugin load check FAILED"; cat $(BUILD)/plugins.log; exit 1; }
	@rm -f $(BUILD)/monaco_rx_PlugCheck_*; (cd $(BUILD) && ../../MonacoHostTools/monaco_rx --password check-password --battery 7.4,low PlugCheck 9 > plug_rx.log 2>&1) & rxpid=$$!; \
	MONACO_PREF_DIR=$(BUILD)/plugpref BBR_UDP_IF=127.0.0.1 ./$(APP) --plugins $(PLUGDIR) --transport udptwo/loopback --headless --password check-password \
	    --pair PlugCheck --config-test --seconds 4 > $(BUILD)/plug_tx.log 2>&1; tx=$$?; wait $$rxpid; rx=$$?; \
	if [ $$tx -eq 0 ] && [ $$rx -eq 0 ] && grep -q "ready on UDP two (test)" $(BUILD)/plug_tx.log && grep -q "config test PASSED" $(BUILD)/plug_tx.log \
	    && grep -q "^telemetry:" $(BUILD)/plug_tx.log; then echo "plugin protocol check PASSED (driven through udptwo/loopback)"; \
	else echo "plugin protocol check FAILED (tx $$tx, rx $$rx)"; grep -hE "lugin|ready|Paired|config test|FAIL|failed" $(BUILD)/plug_tx.log $(BUILD)/plug_rx.log; exit 1; fi

clean:
	rm -rf $(BUILD) $(APP) $(APP).exe $(SHLIB) "$(BUNDLE).app"

-include $(shell find $(BUILD) -name '*.d' 2>/dev/null)

.PHONY: all app plugins check clean FORCE
FORCE:
