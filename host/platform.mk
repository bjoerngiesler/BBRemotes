# What differs between the PC builds: included by the Makefiles of the apps, the host tools and the host tests
# (after CXX is set). Builds for
#   macos     on a Mac
#   linux     on Linux
#   windows   in an MSYS2 MinGW shell on Windows, or with a MinGW cross-compiler (make CXX=x86_64-w64-mingw32-g++)
# Sets:
#   PLATFORM            macos, linux or windows
#   EXE                 the suffix of programs: .exe on Windows
#   PLATFORM_CXXFLAGS   compiler options for all PC builds
#   PLATFORM_LDFLAGS    system libraries the library needs (Winsock on Windows)
#   STATIC_LDFLAGS      with STATIC=1, the C++ runtime linked in (Linux, Windows; macOS has it anyway)
#   BLE_SRC             the Bluetooth LE backend in host/: CoreBluetooth on macOS, BlueZ on Linux if libsystemd is
#                       there (dnf install systemd-devel / apt install libsystemd-dev), else none ("make BLE=0": none)
#   BLE_CXXFLAGS, BLE_LDFLAGS   what that backend needs
#   WINDRES             (Windows) the resource compiler, for the program icon
ifneq ($(filter Windows_NT,$(OS))$(findstring mingw,$(CXX)),)
PLATFORM := windows
else ifeq ($(shell uname),Darwin)
PLATFORM := macos
else
PLATFORM := linux
endif

EXE              :=
PLATFORM_LDFLAGS :=
# GCC notes "offset of packed bit-field ... has changed in GCC 4.4" for every packed struct with uint8_t bit fields
# (GCC before 4.4, from 2008, laid them out differently): hundreds of lines about nothing that concerns us -- the
# layout is checked by BBRMPacket.h and the host tests. Only this option silences it (a pragma doesn't); Clang
# doesn't have the note, and would warn about the unknown option.
PLATFORM_CXXFLAGS := $(if $(shell $(CXX) --version 2>/dev/null | grep -i clang),,-Wno-packed-bitfield-compat)
STATIC_LDFLAGS   :=
BLE_CXXFLAGS     :=
BLE_LDFLAGS      :=

ifeq ($(PLATFORM),windows)
EXE              := .exe
PLATFORM_LDFLAGS := -lws2_32 -lwinmm   # Winsock; timeBeginPeriod (host/arduino_host.cpp)
# the resource compiler that goes with the compiler: windres, or x86_64-w64-mingw32-windres next to
# x86_64-w64-mingw32-g++ / -clang++
WINDRES          ?= $(patsubst %g++,%windres,$(patsubst %clang++,%windres,$(firstword $(CXX))))
ifeq ($(STATIC),1)
STATIC_LDFLAGS   := -static   # libstdc++, libgcc and winpthreads in the .exe: nothing to install next to it
endif
# Bluetooth LE on Windows needs WinRT: not yet
BLE_SRC          := ble_none.cpp
else ifeq ($(PLATFORM),macos)
BLE_SRC          := ble_macos.mm
BLE_LDFLAGS      := -framework CoreBluetooth -framework Foundation -Wl,-sectcreate,__TEXT,__info_plist,$(HOST)/Info.plist
else
ifeq ($(STATIC),1)
STATIC_LDFLAGS   := -static-libstdc++ -static-libgcc   # the binaries then need only glibc (and libsystemd)
endif
ifeq ($(BLE)$(shell pkg-config --exists libsystemd && echo yes),yes)
BLE_SRC          := ble_bluez.cpp
BLE_CXXFLAGS     := $(shell pkg-config --cflags libsystemd)
BLE_LDFLAGS      := $(shell pkg-config --libs libsystemd)
else
BLE_SRC          := ble_none.cpp
endif
endif
ifeq ($(BLE),0)
BLE_SRC          := ble_none.cpp
BLE_CXXFLAGS     :=
BLE_LDFLAGS      :=
endif
# the backend's object file name (ble_macos.mm -> ble_macos.o)
BLE_OBJ          := $(basename $(BLE_SRC)).o
