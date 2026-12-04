// MBLEBackend for Linux: BlueZ over D-Bus (sd-bus from libsystemd). See src/MCS/BLE/BBRMBLEBackend.h for what a
// backend does.
//
// All D-Bus traffic runs on one thread: sd-bus isn't thread safe, so the application's calls are posted to it.
// Central: org.bluez.Device1.Connect, then the GATT objects BlueZ creates for the peer. Peripheral: our own GATT
// application (org.bluez.GattManager1.RegisterApplication) and advertisement (LEAdvertisingManager1).
//
// Limits: notifications from our TX characteristic go to every central subscribed to it (BlueZ doesn't send them
// to one); with one central connected -- the usual case for a receiver -- that doesn't matter. Only one BLE host
// program per computer: two would register the Monaco service twice.
#include "BBRConfig.h"
#include "MCS/BLE/BBRMBLEBackend.h"

#include <systemd/sd-bus.h>
#include <poll.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <future>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace bb::rmt;

namespace {

const char* BLUEZ = "org.bluez";
const char* APP_PATH = "/org/bbremotes/app";
const char* SVC_PATH = "/org/bbremotes/app/svc";
const char* RX_PATH  = "/org/bbremotes/app/svc/rx";
const char* TX_PATH  = "/org/bbremotes/app/svc/tx";
const char* ID_PATH  = "/org/bbremotes/app/svc/id";
const char* ADV_PATH = "/org/bbremotes/adv";
const char* AGENT_PATH = "/org/bbremotes/agent";
const char* AGENT_IF = "org.bluez.Agent1";
const char* GATT_SVC_IF = "org.bluez.GattService1";
const char* GATT_CHR_IF = "org.bluez.GattCharacteristic1";
const char* ADV_IF = "org.bluez.LEAdvertisement1";
const char* PROPS_IF = "org.freedesktop.DBus.Properties";
const char* OBJMGR_IF = "org.freedesktop.DBus.ObjectManager";
const unsigned long CONNECT_TIMEOUT_MS = 25000;   // includes time to confirm a pairing on the other device
const unsigned long SERVICES_RETRY_MS = 1000;

unsigned long nowMS() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

std::string lower(std::string s) { for(auto& c: s) c = (char)tolower((unsigned char)c); return s; }

// Reads one "a{sv}" dictionary; calls `fn(key, message)` positioned at each variant's content, which `fn` must
// read completely or skip (return false: skipped for it).
template<typename F> int readDict(sd_bus_message* m, F fn) {
    int r = sd_bus_message_enter_container(m, 'a', "{sv}");
    if(r < 0) return r;
    while((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
        const char* key;
        if((r = sd_bus_message_read(m, "s", &key)) < 0) return r;
        char type;
        const char* contents;
        if((r = sd_bus_message_peek_type(m, &type, &contents)) < 0) return r;
        if((r = sd_bus_message_enter_container(m, 'v', contents)) < 0) return r;
        if(!fn(std::string(key), std::string(contents), m)) {
            if((r = sd_bus_message_skip(m, contents)) < 0) return r;
        }
        if((r = sd_bus_message_exit_container(m)) < 0) return r;   // v
        if((r = sd_bus_message_exit_container(m)) < 0) return r;   // e
    }
    if(r < 0) return r;
    return sd_bus_message_exit_container(m);
}

std::vector<std::string> readStrv(sd_bus_message* m) {
    std::vector<std::string> v;
    char** l = nullptr;
    if(sd_bus_message_read_strv(m, &l) >= 0 && l != nullptr) {
        for(char** p = l; *p; p++) { v.push_back(*p); free(*p); }
        free(l);
    }
    return v;
}

class BlueZBackend: public MBLEBackend {
public:
    ~BlueZBackend() override { end(); }

    // ---- MBLEBackend (application thread) ----

    bool begin(const std::string& name, const NodeAddr& ownId, EventFn fn) override {
        fn_ = fn;
        id_ = ownId;
        if(id_.isZero()) {
            uint8_t b[6];
            for(auto& x: b) x = (uint8_t)(rand() >> 8);
            b[0] = (b[0] & 0xfc) | 0x02; // locally administered, unicast: can't clash with a real address
            id_.fromMACAddress(b);
            ::printf("Monaco over BLE: no node ID set, using the random %s for this run\n", id_.toString().c_str());
        }
        if(const char* a = getenv("BBR_BLE_ADAPTER")) adapter_ = std::string("/org/bluez/") + a;
        int r = sd_bus_open_system(&bus_);
        if(r < 0) { ::printf("Can't reach the system D-Bus: %s\n", strerror(-r)); return false; }

        sd_bus_error err = SD_BUS_ERROR_NULL;
        int powered = 0;
        r = sd_bus_get_property_trivial(bus_, BLUEZ, adapter_.c_str(), "org.bluez.Adapter1", "Powered", &err, 'b', &powered);
        if(r < 0) {
            ::printf("No Bluetooth adapter %s (is bluetoothd running?): %s\n", adapter_.c_str(), err.message ? err.message : strerror(-r));
            sd_bus_error_free(&err);
            sd_bus_flush_close_unref(bus_);
            bus_ = nullptr;
            return false;
        }
        if(!powered) {
            r = sd_bus_set_property(bus_, BLUEZ, adapter_.c_str(), "org.bluez.Adapter1", "Powered", &err, "b", 1);
            sd_bus_error_free(&err);
            if(r < 0) { ::printf("Bluetooth is switched off\n"); sd_bus_flush_close_unref(bus_); bus_ = nullptr; return false; }
        }

        sd_bus_match_signal(bus_, nullptr, BLUEZ, nullptr, OBJMGR_IF, "InterfacesAdded", onInterfacesAdded, this);
        sd_bus_match_signal(bus_, nullptr, BLUEZ, nullptr, PROPS_IF, "PropertiesChanged", onPropertiesChanged, this);
        sd_bus_add_fallback(bus_, nullptr, "/org/bbremotes", onObjectCall, this);
        // Monaco pairs by itself and needs no Bluetooth pairing. Some peers still ask for it when we connect (or BlueZ
        // does, reading a protected service of theirs). With no way to show or enter a code here, answer as a device
        // without input and output: such a pairing completes without one ("Just Works").
        r = sd_bus_call_method(bus_, BLUEZ, "/org/bluez", "org.bluez.AgentManager1", "RegisterAgent", &err, nullptr,
                               "os", AGENT_PATH, "NoInputNoOutput");
        if(r < 0) ::printf("BLE: could not register a pairing agent: %s\n", err.message ? err.message : strerror(-r));
        sd_bus_error_free(&err);

        if(pipe(wake_) != 0) return false;
        fcntl(wake_[0], F_SETFL, O_NONBLOCK);
        running_ = true;
        thread_ = std::thread([this] { loop(); });

        // Register the GATT application; wait for BlueZ's answer
        std::promise<bool> registered;
        runSync([this, &registered] {
            registerPromise_ = &registered;
            sd_bus_call_method_async(bus_, nullptr, BLUEZ, adapter_.c_str(), "org.bluez.GattManager1",
                                     "RegisterApplication", onRegistered, this, "oa{sv}", APP_PATH, 0);
        });
        auto f = registered.get_future();
        if(f.wait_for(std::chrono::seconds(5)) != std::future_status::ready || !f.get()) {
            ::printf("BlueZ didn't accept the Monaco GATT service\n");
            end();
            return false;
        }
        return true;
    }

    void end() override {
        if(!running_) return;
        runSync([this] {
            if(advRegistered_) sd_bus_call_method_async(bus_, nullptr, BLUEZ, adapter_.c_str(), "org.bluez.LEAdvertisingManager1",
                                                        "UnregisterAdvertisement", nullptr, nullptr, "o", ADV_PATH);
            sd_bus_call_method_async(bus_, nullptr, BLUEZ, adapter_.c_str(), "org.bluez.GattManager1", "UnregisterApplication",
                                     nullptr, nullptr, "o", APP_PATH);
            sd_bus_call_method_async(bus_, nullptr, BLUEZ, "/org/bluez", "org.bluez.AgentManager1", "UnregisterAgent",
                                     nullptr, nullptr, "o", AGENT_PATH);
            for(auto& c: conns_) if(c.second.central) callDevice(c.second.devPath, "Disconnect");
            conns_.clear();
            sd_bus_flush(bus_);
        });
        running_ = false;
        wake();
        if(thread_.joinable()) thread_.join();
        close(wake_[0]);
        close(wake_[1]);
        sd_bus_flush_close_unref(bus_);
        bus_ = nullptr;
    }

    NodeAddr ownId() override { return id_; }

    bool advertise(const std::string& uuid, const std::string& name) override {
        // At most 8 characters, as on macOS: flags, the 128-bit UUID and a longer name exceed an advertisement.
        std::string u = uuid, n = name.substr(0, 8);
        run([this, u, n] {
            advUUID_ = u;
            advName_ = n;
            updateAdvertisement();
        });
        return true;
    }

    bool scan(bool on, bool aggressive) override {
        run([this, on] {
            if(on) {
                sd_bus_call_method(bus_, BLUEZ, adapter_.c_str(), "org.bluez.Adapter1", "SetDiscoveryFilter", nullptr,
                                   nullptr, "a{sv}", 2, "Transport", "s", "le", "DuplicateData", "b", 1);
                sd_bus_call_method_async(bus_, nullptr, BLUEZ, adapter_.c_str(), "org.bluez.Adapter1", "StartDiscovery",
                                         nullptr, nullptr, "");
                lastSeen_.clear();
            } else {
                sd_bus_call_method_async(bus_, nullptr, BLUEZ, adapter_.c_str(), "org.bluez.Adapter1", "StopDiscovery",
                                         nullptr, nullptr, "");
            }
        });
        return true;
    }

    bool connect(const std::string& ref) override {
        run([this, ref] {
            for(auto& c: conns_) if(c.second.central && c.second.devPath == ref) return; // already on it
            ::printf("BLE: connecting to %s\n", ref.c_str());
            // A dual-mode device that BlueZ knows from Bluetooth Classic (e.g. a computer the handheld was paired with)
            // would be connected over Classic, where it may not offer our service. Ask for LE where BlueZ allows it.
            sd_bus_error perr = SD_BUS_ERROR_NULL;
            sd_bus_set_property(bus_, BLUEZ, ref.c_str(), "org.bluez.Device1", "PreferredBearer", &perr, "s", "le");
            sd_bus_error_free(&perr);
            int id = nextConn_++;
            Conn& c = conns_[id];
            c.central = true;
            c.devPath = ref;
            c.startMS = nowMS();
            c.stage = Conn::CONNECTING;
            sd_bus_call_method_async(bus_, nullptr, BLUEZ, ref.c_str(), "org.bluez.Device1", "Connect", onConnectReply,
                                     new Cookie{this, id}, "");
        });
        return true;
    }

    void disconnect(int conn) override {
        run([this, conn] {
            auto it = conns_.find(conn);
            if(it == conns_.end()) return;
            callDevice(it->second.devPath, "Disconnect"); // -> Connected false -> LINK_DOWN
        });
    }

    bool send(int conn, const void* data, size_t len) override {
        std::vector<uint8_t> d((const uint8_t*)data, (const uint8_t*)data + len);
        run([this, conn, d] {
            auto it = conns_.find(conn);
            if(it == conns_.end() || !it->second.ready) return;
            if(it->second.central) {
                writeValue(it->second.rxPath, d, "command", nullptr, nullptr);
            } else {
                txValue_ = d;   // notifies every subscribed central (see the comment at the top)
                emitTxValue();
            }
        });
        return true;
    }

private:
    struct Conn {
        bool central = false;
        std::string devPath;                 // the peer's org.bluez.Device1 object
        enum Stage { CONNECTING, RESOLVING, HANDSHAKE, WAIT_SERVICES, READY } stage = CONNECTING;
        unsigned long startMS = 0, retryMS = 0;
        bool pairingTried = false;
        std::string rxPath, txPath, idPath;  // central: the peer's characteristics
        NodeAddr peer = {};
        bool idKnown = false, ready = false;
    };
    struct Cookie { BlueZBackend* self; int conn; };

    std::map<int, Conn> conns_;
    int nextConn_ = 0;
    EventFn fn_;
    NodeAddr id_ = {};
    std::string adapter_ = "/org/bluez/hci0";
    sd_bus* bus_ = nullptr;
    std::thread thread_;
    std::atomic<bool> running_{false};
    int wake_[2] = {-1, -1};
    std::mutex tasksMutex_;
    std::deque<std::function<void()>> tasks_;
    std::promise<bool>* registerPromise_ = nullptr;
    bool advRegistered_ = false, advBusy_ = false, advDirty_ = false;
    std::string advUUID_, advName_;
    std::vector<uint8_t> txValue_;
    bool notifying_ = false;
    struct Device { std::string name; std::vector<std::string> uuids; bool fetched = false; };
    struct PathCookie { BlueZBackend* self; std::string path; };
    std::map<std::string, Device> devices_;
    std::map<std::string, unsigned long> lastSeen_;

    // ---- the D-Bus thread ----

    void run(std::function<void()> fn) {
        { std::lock_guard<std::mutex> l(tasksMutex_); tasks_.push_back(fn); }
        wake();
    }

    void runSync(std::function<void()> fn) {
        std::promise<void> done;
        run([&fn, &done] { fn(); done.set_value(); });
        done.get_future().wait();
    }

    void wake() { char c = 1; if(write(wake_[1], &c, 1) < 0) {} }

    void loop() {
        while(running_) {
            std::deque<std::function<void()>> tasks;
            { std::lock_guard<std::mutex> l(tasksMutex_); tasks.swap(tasks_); }
            for(auto& t: tasks) t();
            while(sd_bus_process(bus_, nullptr) > 0) {}
            checkTimeouts();
            pollfd fds[2] = {{sd_bus_get_fd(bus_), (short)sd_bus_get_events(bus_), 0}, {wake_[0], POLLIN, 0}};
            ::poll(fds, 2, 50);
            char buf[64];
            while(read(wake_[0], buf, sizeof(buf)) > 0) {}
        }
        // Tasks posted while stopping (runSync from end()) still run
        std::deque<std::function<void()>> tasks;
        { std::lock_guard<std::mutex> l(tasksMutex_); tasks.swap(tasks_); }
        for(auto& t: tasks) t();
    }

    void emit(const MBLEEvent& e) { fn_(e); }

    void linkDown(int id) {
        MBLEEvent e;
        e.type = MBLEEvent::LINK_DOWN;
        e.conn = id;
        emit(e);
    }

    // Logs which step of a connection failed and why, then gives up on it.
    void fail(int id, const char* step, sd_bus_message* m = nullptr) {
        auto it = conns_.find(id);
        const char* why = (m != nullptr && sd_bus_message_is_method_error(m, nullptr)) ? sd_bus_message_get_error(m)->message : "";
        ::printf("BLE: connecting to %s failed at %s%s%s\n", it != conns_.end() ? it->second.devPath.c_str() : "?", step,
                 *why ? ": " : "", why);
        connectFailed(id);
    }

    void connectFailed(int id) {
        auto it = conns_.find(id);
        if(it == conns_.end()) return;
        MBLEEvent e;
        e.type = MBLEEvent::CONNECT_FAILED;
        e.ref = it->second.devPath;
        std::string path = it->second.devPath;
        conns_.erase(it);
        callDevice(path, "Disconnect");
        emit(e);
    }

    void checkTimeouts() {
        unsigned long now = nowMS();
        // Peers whose services weren't there yet (pairing under way): look again
        for(auto& c: conns_) {
            if(c.second.stage != Conn::WAIT_SERVICES || now < c.second.retryMS) continue;
            c.second.stage = Conn::HANDSHAKE;
            sd_bus_call_method_async(bus_, nullptr, BLUEZ, "/", OBJMGR_IF, "GetManagedObjects", onObjects,
                                     new Cookie{this, c.first}, "");
        }
        std::vector<int> late;
        for(auto& c: conns_) if(c.second.central && !c.second.ready && now - c.second.startMS > CONNECT_TIMEOUT_MS) late.push_back(c.first);
        for(int id: late) fail(id, "the time limit (no answer)");
    }

    void callDevice(const std::string& path, const char* method) {
        sd_bus_call_method_async(bus_, nullptr, BLUEZ, path.c_str(), "org.bluez.Device1", method, nullptr, nullptr, "");
    }

    void writeValue(const std::string& path, const std::vector<uint8_t>& d, const char* type,
                    sd_bus_message_handler_t cb, void* userdata) {
        sd_bus_message* m = nullptr;
        if(sd_bus_message_new_method_call(bus_, &m, BLUEZ, path.c_str(), GATT_CHR_IF, "WriteValue") < 0) return;
        sd_bus_message_append_array(m, 'y', d.data(), d.size());
        sd_bus_message_append(m, "a{sv}", 1, "type", "s", type);
        sd_bus_call_async(bus_, nullptr, m, cb, userdata, 0);
        sd_bus_message_unref(m);
    }

    void emitTxValue() {
        sd_bus_message* m = nullptr;
        if(sd_bus_message_new_signal(bus_, &m, TX_PATH, PROPS_IF, "PropertiesChanged") < 0) return;
        sd_bus_message_append(m, "s", GATT_CHR_IF);
        sd_bus_message_open_container(m, 'a', "{sv}");
        sd_bus_message_open_container(m, 'e', "sv");
        sd_bus_message_append(m, "s", "Value");
        sd_bus_message_open_container(m, 'v', "ay");
        sd_bus_message_append_array(m, 'y', txValue_.data(), txValue_.size());
        sd_bus_message_close_container(m);
        sd_bus_message_close_container(m);
        sd_bus_message_close_container(m);
        sd_bus_message_append(m, "as", 0);
        sd_bus_send(bus_, m, nullptr);
        sd_bus_message_unref(m);
    }

    // -- scanning and devices --

    void deviceProperties(const std::string& path, sd_bus_message* m, bool* connectedChanged, bool* connected,
                          bool* resolvedChanged, bool* resolved) {
        Device& d = devices_[path];
        bool advChanged = false;
        readDict(m, [&](const std::string& key, const std::string& type, sd_bus_message* mm) {
            if((key == "Name" || key == "Alias") && type == "s") {
                const char* s; sd_bus_message_read(mm, "s", &s);
                if(key == "Name" || d.name.empty()) d.name = s;
                return true;
            }
            if(key == "UUIDs" && type == "as") { d.uuids = readStrv(mm); advChanged = true; return true; }
            if(key == "RSSI" && type == "n") { int16_t v; sd_bus_message_read(mm, "n", &v); advChanged = true; return true; }
            if(key == "Connected" && type == "b") {
                int v; sd_bus_message_read(mm, "b", &v);
                if(connectedChanged) { *connectedChanged = true; *connected = v; }
                return true;
            }
            if(key == "ServicesResolved" && type == "b") {
                int v; sd_bus_message_read(mm, "b", &v);
                if(resolvedChanged) { *resolvedChanged = true; *resolved = v; }
                return true;
            }
            return false;
        });
        if(advChanged) reportDevice(path);
        // A device BlueZ already knew (e.g. from an earlier run) only reports changes, like its signal strength,
        // not its advertised service UUIDs again: ask for all its properties once.
        if(!d.fetched && d.uuids.empty()) {
            d.fetched = true;
            sd_bus_call_method_async(bus_, nullptr, BLUEZ, path.c_str(), PROPS_IF, "GetAll", onDeviceGetAll,
                                     new PathCookie{this, path}, "s", "org.bluez.Device1");
        }
    }

    static int onDeviceGetAll(sd_bus_message* m, void* userdata, sd_bus_error*) {
        PathCookie* ck = (PathCookie*)userdata;
        if(!sd_bus_message_is_method_error(m, nullptr)) ck->self->deviceProperties(ck->path, m, nullptr, nullptr, nullptr, nullptr);
        delete ck;
        return 0;
    }

    void reportDevice(const std::string& path) {
        Device& d = devices_[path];
        MBLEEvent e;
        e.type = MBLEEvent::SCAN_RESULT;
        // BlueZ collects the service UUIDs a device ever advertised, appending new ones: a node that changed roles
        // (e.g. a remote flashed as a receiver) has its old ID UUIDs in there too. The last one is the current one.
        for(auto& u: d.uuids) {
            std::string s = lower(u);
            if(s.compare(0, strlen(MBLE_ADV_PREFIX), MBLE_ADV_PREFIX) == 0) { e.uuids.clear(); e.uuids.push_back(s); }
        }
        if(e.uuids.empty()) return;
        unsigned long now = nowMS();
        auto& last = lastSeen_[path];
        if(last != 0 && now - last < 1000) return;   // at most once a second
        last = now;
        e.ref = path;
        e.name = d.name;
        emit(e);
    }

    static int onInterfacesAdded(sd_bus_message* m, void* userdata, sd_bus_error*) {
        BlueZBackend* self = (BlueZBackend*)userdata;
        const char* path;
        if(sd_bus_message_read(m, "o", &path) < 0) return 0;
        std::string p = path;
        if(sd_bus_message_enter_container(m, 'a', "{sa{sv}}") < 0) return 0;
        while(sd_bus_message_enter_container(m, 'e', "sa{sv}") > 0) {
            const char* iface;
            sd_bus_message_read(m, "s", &iface);
            if(!strcmp(iface, "org.bluez.Device1")) self->deviceProperties(p, m, nullptr, nullptr, nullptr, nullptr);
            else sd_bus_message_skip(m, "a{sv}");
            sd_bus_message_exit_container(m);
        }
        sd_bus_message_exit_container(m);
        return 0;
    }

    static int onPropertiesChanged(sd_bus_message* m, void* userdata, sd_bus_error*) {
        BlueZBackend* self = (BlueZBackend*)userdata;
        const char* iface;
        if(sd_bus_message_read(m, "s", &iface) < 0) return 0;
        std::string path = sd_bus_message_get_path(m);
        if(!strcmp(iface, "org.bluez.Device1")) {
            bool cc = false, c = false, rc = false, r = false;
            self->deviceProperties(path, m, &cc, &c, &rc, &r);
            if(cc && !c) self->deviceDisconnected(path);
            if(rc && r) self->servicesResolved(path);
        } else if(!strcmp(iface, GATT_CHR_IF)) {
            // A notification from a peer's TX characteristic
            int conn = -1;
            for(auto& cn: self->conns_) if(cn.second.central && cn.second.ready && cn.second.txPath == path) conn = cn.first;
            if(conn < 0) return 0;
            readDictValue(m, [self, conn](const void* p, size_t n) {
                MBLEEvent e;
                e.type = MBLEEvent::DATA;
                e.conn = conn;
                e.data.assign((const uint8_t*)p, (const uint8_t*)p + n);
                self->emit(e);
            });
        }
        return 0;
    }

    template<typename F> static void readDictValue(sd_bus_message* m, F fn) {
        readDict(m, [&fn](const std::string& key, const std::string& type, sd_bus_message* mm) {
            if(key != "Value" || type != "ay") return false;
            const void* p; size_t n;
            if(sd_bus_message_read_array(mm, 'y', &p, &n) >= 0) fn(p, n);
            return true;
        });
    }

    void deviceDisconnected(const std::string& path) {
        for(auto& c: conns_) if(c.second.devPath == path) { ::printf("BLE: %s disconnected\n", path.c_str()); break; }
        std::vector<int> ids;
        for(auto& c: conns_) if(c.second.devPath == path) ids.push_back(c.first);
        for(int id: ids) {
            if(conns_[id].ready) { conns_.erase(id); linkDown(id); }
            else if(conns_[id].central) connectFailed(id);
            else conns_.erase(id);
        }
    }

    // -- central: connect, find the characteristics, handshake --

    static int onConnectReply(sd_bus_message* m, void* userdata, sd_bus_error*) {
        Cookie* ck = (Cookie*)userdata;
        BlueZBackend* self = ck->self;
        int id = ck->conn;
        delete ck;
        auto it = self->conns_.find(id);
        if(it == self->conns_.end()) return 0;
        if(sd_bus_message_is_method_error(m, nullptr)) { self->fail(id, "Connect", m); return 0; }
        ::printf("BLE: connected to %s, waiting for its services\n", it->second.devPath.c_str());
        it->second.stage = Conn::RESOLVING;
        // ServicesResolved may already be true (connected before)
        int resolved = 0;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_get_property_trivial(self->bus_, BLUEZ, it->second.devPath.c_str(), "org.bluez.Device1",
                                    "ServicesResolved", &err, 'b', &resolved);
        sd_bus_error_free(&err);
        if(resolved) self->servicesResolved(it->second.devPath);
        return 0;
    }

    void servicesResolved(const std::string& path) {
        for(auto& c: conns_) {
            if(!c.second.central || c.second.devPath != path || c.second.stage != Conn::RESOLVING) continue;
            c.second.stage = Conn::HANDSHAKE;
            sd_bus_call_method_async(bus_, nullptr, BLUEZ, "/", OBJMGR_IF, "GetManagedObjects", onObjects,
                                     new Cookie{this, c.first}, "");
        }
    }

    static int onObjects(sd_bus_message* m, void* userdata, sd_bus_error*) {
        Cookie* ck = (Cookie*)userdata;
        BlueZBackend* self = ck->self;
        int id = ck->conn;
        delete ck;
        auto it = self->conns_.find(id);
        if(it == self->conns_.end()) return 0;
        Conn& c = it->second;
        if(sd_bus_message_is_method_error(m, nullptr)) { self->fail(id, "GetManagedObjects", m); return 0; }
        // a{oa{sa{sv}}}: find the Monaco characteristics below the device
        std::string prefix = c.devPath + "/";
        std::vector<std::string> services;   // for the message if ours isn't there
        sd_bus_message_enter_container(m, 'a', "{oa{sa{sv}}}");
        while(sd_bus_message_enter_container(m, 'e', "oa{sa{sv}}") > 0) {
            const char* opath;
            sd_bus_message_read(m, "o", &opath);
            bool below = strncmp(opath, prefix.c_str(), prefix.size()) == 0;
            sd_bus_message_enter_container(m, 'a', "{sa{sv}}");
            while(sd_bus_message_enter_container(m, 'e', "sa{sv}") > 0) {
                const char* iface;
                sd_bus_message_read(m, "s", &iface);
                if(below && !strcmp(iface, GATT_SVC_IF)) {
                    readDict(m, [&services](const std::string& key, const std::string& type, sd_bus_message* mm) {
                        if(key != "UUID" || type != "s") return false;
                        const char* s; sd_bus_message_read(mm, "s", &s); services.push_back(lower(s));
                        return true;
                    });
                } else if(below && !strcmp(iface, GATT_CHR_IF)) {
                    std::string uuid;
                    readDict(m, [&uuid](const std::string& key, const std::string& type, sd_bus_message* mm) {
                        if(key != "UUID" || type != "s") return false;
                        const char* s; sd_bus_message_read(mm, "s", &s); uuid = lower(s);
                        return true;
                    });
                    if(uuid == MBLE_RX_UUID) c.rxPath = opath;
                    else if(uuid == MBLE_TX_UUID) c.txPath = opath;
                    else if(uuid == MBLE_ID_UUID) c.idPath = opath;
                } else {
                    sd_bus_message_skip(m, "a{sv}");
                }
                sd_bus_message_exit_container(m);
            }
            sd_bus_message_exit_container(m);
            sd_bus_message_exit_container(m);
        }
        sd_bus_message_exit_container(m);
        if((c.rxPath.empty() || c.txPath.empty() || c.idPath.empty()) && nowMS() - c.startMS < CONNECT_TIMEOUT_MS - SERVICES_RETRY_MS) {
            // Not there (yet). A peer that wants Bluetooth pairing first (a Mac does) shows no services until it is
            // done: pair from here -- BlueZ then asks our agent, which confirms without a code; the other side may
            // still ask its user -- and keep looking.
            if(!c.pairingTried) {
                c.pairingTried = true;
                ::printf("BLE: %s shows no Monaco service (%u services): pairing, confirm on the other device if it asks\n",
                         c.devPath.c_str(), (unsigned)services.size());
                sd_bus_call_method_async(self->bus_, nullptr, BLUEZ, c.devPath.c_str(), "org.bluez.Device1", "Pair",
                                         onPairReply, new Cookie{self, id}, "");
            }
            c.stage = Conn::WAIT_SERVICES;
            c.retryMS = nowMS() + SERVICES_RETRY_MS;
            return 0;
        }
        if(c.rxPath.empty() || c.txPath.empty() || c.idPath.empty()) {
            ::printf("BLE: %s offers %u service(s), not the Monaco one:\n", c.devPath.c_str(), (unsigned)services.size());
            for(auto& u: services) ::printf("BLE:   %s\n", u.c_str());
            ::printf("BLE: If that's a computer the handheld is paired with, BlueZ may have connected over Bluetooth "
                     "Classic: remove the pairing on both (bluetoothctl remove <address>)\n");
            self->fail(id, "finding the Monaco service");
            return 0;
        }
        ::printf("BLE: %s has the Monaco service, reading its ID\n", c.devPath.c_str());
        // 1. read the peer's ID
        sd_bus_call_method_async(self->bus_, nullptr, BLUEZ, c.idPath.c_str(), GATT_CHR_IF, "ReadValue", onIdRead,
                                 new Cookie{self, id}, "a{sv}", 0);
        return 0;
    }

    static int onPairReply(sd_bus_message* m, void* userdata, sd_bus_error*) {
        Cookie* ck = (Cookie*)userdata;
        if(sd_bus_message_is_method_error(m, nullptr)) ::printf("BLE: pairing: %s\n", sd_bus_message_get_error(m)->message);
        else ::printf("BLE: paired\n");
        delete ck;
        return 0;   // checkTimeouts() keeps looking for the services
    }

    static int onIdRead(sd_bus_message* m, void* userdata, sd_bus_error*) {
        Cookie* ck = (Cookie*)userdata;
        BlueZBackend* self = ck->self;
        int id = ck->conn;
        auto it = self->conns_.find(id);
        if(it == self->conns_.end()) { delete ck; return 0; }
        const void* p; size_t n = 0;
        if(sd_bus_message_is_method_error(m, nullptr) || sd_bus_message_read_array(m, 'y', &p, &n) < 0 || n != 6) {
            delete ck;
            self->fail(id, "reading the node ID", m);
            return 0;
        }
        it->second.peer.fromMACAddress((const uint8_t*)p);
        // 2. write ours (ck goes on)
        std::vector<uint8_t> own(self->id_.byte, self->id_.byte + 6);
        self->writeValue(it->second.idPath, own, "request", onIdWritten, ck);
        return 0;
    }

    static int onIdWritten(sd_bus_message* m, void* userdata, sd_bus_error*) {
        Cookie* ck = (Cookie*)userdata;
        BlueZBackend* self = ck->self;
        int id = ck->conn;
        auto it = self->conns_.find(id);
        if(it == self->conns_.end()) { delete ck; return 0; }
        if(sd_bus_message_is_method_error(m, nullptr)) { delete ck; self->fail(id, "writing our node ID", m); return 0; }
        // 3. subscribe
        sd_bus_call_method_async(self->bus_, nullptr, BLUEZ, it->second.txPath.c_str(), GATT_CHR_IF, "StartNotify",
                                 onSubscribed, ck, "");
        return 0;
    }

    static int onSubscribed(sd_bus_message* m, void* userdata, sd_bus_error*) {
        Cookie* ck = (Cookie*)userdata;
        BlueZBackend* self = ck->self;
        int id = ck->conn;
        delete ck;
        auto it = self->conns_.find(id);
        if(it == self->conns_.end()) return 0;
        if(sd_bus_message_is_method_error(m, nullptr)) { self->fail(id, "subscribing to notifications", m); return 0; }
        ::printf("BLE: link to %s ready\n", it->second.devPath.c_str());
        it->second.stage = Conn::READY;
        it->second.ready = true;
        MBLEEvent e;
        e.type = MBLEEvent::LINK_READY;
        e.conn = id;
        e.peerId = it->second.peer;
        e.weConnected = true;
        self->emit(e);
        return 0;
    }

    // -- peripheral: our GATT application and advertisement --

    static int onRegistered(sd_bus_message* m, void* userdata, sd_bus_error*) {
        BlueZBackend* self = (BlueZBackend*)userdata;
        bool ok = !sd_bus_message_is_method_error(m, nullptr);
        if(!ok) ::printf("RegisterApplication: %s\n", sd_bus_message_get_error(m)->message);
        if(self->registerPromise_ != nullptr) { self->registerPromise_->set_value(ok); self->registerPromise_ = nullptr; }
        return 0;
    }

    // BlueZ reads the advertisement's properties when it is registered: to change it, unregister and register it
    // again. One change at a time -- a change that comes while one is under way is done right after it (registering
    // the same object twice fails with "Already Exists").
    void updateAdvertisement() {
        if(advBusy_) { advDirty_ = true; return; }
        advBusy_ = true;
        advDirty_ = false;
        if(advRegistered_) {
            advRegistered_ = false;
            sd_bus_call_method_async(bus_, nullptr, BLUEZ, adapter_.c_str(), "org.bluez.LEAdvertisingManager1",
                                     "UnregisterAdvertisement", onAdvUnregistered, this, "o", ADV_PATH);
        } else {
            registerAdvertisement();
        }
    }

    void registerAdvertisement() {
        sd_bus_call_method_async(bus_, nullptr, BLUEZ, adapter_.c_str(), "org.bluez.LEAdvertisingManager1",
                                 "RegisterAdvertisement", onAdvRegistered, this, "oa{sv}", ADV_PATH, 0);
    }

    static int onAdvUnregistered(sd_bus_message*, void* userdata, sd_bus_error*) {
        ((BlueZBackend*)userdata)->registerAdvertisement();
        return 0;
    }

    static int onAdvRegistered(sd_bus_message* m, void* userdata, sd_bus_error*) {
        BlueZBackend* self = (BlueZBackend*)userdata;
        if(sd_bus_message_is_method_error(m, nullptr)) ::printf("BLE advertising failed: %s\n", sd_bus_message_get_error(m)->message);
        else self->advRegistered_ = true;
        self->advBusy_ = false;
        if(self->advDirty_) self->updateAdvertisement();
        return 0;
    }

    // Properties of our objects, as a{sv}
    void appendProperties(sd_bus_message* r, const std::string& path, const std::string& iface) {
        sd_bus_message_open_container(r, 'a', "{sv}");
        auto str = [r](const char* k, const char* v) { sd_bus_message_append(r, "{sv}", k, "s", v); };
        auto obj = [r](const char* k, const char* v) { sd_bus_message_append(r, "{sv}", k, "o", v); };
        auto strv = [r](const char* k, std::vector<const char*> v) {
            sd_bus_message_open_container(r, 'e', "sv");
            sd_bus_message_append(r, "s", k);
            sd_bus_message_open_container(r, 'v', "as");
            sd_bus_message_open_container(r, 'a', "s");
            for(auto s: v) sd_bus_message_append(r, "s", s);
            sd_bus_message_close_container(r);
            sd_bus_message_close_container(r);
            sd_bus_message_close_container(r);
        };
        if(path == SVC_PATH && iface == GATT_SVC_IF) {
            str("UUID", MBLE_SERVICE_UUID);
            sd_bus_message_append(r, "{sv}", "Primary", "b", 1);
        } else if(path == RX_PATH && iface == GATT_CHR_IF) {
            str("UUID", MBLE_RX_UUID); obj("Service", SVC_PATH); strv("Flags", {"write", "write-without-response"});
        } else if(path == TX_PATH && iface == GATT_CHR_IF) {
            str("UUID", MBLE_TX_UUID); obj("Service", SVC_PATH); strv("Flags", {"notify"});
            sd_bus_message_append(r, "{sv}", "Notifying", "b", notifying_ ? 1 : 0);
        } else if(path == ID_PATH && iface == GATT_CHR_IF) {
            str("UUID", MBLE_ID_UUID); obj("Service", SVC_PATH); strv("Flags", {"read", "write"});
        } else if(path == ADV_PATH && iface == ADV_IF) {
            str("Type", "peripheral");
            strv("ServiceUUIDs", {advUUID_.c_str()});
            str("LocalName", advName_.c_str());
        }
        sd_bus_message_close_container(r);
    }

    void appendObject(sd_bus_message* r, const char* path, const char* iface) {
        sd_bus_message_open_container(r, 'e', "oa{sa{sv}}");
        sd_bus_message_append(r, "o", path);
        sd_bus_message_open_container(r, 'a', "{sa{sv}}");
        sd_bus_message_open_container(r, 'e', "sa{sv}");
        sd_bus_message_append(r, "s", iface);
        appendProperties(r, path, iface);
        sd_bus_message_close_container(r);
        sd_bus_message_close_container(r);
        sd_bus_message_close_container(r);
    }

    int connForDevice(const std::string& devPath) {
        for(auto& c: conns_) if(!c.second.central && c.second.devPath == devPath) return c.first;
        int id = nextConn_++;
        conns_[id].devPath = devPath;
        return id;
    }

    void checkPeripheralReady(int id) {
        Conn& c = conns_[id];
        if(c.ready || !c.idKnown || !notifying_) return;
        c.ready = true;
        c.stage = Conn::READY;
        MBLEEvent e;
        e.type = MBLEEvent::LINK_READY;
        e.conn = id;
        e.peerId = c.peer;
        e.weConnected = false;
        emit(e);
    }

    // Method calls to our objects (GATT application, advertisement), from BlueZ
    static int onObjectCall(sd_bus_message* m, void* userdata, sd_bus_error*) {
        BlueZBackend* self = (BlueZBackend*)userdata;
        if(!sd_bus_message_is_method_call(m, nullptr, nullptr)) return 0;
        std::string path = sd_bus_message_get_path(m) ? sd_bus_message_get_path(m) : "";
        const char* member = sd_bus_message_get_member(m);
        const char* iface = sd_bus_message_get_interface(m);
        if(member == nullptr || iface == nullptr) return 0;
        sd_bus_message* r = nullptr;

        if(!strcmp(iface, OBJMGR_IF) && !strcmp(member, "GetManagedObjects") && path == APP_PATH) {
            sd_bus_message_new_method_return(m, &r);
            sd_bus_message_open_container(r, 'a', "{oa{sa{sv}}}");
            self->appendObject(r, SVC_PATH, GATT_SVC_IF);
            self->appendObject(r, RX_PATH, GATT_CHR_IF);
            self->appendObject(r, TX_PATH, GATT_CHR_IF);
            self->appendObject(r, ID_PATH, GATT_CHR_IF);
            sd_bus_message_close_container(r);
        } else if(!strcmp(iface, PROPS_IF) && !strcmp(member, "GetAll")) {
            const char* which;
            sd_bus_message_read(m, "s", &which);
            sd_bus_message_new_method_return(m, &r);
            self->appendProperties(r, path, which);
        } else if(!strcmp(iface, PROPS_IF) && !strcmp(member, "Get")) {
            // Only what BlueZ may ask for one by one; everything also comes with GetAll / GetManagedObjects
            const char *which, *prop;
            sd_bus_message_read(m, "ss", &which, &prop);
            sd_bus_message_new_method_return(m, &r);
            if(!strcmp(prop, "Value")) {
                sd_bus_message_open_container(r, 'v', "ay");
                sd_bus_message_append_array(r, 'y', self->txValue_.data(), path == TX_PATH ? self->txValue_.size() : 0);
                sd_bus_message_close_container(r);
            } else {
                sd_bus_message_unref(r);
                return sd_bus_reply_method_errorf(m, "org.freedesktop.DBus.Error.UnknownProperty", "%s", prop);
            }
        } else if(!strcmp(iface, GATT_CHR_IF) && !strcmp(member, "ReadValue") && path == ID_PATH) {
            uint16_t offset = 0;
            readDict(m, [&offset](const std::string& key, const std::string& type, sd_bus_message* mm) {
                if(key != "offset" || type != "q") return false;
                sd_bus_message_read(mm, "q", &offset);
                return true;
            });
            if(offset > 6) offset = 6;
            sd_bus_message_new_method_return(m, &r);
            sd_bus_message_append_array(r, 'y', self->id_.byte + offset, 6 - offset);
        } else if(!strcmp(iface, GATT_CHR_IF) && !strcmp(member, "WriteValue") && (path == ID_PATH || path == RX_PATH)) {
            const void* p; size_t n = 0;
            sd_bus_message_read_array(m, 'y', &p, &n);
            std::vector<uint8_t> value((const uint8_t*)p, (const uint8_t*)p + n);
            std::string device;
            readDict(m, [&device](const std::string& key, const std::string& type, sd_bus_message* mm) {
                if(key != "device" || type != "o") return false;
                const char* s; sd_bus_message_read(mm, "o", &s); device = s;
                return true;
            });
            if(!device.empty()) {
                int id = self->connForDevice(device);
                Conn& c = self->conns_[id];
                if(path == ID_PATH && value.size() == 6) {
                    c.peer.fromMACAddress(value.data());
                    c.idKnown = true;
                    self->checkPeripheralReady(id);
                } else if(path == RX_PATH && c.ready) {
                    MBLEEvent e;
                    e.type = MBLEEvent::DATA;
                    e.conn = id;
                    e.data = value;
                    self->emit(e);
                }
            }
            sd_bus_message_new_method_return(m, &r);
        } else if(!strcmp(iface, GATT_CHR_IF) && (!strcmp(member, "StartNotify") || !strcmp(member, "StopNotify")) && path == TX_PATH) {
            self->notifying_ = !strcmp(member, "StartNotify");
            if(self->notifying_) {
                std::vector<int> ids;
                for(auto& c: self->conns_) if(!c.second.central) ids.push_back(c.first);
                for(int id: ids) self->checkPeripheralReady(id);
            }
            sd_bus_message_new_method_return(m, &r);
        } else if(!strcmp(iface, AGENT_IF)) {
            // Pairing requests for our connections: confirm without a code, and log them
            const char* device = "";
            if(strcmp(member, "Release") && strcmp(member, "Cancel")) sd_bus_message_read(m, "o", &device);
            ::printf("BLE: pairing request (%s) from %s -- accepted\n", member, device);
            sd_bus_message_new_method_return(m, &r);
            if(!strcmp(member, "RequestPinCode")) sd_bus_message_append(r, "s", "0000");
            else if(!strcmp(member, "RequestPasskey")) sd_bus_message_append(r, "u", 0);
        } else if(!strcmp(iface, ADV_IF) && !strcmp(member, "Release")) {
            self->advRegistered_ = false;
            sd_bus_message_new_method_return(m, &r);
        } else {
            return 0;
        }
        sd_bus_send(nullptr, r, nullptr);
        sd_bus_message_unref(r);
        return 1;
    }
};

} // namespace

MBLEBackend* bb::rmt::createPlatformMBLEBackend() {
    return new BlueZBackend;
}

// ---------------------------------------------------------------------------------------------------------------
// BLECentral for the commercial droids (Droid Depot, Sphero): a GATT client over BlueZ, synchronous, on its own
// bus connection (one per protocol, used from one thread -- the caller's). Scanning is BlueZ discovery plus a look
// at the device objects it creates; connecting is Device1.Connect; writes go to the GattCharacteristic1 objects.

#include "CommercialBLE/BBRBLECentral.h"

namespace {

class BlueZCentral: public BLECentral {
public:
    ~BlueZCentral() { end(); }

    bool begin(const std::string&) override {
        if(bus_ != nullptr) return true;
        if(sd_bus_open_system(&bus_) < 0) { bus_ = nullptr; fprintf(stderr, "BLE: no D-Bus system bus\n"); return false; }
        Objects objs;
        if(!managedObjects(objs)) { end(); return false; }
        for(auto& o: objs) if(o.second.count("org.bluez.Adapter1")) { adapter_ = o.first; break; }
        if(adapter_.empty()) { fprintf(stderr, "BLE: no Bluetooth adapter\n"); end(); return false; }
        int powered = 0;
        sd_bus_get_property_trivial(bus_, BLUEZ, adapter_.c_str(), "org.bluez.Adapter1", "Powered", nullptr, 'b', &powered);
        if(!powered) {
            sd_bus_error err = SD_BUS_ERROR_NULL;
            if(sd_bus_set_property(bus_, BLUEZ, adapter_.c_str(), "org.bluez.Adapter1", "Powered", &err, "b", 1) < 0)
                fprintf(stderr, "BLE: could not switch Bluetooth on: %s\n", err.message ? err.message : "?");
            sd_bus_error_free(&err);
        }
        return true;
    }

    void end() override {
        disconnect();
        if(bus_ != nullptr) { sd_bus_flush_close_unref(bus_); bus_ = nullptr; }
        adapter_.clear();
    }

    bool scan(float seconds, std::vector<Device>& found) override {
        found.clear();
        if(bus_ == nullptr) return false;
        if(!startDiscovery()) return false;
        usleep(useconds_t(seconds * 1e6));
        Objects objs;
        bool ok = managedObjects(objs);
        stopDiscovery();
        if(!ok) return false;
        for(auto& o: objs) {
            auto dev = o.second.find("org.bluez.Device1");
            if(dev == o.second.end() || o.first.compare(0, adapter_.size(), adapter_) != 0) continue;
            Device d;
            if(!parseAddress(dev->second["Address"].s, d.addr)) continue;
            d.randomAddress = dev->second["AddressType"].s == "random";
            d.name = dev->second.count("Name") ? dev->second["Name"].s : "";
            // Devices BlueZ only remembers (not seen in this scan) have no RSSI: skip them, they may be off
            if(!dev->second.count("RSSI") && !dev->second["Connected"].b) continue;
            found.push_back(d);
        }
        return true;
    }

    bool connect(const NodeAddr& addr, bool randomAddress) override {
        if(bus_ == nullptr) return false;
        disconnect();
        devPath_ = adapter_ + "/dev_" + pathAddress(addr);
        // BlueZ connects only to devices it has seen: if it hasn't (yet), look for it for a few seconds
        if(!hasObject(devPath_)) {
            report("Searching for the droid (not seen yet, up to 8 s)...");
            startDiscovery();
            for(int i = 0; i < 16 && !hasObject(devPath_); i++) usleep(500000);
            stopDiscovery();
            if(!hasObject(devPath_)) { fprintf(stderr, "BLE: %s not found\n", addr.toString().c_str()); devPath_.clear(); return false; }
        }
        report("Connecting over Bluetooth (up to 30 s)...");
        sd_bus_error err = SD_BUS_ERROR_NULL;
        int r = callWithTimeout(devPath_.c_str(), "org.bluez.Device1", "Connect", 30000000, &err);
        if(r < 0 && !(err.name && strstr(err.name, "AlreadyConnected"))) {
            fprintf(stderr, "BLE: connecting to %s failed: %s\n", addr.toString().c_str(), err.message ? err.message : strerror(-r));
            sd_bus_error_free(&err);
            devPath_.clear();
            return false;
        }
        sd_bus_error_free(&err);
        (void)randomAddress;   // BlueZ knows the address type from its scan
        // the GATT objects exist once BlueZ has resolved the services
        report("Reading the droid's services...");
        for(int i = 0; i < 100; i++) {
            int resolved = 0;
            sd_bus_get_property_trivial(bus_, BLUEZ, devPath_.c_str(), "org.bluez.Device1", "ServicesResolved", nullptr, 'b', &resolved);
            if(resolved) { connected_ = true; connectedCheckMs_ = nowMS(); return true; }
            usleep(100000);
        }
        fprintf(stderr, "BLE: %s connected, but its services weren't resolved\n", addr.toString().c_str());
        disconnect();
        return false;
    }

    void disconnect() override {
        for(auto& c: chars_) if(c.notifyFd >= 0) close(c.notifyFd);
        chars_.clear();
        if(bus_ != nullptr && !devPath_.empty() && connected_)
            sd_bus_call_method(bus_, BLUEZ, devPath_.c_str(), "org.bluez.Device1", "Disconnect", nullptr, nullptr, "");
        connected_ = false;
        devPath_.clear();
    }

    bool isConnected() override {
        if(bus_ == nullptr || devPath_.empty() || !connected_) return false;
        if(nowMS() - connectedCheckMs_ > 500) {   // asking BlueZ costs a round trip: twice a second is enough
            int c = 0;
            if(sd_bus_get_property_trivial(bus_, BLUEZ, devPath_.c_str(), "org.bluez.Device1", "Connected", nullptr, 'b', &c) < 0) c = 0;
            connected_ = c != 0;
            connectedCheckMs_ = nowMS();
        }
        return connected_;
    }

    int characteristic(const char* serviceUUID, const char* charUUID) override {
        if(!isConnected()) return -1;
        Objects objs;
        if(!managedObjects(objs)) return -1;
        std::string svc = lower(serviceUUID), chr = lower(charUUID), svcPath;
        for(auto& o: objs) {
            auto s = o.second.find(GATT_SVC_IF);
            if(s != o.second.end() && o.first.compare(0, devPath_.size(), devPath_) == 0 && lower(s->second["UUID"].s) == svc) { svcPath = o.first; break; }
        }
        if(svcPath.empty()) return -1;
        for(auto& o: objs) {
            auto c = o.second.find(GATT_CHR_IF);
            if(c == o.second.end() || c->second["Service"].s != svcPath || lower(c->second["UUID"].s) != chr) continue;
            Char ch;
            ch.path = o.first;
            for(auto& f: c->second["Flags"].strv) if(f == "write-without-response") ch.command = true;
            chars_.push_back(ch);
            return int(chars_.size()) - 1;
        }
        return -1;
    }

    bool write(int chr, const uint8_t* data, size_t len, bool withResponse) override {
        if(chr < 0 || chr >= int(chars_.size()) || bus_ == nullptr) return false;
        sd_bus_message* m = nullptr;
        if(sd_bus_message_new_method_call(bus_, &m, BLUEZ, chars_[chr].path.c_str(), GATT_CHR_IF, "WriteValue") < 0) return false;
        sd_bus_message_append_array(m, 'y', data, len);
        sd_bus_message_append(m, "a{sv}", 1, "type", "s", chars_[chr].command && !withResponse ? "command" : "request");
        sd_bus_error err = SD_BUS_ERROR_NULL;
        int r = sd_bus_call(bus_, m, 2000000, &err, nullptr);
        if(r < 0) {
            static unsigned long lastReport = 0;
            if(nowMS() - lastReport > 2000) { fprintf(stderr, "BLE: write failed: %s\n", err.message ? err.message : strerror(-r)); lastReport = nowMS(); }
        }
        sd_bus_error_free(&err);
        sd_bus_message_unref(m);
        return r >= 0;
    }

    // GattCharacteristic1.AcquireNotify: BlueZ hands over a socket that delivers one notification per read --
    // no D-Bus signals to dispatch
    bool subscribe(int chr) override {
        if(chr < 0 || chr >= int(chars_.size()) || bus_ == nullptr) return false;
        if(chars_[chr].notifyFd >= 0) return true;
        sd_bus_message *m = nullptr, *reply = nullptr;
        if(sd_bus_message_new_method_call(bus_, &m, BLUEZ, chars_[chr].path.c_str(), GATT_CHR_IF, "AcquireNotify") < 0) return false;
        sd_bus_message_append(m, "a{sv}", 0);
        sd_bus_error err = SD_BUS_ERROR_NULL;
        int r = sd_bus_call(bus_, m, 5000000, &err, &reply);
        sd_bus_message_unref(m);
        if(r < 0) {
            fprintf(stderr, "BLE: subscribing failed: %s\n", err.message ? err.message : strerror(-r));
            sd_bus_error_free(&err);
            return false;
        }
        sd_bus_error_free(&err);
        int fd = -1;
        uint16_t mtu = 0;
        r = sd_bus_message_read(reply, "hq", &fd, &mtu);
        if(r >= 0 && fd >= 0) fd = fcntl(fd, F_DUPFD_CLOEXEC, 3);   // the reply owns its descriptor
        sd_bus_message_unref(reply);
        if(r < 0 || fd < 0) { fprintf(stderr, "BLE: subscribing failed: no socket\n"); return false; }
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
        chars_[chr].notifyFd = fd;
        chars_[chr].mtu = mtu > 0 ? mtu : 512;
        return true;
    }

    bool receive(int chr, std::vector<uint8_t>& data) override {
        if(chr < 0 || chr >= int(chars_.size()) || chars_[chr].notifyFd < 0) return false;
        data.resize(chars_[chr].mtu);
        ssize_t n = read(chars_[chr].notifyFd, data.data(), data.size());
        if(n <= 0) { data.clear(); return false; }
        data.resize(size_t(n));
        return true;
    }

private:
    struct Value { std::string s; bool b = false; std::vector<std::string> strv; };
    typedef std::map<std::string, std::map<std::string, std::map<std::string, Value>>> Objects;   // path -> interface -> property
    struct Char { std::string path; bool command = false; int notifyFd = -1; uint16_t mtu = 0; };

    sd_bus* bus_ = nullptr;
    std::string adapter_, devPath_;
    bool connected_ = false;
    unsigned long connectedCheckMs_ = 0;
    std::vector<Char> chars_;

    int callWithTimeout(const char* path, const char* iface, const char* method, uint64_t usec, sd_bus_error* err) {
        sd_bus_message* m = nullptr;
        int r = sd_bus_message_new_method_call(bus_, &m, BLUEZ, path, iface, method);
        if(r < 0) return r;
        r = sd_bus_call(bus_, m, usec, err, nullptr);
        sd_bus_message_unref(m);
        return r;
    }

    bool startDiscovery() {
        sd_bus_message* m = nullptr;
        if(sd_bus_message_new_method_call(bus_, &m, BLUEZ, adapter_.c_str(), "org.bluez.Adapter1", "SetDiscoveryFilter") >= 0) {
            sd_bus_message_append(m, "a{sv}", 1, "Transport", "s", "le");
            sd_bus_call(bus_, m, 0, nullptr, nullptr);
            sd_bus_message_unref(m);
        }
        sd_bus_error err = SD_BUS_ERROR_NULL;
        int r = sd_bus_call_method(bus_, BLUEZ, adapter_.c_str(), "org.bluez.Adapter1", "StartDiscovery", &err, nullptr, "");
        bool ok = r >= 0 || (err.name && strstr(err.name, "InProgress"));
        if(!ok) fprintf(stderr, "BLE: scanning failed: %s\n", err.message ? err.message : strerror(-r));
        sd_bus_error_free(&err);
        return ok;
    }

    void stopDiscovery() {
        sd_bus_call_method(bus_, BLUEZ, adapter_.c_str(), "org.bluez.Adapter1", "StopDiscovery", nullptr, nullptr, "");
    }

    bool hasObject(const std::string& path) {
        Objects objs;
        return managedObjects(objs) && objs.count(path) && objs[path].count("org.bluez.Device1");
    }

    // org.freedesktop.DBus.ObjectManager.GetManagedObjects: a{oa{sa{sv}}}, keeping string, object path, bool and
    // string array values (all this needs)
    bool managedObjects(Objects& out) {
        sd_bus_message* reply = nullptr;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        int r = sd_bus_call_method(bus_, BLUEZ, "/", OBJMGR_IF, "GetManagedObjects", &err, &reply, "");
        if(r < 0) {
            fprintf(stderr, "BLE: BlueZ doesn't answer: %s\n", err.message ? err.message : strerror(-r));
            sd_bus_error_free(&err);
            return false;
        }
        sd_bus_error_free(&err);
        sd_bus_message_enter_container(reply, 'a', "{oa{sa{sv}}}");
        while(sd_bus_message_enter_container(reply, 'e', "oa{sa{sv}}") > 0) {
            const char* path = nullptr;
            sd_bus_message_read(reply, "o", &path);
            auto& ifaces = out[path ? path : ""];
            sd_bus_message_enter_container(reply, 'a', "{sa{sv}}");
            while(sd_bus_message_enter_container(reply, 'e', "sa{sv}") > 0) {
                const char* iface = nullptr;
                sd_bus_message_read(reply, "s", &iface);
                auto& props = ifaces[iface ? iface : ""];
                sd_bus_message_enter_container(reply, 'a', "{sv}");
                while(sd_bus_message_enter_container(reply, 'e', "sv") > 0) {
                    const char* name = nullptr;
                    sd_bus_message_read(reply, "s", &name);
                    Value& v = props[name ? name : ""];
                    const char* contents = nullptr;
                    char type = 0;
                    sd_bus_message_peek_type(reply, &type, &contents);
                    if(contents && (!strcmp(contents, "s") || !strcmp(contents, "o"))) {
                        const char* s = nullptr;
                        sd_bus_message_enter_container(reply, 'v', contents);
                        sd_bus_message_read_basic(reply, contents[0], &s);
                        sd_bus_message_exit_container(reply);
                        v.s = s ? s : "";
                    } else if(contents && !strcmp(contents, "b")) {
                        int b = 0;
                        sd_bus_message_read(reply, "v", "b", &b);
                        v.b = b != 0;
                    } else if(contents && !strcmp(contents, "as")) {
                        char** l = nullptr;
                        sd_bus_message_enter_container(reply, 'v', "as");
                        if(sd_bus_message_read_strv(reply, &l) >= 0 && l != nullptr) {
                            for(char** p = l; *p; p++) { v.strv.push_back(*p); free(*p); }
                            free(l);
                        }
                        sd_bus_message_exit_container(reply);
                    } else sd_bus_message_skip(reply, "v");
                    sd_bus_message_exit_container(reply);   // e
                }
                sd_bus_message_exit_container(reply);   // a{sv}
                sd_bus_message_exit_container(reply);   // e
            }
            sd_bus_message_exit_container(reply);   // a{sa{sv}}
            sd_bus_message_exit_container(reply);   // e
        }
        sd_bus_message_unref(reply);
        return true;
    }

    static bool parseAddress(const std::string& s, NodeAddr& addr) {
        unsigned b[6];
        if(sscanf(s.c_str(), "%x:%x:%x:%x:%x:%x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6) return false;
        uint8_t mac[6];
        for(int i = 0; i < 6; i++) mac[i] = uint8_t(b[i]);
        addr = NodeAddr();
        addr.fromMACAddress(mac);
        return true;
    }

    static std::string pathAddress(const NodeAddr& addr) {   // "AA_BB_CC_DD_EE_FF", as in BlueZ's object paths
        char buf[24];
        snprintf(buf, sizeof buf, "%02X_%02X_%02X_%02X_%02X_%02X", addr.byte[0], addr.byte[1], addr.byte[2], addr.byte[3], addr.byte[4], addr.byte[5]);
        return buf;
    }
};

} // namespace

BLECentral* bb::rmt::createBLECentral() {
    return new BlueZCentral;
}
