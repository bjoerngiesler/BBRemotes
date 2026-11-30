#if !defined(BBRNIMBLE_H)
#define BBRNIMBLE_H

#include "BBRConfig.h"
#if BBR_HAS_BLE

#include <string>

namespace bb {
namespace rmt {
namespace nimble {

//! Starts the NimBLE stack on first use. Several protocols use BLE at once (e.g. Monaco/BLE and DroidDepot),
//! and there is only one stack: each acquire() needs a release(); the last release() shuts it down.
bool acquire(const std::string& deviceName);
void release();

}; // nimble
}; // rmt
}; // bb

#endif // BBR_HAS_BLE
#endif // BBRNIMBLE_H
