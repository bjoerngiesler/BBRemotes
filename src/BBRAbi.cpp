#include "BBRAbi.h"

#if defined(BBR_HOST)
extern "C" const char* bbr_abi() {
    static const std::string abi = bb::rmt::abiDescription();
    return abi.c_str();
}
#endif
