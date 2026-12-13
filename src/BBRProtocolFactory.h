#if !defined(BBRFACTORY_H)
#define BBRFACTORY_H

#include "BBRTypes.h"
#include "BBRProtocol.h"
#include <string>
#include <vector>
#include <functional>
#include <utility>

namespace bb {
namespace rmt {

/**
 * Protocol Factory -- creates protocols and handles storing them to / retrieving them from non-volatile memory.
 */
class ProtocolFactory {
public:
    /**
     * \defgroup registration Protocol types
     * @{
     *
     * Every protocol type the factory can create is registered with it. The library's own protocols are
     * registered from the start (types this target can't build stay registered, so their values can't be
     * taken; creating them fails). Protocols from outside the library register once at startup, before
     * anything is loaded from storage:
     *
     *     ProtocolFactory::registerProtocol(ProtocolType('7'), "My radio", []() -> Protocol* { return new MyProtocol; });
     *
     * The protocol's `protocolType()` must return the type it is registered under. A stored protocol whose
     * type isn't registered in this build is left alone in storage: it can't be loaded, and it is listed with
     * the type name "Unknown".
     */
    //! Makes a new, uninitialized instance of the protocol.
    typedef std::function<Protocol*()> CreateFunction;
    //! Optional: decodes the protocol's `StorageBlock::protocolSpecific` bytes into (label, value) pairs for
    //! `describeStoredProtocol()`, without an instance (see `MProtocol::describeStored()`).
    typedef std::function<void(const uint8_t* protocolSpecific,
                               std::vector<std::pair<std::string, std::string>>& details)> DescribeStoredFunction;

    /**
     * Registers a protocol type. Refused (false, with a message) if the type is already registered -- the
     * library's own or another registered protocol --, is not a printable ASCII character, is
     * `INVALID_PROTOCOL`, or if the name is empty or `create` is missing.
     */
    static bool registerProtocol(ProtocolType type, const std::string& name, CreateFunction create,
                                 DescribeStoredFunction describeStored = nullptr);
    //! Removes a registration made with `registerProtocol()`. Refused for the library's own types and while
    //! an instance of the type exists (destroy it first).
    static bool unregisterProtocol(ProtocolType type);
    //! True if the type is registered (even if this target can't create it).
    static bool isProtocolTypeRegistered(ProtocolType type);
    //! The types this build can create: the library's own that this target supports, and registered ones.
    static std::vector<ProtocolType> availableProtocolTypes();
    /**
     * @}
     */

    //! The one instance of the given type, created if there is none yet. nullptr if the type isn't registered
    //! or this target can't create it.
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