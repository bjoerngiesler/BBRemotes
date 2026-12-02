#if !defined(BBRCONFIG_H)
#define BBRCONFIG_H

/**
 * @file BBRConfig.h
 * Central place for all platform-dependent configuration of BBRemotes.
 *
 * Every feature switch and size limit below can be overridden from the build system
 * (e.g. `build_flags = -DBBR_HAS_BLE=0` in platformio.ini) to save flash or RAM.
 * No other file in the library should test board or target macros directly.
 */

#include <Arduino.h>

// ---------------------------------------------------------------------------
// Feature switches
// ---------------------------------------------------------------------------

//! ESP-NOW transport (Monaco over ESP-NOW). Available on all ESP32 variants with WiFi.
#if !defined(BBR_HAS_ESPNOW)
#  if defined(ESP32)
#    define BBR_HAS_ESPNOW 1
#  else
#    define BBR_HAS_ESPNOW 0
#  endif
#endif

//! Bluetooth LE on the ESP32 (NimBLE): Monaco over BLE and the commercial droids. The ESP32-S2 has no Bluetooth.
#if !defined(BBR_HAS_BLE)
#  if defined(ESP32) && !defined(CONFIG_IDF_TARGET_ESP32S2)
#    define BBR_HAS_BLE 1
#  else
#    define BBR_HAS_BLE 0
#  endif
#endif

//! Monaco over Bluetooth LE: on ESP32s with BLE (NimBLE), and in host builds (CoreBluetooth on macOS, BlueZ on
//! Linux; without a backend, MBLEProtocol::init() fails).
#if !defined(BBR_HAS_MONACO_BLE)
#  if BBR_HAS_BLE || defined(BBR_HOST)
#    define BBR_HAS_MONACO_BLE 1
#  else
#    define BBR_HAS_MONACO_BLE 0
#  endif
#endif

//! Commercial droids over Bluetooth LE (Droid Depot, Sphero): a BLE central (CommercialBLE/BBRBLECentral.h) --
//! NimBLE on ESP32s with BLE, BlueZ in Linux host builds (macOS: not yet; createBLECentral() returns nullptr and
//! the protocols' init() fails).
#if !defined(BBR_HAS_COMMERCIAL_BLE)
#  if BBR_HAS_BLE || defined(BBR_HOST)
#    define BBR_HAS_COMMERCIAL_BLE 1
#  else
#    define BBR_HAS_COMMERCIAL_BLE 0
#  endif
#endif

//! UDP transport (Monaco over UDP/IP). Uses BSD sockets: lwIP on the ESP32 (needs a WiFi network
//! connection), the operating system on a PC (host builds, see host/).
#if !defined(BBR_HAS_UDP)
#  if defined(ESP32) || defined(BBR_HOST)
#    define BBR_HAS_UDP 1
#  else
#    define BBR_HAS_UDP 0
#  endif
#endif

// ---------------------------------------------------------------------------
// Non-volatile storage limits (see the "storage" group in BBRTypes.h)
//
// Changing any of these changes the size of ProtocolStorage. Stored data written
// with different limits is detected on load and discarded (see ProtocolStorage::SIZE check).
// ---------------------------------------------------------------------------

#if defined(ARDUINO_XIAO_ESP32S3) || defined(ARDUINO_XIAO_ESP32C3) || defined(ARDUINO_ADAFRUIT_QTPY_ESP32S2)
#  define BBR_DEFAULT_MAX_NUM_NODES      8
#  define BBR_DEFAULT_MAX_NUM_MAPPINGS   254
#  define BBR_DEFAULT_MAX_NUM_PROTOCOLS  16
#elif defined(ARDUINO_SAMD_MKRWIFI1010)
#  define BBR_DEFAULT_MAX_NUM_NODES      8
#  define BBR_DEFAULT_MAX_NUM_MAPPINGS   254
#  define BBR_DEFAULT_MAX_NUM_PROTOCOLS  2
#elif defined(ARDUINO_AVR_LILYPAD) || defined(ARDUINO_AVR_LILYPAD_USB)
#  define BBR_DEFAULT_MAX_NUM_NODES      2
#  define BBR_DEFAULT_MAX_NUM_MAPPINGS   16
#  define BBR_DEFAULT_MAX_NUM_PROTOCOLS  1
#else
#  define BBR_DEFAULT_MAX_NUM_NODES      4
#  define BBR_DEFAULT_MAX_NUM_MAPPINGS   48
#  define BBR_DEFAULT_MAX_NUM_PROTOCOLS  1
#endif

//! Maximum number of paired nodes stored per protocol.
#if !defined(BBR_MAX_NUM_NODES)
#  define BBR_MAX_NUM_NODES BBR_DEFAULT_MAX_NUM_NODES
#endif
//! Maximum number of input mix mappings stored per protocol.
#if !defined(BBR_MAX_NUM_MAPPINGS)
#  define BBR_MAX_NUM_MAPPINGS BBR_DEFAULT_MAX_NUM_MAPPINGS
#endif
//! Maximum number of protocols stored in NVM.
#if !defined(BBR_MAX_NUM_PROTOCOLS)
#  define BBR_MAX_NUM_PROTOCOLS BBR_DEFAULT_MAX_NUM_PROTOCOLS
#endif

#endif // BBRCONFIG_H
