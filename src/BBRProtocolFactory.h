#if !defined(BBRFACTORY_H)
#define BBRFACTORY_H

#include "BBRTypes.h"
#include "BBRProtocol.h"
#include <string>

namespace bb {
namespace rmt {

/**
 * Protocol Factory -- creates protocols and handles storing them to / retrieving them from non-volatile memory.
 */
class ProtocolFactory {
public:
    static Protocol* getOrCreateProtocol(ProtocolType type);
    static bool destroyProtocol(Protocol** proto);
    
    //! Number of protocols that can be stored on this board. Use this instead of compile-time constants -- the
    //! limit depends on the board (see BBRConfig.h) and may become a runtime value.
    static uint8_t maxProtocolSlots();
    static std::vector<std::string> storedProtocolNames();
    static std::string lastUsedProtocolName();
    static bool setLastUsedProtocolName(const std::string& last);
    static Protocol* loadProtocol(const std::string& name);
    static Protocol* loadLastUsedProtocol();
    /**
     * Describes a stored protocol straight from its storage block, without creating, initializing or
     * deserializing a Protocol (so no hardware is touched and the live instance of that type is left alone).
     * Fills the same fields as Protocol::describe() except the live-only ones; `details` holds the decoded
     * protocol-specific settings. Returns false if there is no such protocol or its block can't be read.
     */
    static bool describeStoredProtocol(const std::string& name, ProtocolDescription& desc);
    static bool storeProtocol(const std::string& name, Protocol* proto);
    static bool eraseProtocol(const std::string& name);
    static bool eraseAll();

    static bool commit();

    static void printStorage();

    /**
     * \defgroup storage_io Non-volatile memory access
     * @{
     *
     * Storage consists of a small `StorageDirectory` and one `StorageBlock` per stored protocol. The library
     * reads and writes them one at a time through two functions you provide, so only one block needs to be
     * in RAM at any time. Each call transfers one complete item:
     * - `index == STORAGE_DIRECTORY_INDEX`: the `StorageDirectory`,
     * - `index < StorageDirectory::MAX_NUM_PROTOCOLS`: the `StorageBlock` in that slot.
     *
     * `size` is the exact size of the item. The read function must fill exactly `size` bytes and return
     * false if nothing (or something of a different size) is stored under that index. A natural mapping is
     * one NVS key or one file per index. The library validates everything it reads (magic, version, sizes,
     * CRCs), so the functions don't need to.
     *
     * `storeProtocol()` writes the protocol's block right away. Changes to the directory -- new protocols,
     * erasing, the last used protocol -- are written by `commit()`.
     */
    static const uint8_t STORAGE_DIRECTORY_INDEX = 0xff;
    typedef std::function<bool(uint8_t index, void* data, size_t size)> MemoryReadFunction;
    typedef std::function<bool(uint8_t index, const void* data, size_t size)> MemoryWriteFunction;

    static void setMemoryReadFunction(MemoryReadFunction readFn);
    static void setMemoryWriteFunction(MemoryWriteFunction writeFn);
    /**
     * @}
     */

    static void addNewProtocolCB(std::function<bool(Protocol*)> newProtoFn);
};

}; // rmt
}; // bb

#endif // BBRFACTORY_H