// MBLEBackend for macOS: CoreBluetooth. See src/MCS/BLE/BBRMBLEBackend.h for what a backend does.
//
// CoreBluetooth runs on its own dispatch queue; every call into it goes through that queue. macOS can't
// advertise anything but a name and service UUIDs (that's why Monaco/BLE carries the node ID in a service
// UUID), shows peers by a per-computer UUID instead of their address, and can't drop a central that
// connected to us (we just stop talking to it).
#import <CoreBluetooth/CoreBluetooth.h>
#import <Foundation/Foundation.h>

#include "BBRConfig.h"
#include "MCS/BLE/BBRMBLEBackend.h"
#include <cstdio>
#include <map>
#include <string>

using namespace bb::rmt;

class MacBackend;

@interface BBRBLEDelegate : NSObject <CBCentralManagerDelegate, CBPeripheralManagerDelegate, CBPeripheralDelegate>
@property (nonatomic, assign) MacBackend* owner;
@end

class MacBackend: public MBLEBackend {
public:
    // ---- MBLEBackend (application thread) ----

    bool begin(const std::string& name, const NodeAddr& ownId, EventFn fn) override {
        fn_ = fn;
        id_ = ownId;
        if(id_.isZero()) {
            uint8_t b[6];
            arc4random_buf(b, sizeof(b));
            b[0] = (b[0] & 0xfc) | 0x02; // locally administered, unicast: can't clash with a real address
            id_.fromMACAddress(b);
            ::printf("Monaco over BLE: no node ID set, using the random %s for this run\n", id_.toString().c_str());
        }
        queue_ = dispatch_queue_create("bbremotes.ble", DISPATCH_QUEUE_SERIAL);
        delegate_ = [BBRBLEDelegate new];
        delegate_.owner = this;
        serviceUUID_ = [CBUUID UUIDWithString:@(MBLE_SERVICE_UUID)];
        rxUUID_ = [CBUUID UUIDWithString:@(MBLE_RX_UUID)];
        txUUID_ = [CBUUID UUIDWithString:@(MBLE_TX_UUID)];
        idUUID_ = [CBUUID UUIDWithString:@(MBLE_ID_UUID)];
        central_ = [[CBCentralManager alloc] initWithDelegate:delegate_ queue:queue_];
        peripheral_ = [[CBPeripheralManager alloc] initWithDelegate:delegate_ queue:queue_];
        // Wait until Bluetooth is on (or clearly isn't): the first use may ask for the Bluetooth permission.
        for(int i = 0; i < 300; i++) {
            __block bool ready, failed;
            dispatch_sync(queue_, ^{
                ready = central_.state == CBManagerStatePoweredOn && peripheral_.state == CBManagerStatePoweredOn && serviceAdded_;
                failed = central_.state == CBManagerStateUnauthorized || central_.state == CBManagerStateUnsupported ||
                         central_.state == CBManagerStatePoweredOff;
            });
            if(ready) return true;
            if(failed) break;
            usleep(10000);
        }
        __block long state;
        dispatch_sync(queue_, ^{ state = (long)central_.state; });
        ::printf("Bluetooth is not available (%s)\n", state == CBManagerStateUnauthorized ? "no permission -- allow it in "
               "System Settings > Privacy & Security > Bluetooth for the terminal app" :
               state == CBManagerStatePoweredOff ? "switched off" : state == CBManagerStateUnsupported ? "not supported" :
               "not ready");
        return false;
    }

    void end() override {
        if(queue_ == nil) return;
        dispatch_sync(queue_, ^{
            [peripheral_ stopAdvertising];
            [central_ stopScan];
            for(auto& c: conns_) if(c.second.peripheral != nil) [central_ cancelPeripheralConnection:c.second.peripheral];
            conns_.clear();
            [peripheral_ removeAllServices];
        });
        central_ = nil;
        peripheral_ = nil;
        delegate_ = nil;
        queue_ = nil;
    }

    NodeAddr ownId() override { return id_; }

    bool advertise(const std::string& uuidRef, const std::string& nameRef) override {
        // Blocks capture references as references: copy first. The name gets at most 8 characters: flags,
        // the 128-bit UUID and a longer name exceed the 31 bytes of an advertisement, and macOS then moves the
        // UUID into its "overflow area", which only Apple devices can read.
        std::string uuid = uuidRef, name = nameRef.substr(0, 8);
        dispatch_async(queue_, ^{
            advUUID_ = uuid;
            advName_ = name;
            startAdvertising();
        });
        return true;
    }

    bool scan(bool on, bool aggressive) override {
        dispatch_async(queue_, ^{
            if(!on) { [central_ stopScan]; return; }
            lastSeen_.clear();
            // Duplicates on: advertisements are reported again (rate-limited below), so a node's current
            // address and roles stay known.
            [central_ scanForPeripheralsWithServices:nil options:@{CBCentralManagerScanOptionAllowDuplicatesKey: @YES}];
        });
        return true;
    }

    bool connect(const std::string& ref) override {
        __block bool ok = false;
        dispatch_sync(queue_, ^{
            NSString* key = @(ref.c_str());
            CBPeripheral* p = known_[key];
            if(p == nil) {
                NSUUID* uuid = [[NSUUID alloc] initWithUUIDString:key];
                if(uuid != nil) p = [central_ retrievePeripheralsWithIdentifiers:@[uuid]].firstObject;
            }
            if(p == nil) return;
            for(auto& c: conns_) if(c.second.peripheral == p) return; // already connecting or connected
            int id = nextConn_++;
            Conn c;
            c.peripheral = p;
            c.ref = ref;
            conns_[id] = c;
            p.delegate = delegate_;
            [central_ connectPeripheral:p options:nil];
            // CoreBluetooth never gives up by itself
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC), queue_, ^{
                auto it = conns_.find(id);
                if(it == conns_.end() || it->second.ready) return;
                [central_ cancelPeripheralConnection:it->second.peripheral];
                connectFailed(id);
            });
            ok = true;
        });
        return ok;
    }

    void disconnect(int conn) override {
        dispatch_async(queue_, ^{
            auto it = conns_.find(conn);
            if(it == conns_.end()) return;
            if(it->second.peripheral != nil) {
                [central_ cancelPeripheralConnection:it->second.peripheral]; // -> didDisconnectPeripheral
            } else {
                // A central that connected to us can't be dropped; stop talking to it.
                bool wasReady = it->second.ready;
                conns_.erase(it);
                if(wasReady) linkDown(conn);
            }
        });
    }

    bool send(int conn, const void* data, size_t len) override {
        NSData* d = [NSData dataWithBytes:data length:len];
        __block bool ok = false;
        dispatch_sync(queue_, ^{
            auto it = conns_.find(conn);
            if(it == conns_.end() || !it->second.ready) return;
            Conn& c = it->second;
            if(c.peripheral != nil) {
                if(!c.peripheral.canSendWriteWithoutResponse) return; // full: drop, fresh data follows
                [c.peripheral writeValue:d forCharacteristic:c.rx type:CBCharacteristicWriteWithoutResponse];
                ok = true;
            } else {
                ok = [peripheral_ updateValue:d forCharacteristic:tx_ onSubscribedCentrals:@[c.central]];
            }
        });
        return ok;
    }

    // ---- CoreBluetooth callbacks (on queue_) ----

    void peripheralManagerState() {
        if(peripheral_.state != CBManagerStatePoweredOn || serviceAdded_) return;
        rxChar_ = [[CBMutableCharacteristic alloc] initWithType:rxUUID_
            properties:CBCharacteristicPropertyWrite | CBCharacteristicPropertyWriteWithoutResponse value:nil
            permissions:CBAttributePermissionsWriteable];
        tx_ = [[CBMutableCharacteristic alloc] initWithType:txUUID_ properties:CBCharacteristicPropertyNotify
            value:nil permissions:CBAttributePermissionsReadable];
        idChar_ = [[CBMutableCharacteristic alloc] initWithType:idUUID_
            properties:CBCharacteristicPropertyRead | CBCharacteristicPropertyWrite value:nil
            permissions:CBAttributePermissionsReadable | CBAttributePermissionsWriteable];
        CBMutableService* svc = [[CBMutableService alloc] initWithType:serviceUUID_ primary:YES];
        svc.characteristics = @[rxChar_, tx_, idChar_];
        [peripheral_ addService:svc];
    }

    void serviceAdded(NSError* error) {
        if(error != nil) { ::printf("Could not add the Monaco BLE service: %s\n", error.localizedDescription.UTF8String); return; }
        serviceAdded_ = true;
        startAdvertising();
    }

    void discovered(CBPeripheral* p, NSDictionary* adv) {
        NSMutableArray* uuids = [NSMutableArray array];
        if(adv[CBAdvertisementDataServiceUUIDsKey]) [uuids addObjectsFromArray:adv[CBAdvertisementDataServiceUUIDsKey]];
        if(adv[CBAdvertisementDataOverflowServiceUUIDsKey]) [uuids addObjectsFromArray:adv[CBAdvertisementDataOverflowServiceUUIDsKey]];
        MBLEEvent e;
        e.type = MBLEEvent::SCAN_RESULT;
        for(CBUUID* u in uuids) {
            std::string s = u.UUIDString.lowercaseString.UTF8String;
            if(s.compare(0, strlen(MBLE_ADV_PREFIX), MBLE_ADV_PREFIX) == 0) e.uuids.push_back(s);
        }
        if(e.uuids.empty()) return;
        e.ref = p.identifier.UUIDString.UTF8String;
        unsigned long now = (unsigned long)(CFAbsoluteTimeGetCurrent() * 1000);
        auto& last = lastSeen_[e.ref];
        if(last.uuid == e.uuids[0] && now - last.ms < 1000) return; // at most once a second, unless it changed
        last.uuid = e.uuids[0];
        last.ms = now;
        known_[p.identifier.UUIDString] = p;
        NSString* name = adv[CBAdvertisementDataLocalNameKey] ?: p.name;
        if(name != nil) e.name = name.UTF8String;
        fn_(e);
    }

    void connected(CBPeripheral* p) {
        if(connOf(p) < 0) { [central_ cancelPeripheralConnection:p]; return; }
        [p discoverServices:@[serviceUUID_]];
    }

    void servicesDiscovered(CBPeripheral* p) {
        for(CBService* s in p.services) {
            if([s.UUID isEqual:serviceUUID_]) { [p discoverCharacteristics:@[rxUUID_, txUUID_, idUUID_] forService:s]; return; }
        }
        failSetup(p);
    }

    void characteristicsDiscovered(CBPeripheral* p, CBService* s) {
        int id = connOf(p);
        if(id < 0) return;
        Conn& c = conns_[id];
        for(CBCharacteristic* ch in s.characteristics) {
            if([ch.UUID isEqual:rxUUID_]) c.rx = ch;
            else if([ch.UUID isEqual:txUUID_]) c.tx = ch;
            else if([ch.UUID isEqual:idUUID_]) c.idc = ch;
        }
        if(c.rx == nil || c.tx == nil || c.idc == nil) { failSetup(p); return; }
        [p readValueForCharacteristic:c.idc];   // 1. the peer's ID
    }

    void valueUpdated(CBPeripheral* p, CBCharacteristic* ch) {
        int id = connOf(p);
        if(id < 0) return;
        Conn& c = conns_[id];
        if(ch == c.idc && !c.idKnown) {
            if(ch.value.length != 6) { failSetup(p); return; }
            c.peer.fromMACAddress((const uint8_t*)ch.value.bytes);
            c.idKnown = true;
            [p writeValue:[NSData dataWithBytes:id_.byte length:6] forCharacteristic:c.idc
                     type:CBCharacteristicWriteWithResponse];   // 2. ours
        } else if(ch == c.tx && c.ready) {
            MBLEEvent e;
            e.type = MBLEEvent::DATA;
            e.conn = id;
            e.data.assign((const uint8_t*)ch.value.bytes, (const uint8_t*)ch.value.bytes + ch.value.length);
            fn_(e);
        }
    }

    void valueWritten(CBPeripheral* p, CBCharacteristic* ch, NSError* error) {
        int id = connOf(p);
        if(id < 0) return;
        if(error != nil) { failSetup(p); return; }
        if(ch == conns_[id].idc) [p setNotifyValue:YES forCharacteristic:conns_[id].tx];   // 3. subscribe
    }

    void notifyStateUpdated(CBPeripheral* p, CBCharacteristic* ch, NSError* error) {
        int id = connOf(p);
        if(id < 0) return;
        Conn& c = conns_[id];
        if(ch != c.tx) return;
        if(error != nil || !ch.isNotifying) { failSetup(p); return; }
        c.ready = true;
        MBLEEvent e;
        e.type = MBLEEvent::LINK_READY;
        e.conn = id;
        e.peerId = c.peer;
        e.weConnected = true;
        fn_(e);
    }

    void disconnected(CBPeripheral* p) {
        int id = connOf(p);
        if(id < 0) return;
        bool wasReady = conns_[id].ready;
        if(wasReady) { conns_.erase(id); linkDown(id); }
        else connectFailed(id);
    }

    // Peripheral role: centrals that connected to us
    void readRequest(CBATTRequest* r) {
        if(![r.characteristic.UUID isEqual:idUUID_] || r.offset > 6) {
            [peripheral_ respondToRequest:r withResult:CBATTErrorReadNotPermitted];
            return;
        }
        r.value = [[NSData dataWithBytes:id_.byte length:6] subdataWithRange:NSMakeRange(r.offset, 6 - r.offset)];
        [peripheral_ respondToRequest:r withResult:CBATTErrorSuccess];
    }

    void writeRequests(NSArray<CBATTRequest*>* requests) {
        for(CBATTRequest* r in requests) {
            int id = connOfCentral(r.central, true);
            Conn& c = conns_[id];
            if([r.characteristic.UUID isEqual:idUUID_]) {
                if(r.value.length == 6) {
                    c.peer.fromMACAddress((const uint8_t*)r.value.bytes);
                    c.idKnown = true;
                    checkCentralReady(id);
                }
            } else if([r.characteristic.UUID isEqual:rxUUID_] && c.ready) {
                MBLEEvent e;
                e.type = MBLEEvent::DATA;
                e.conn = id;
                e.data.assign((const uint8_t*)r.value.bytes, (const uint8_t*)r.value.bytes + r.value.length);
                fn_(e);
            }
        }
        [peripheral_ respondToRequest:requests.firstObject withResult:CBATTErrorSuccess];
    }

    void subscribed(CBCentral* central, bool on) {
        int id = connOfCentral(central, on);
        if(id < 0) return;
        if(on) {
            conns_[id].subscribed = true;
            checkCentralReady(id);
        } else {
            bool wasReady = conns_[id].ready;
            conns_.erase(id);
            if(wasReady) linkDown(id);
        }
    }

private:
    struct Conn {
        CBPeripheral* peripheral = nil;     // we are central
        CBCharacteristic *rx = nil, *tx = nil, *idc = nil;
        std::string ref;
        CBCentral* central = nil;           // they are central
        bool subscribed = false;
        bool idKnown = false, ready = false;
        NodeAddr peer = {};
    };
    std::map<int, Conn> conns_;
    int nextConn_ = 0;
    EventFn fn_;
    NodeAddr id_ = {};
    dispatch_queue_t queue_ = nil;
    BBRBLEDelegate* delegate_ = nil;
    CBCentralManager* central_ = nil;
    CBPeripheralManager* peripheral_ = nil;
    CBUUID *serviceUUID_, *rxUUID_, *txUUID_, *idUUID_;
    CBMutableCharacteristic *rxChar_ = nil, *tx_ = nil, *idChar_ = nil;
    bool serviceAdded_ = false;
    std::string advUUID_, advName_;
    NSMutableDictionary<NSString*, CBPeripheral*>* known_ = [NSMutableDictionary dictionary];
    struct Seen { std::string uuid; unsigned long ms = 0; };
    std::map<std::string, Seen> lastSeen_;

    void startAdvertising() {
        if(!serviceAdded_ || advUUID_.empty()) return;
        [peripheral_ stopAdvertising];
        [peripheral_ startAdvertising:@{CBAdvertisementDataLocalNameKey: @(advName_.c_str()),
                                        CBAdvertisementDataServiceUUIDsKey: @[[CBUUID UUIDWithString:@(advUUID_.c_str())]]}];
    }

    int connOf(CBPeripheral* p) {
        for(auto& c: conns_) if(c.second.peripheral == p) return c.first;
        return -1;
    }

    int connOfCentral(CBCentral* central, bool create) {
        for(auto& c: conns_) if(c.second.central != nil && [c.second.central.identifier isEqual:central.identifier]) return c.first;
        if(!create) return -1;
        int id = nextConn_++;
        conns_[id].central = central;
        return id;
    }

    void checkCentralReady(int id) {
        Conn& c = conns_[id];
        if(c.ready || !c.idKnown || !c.subscribed) return;
        c.ready = true;
        MBLEEvent e;
        e.type = MBLEEvent::LINK_READY;
        e.conn = id;
        e.peerId = c.peer;
        e.weConnected = false;
        fn_(e);
    }

    void failSetup(CBPeripheral* p) { [central_ cancelPeripheralConnection:p]; }

    void connectFailed(int id) {
        auto it = conns_.find(id);
        if(it == conns_.end()) return;
        MBLEEvent e;
        e.type = MBLEEvent::CONNECT_FAILED;
        e.ref = it->second.ref;
        conns_.erase(it);
        fn_(e);
    }

    void linkDown(int id) {
        MBLEEvent e;
        e.type = MBLEEvent::LINK_DOWN;
        e.conn = id;
        fn_(e);
    }
};

@implementation BBRBLEDelegate
- (void)centralManagerDidUpdateState:(CBCentralManager*)central {}
- (void)peripheralManagerDidUpdateState:(CBPeripheralManager*)peripheral { self.owner->peripheralManagerState(); }
- (void)peripheralManager:(CBPeripheralManager*)peripheral didAddService:(CBService*)service error:(NSError*)error {
    self.owner->serviceAdded(error);
}
- (void)peripheralManagerDidStartAdvertising:(CBPeripheralManager*)peripheral error:(NSError*)error {
    if(error != nil) ::printf("BLE advertising failed: %s\n", error.localizedDescription.UTF8String);
}
- (void)centralManager:(CBCentralManager*)central didDiscoverPeripheral:(CBPeripheral*)peripheral
     advertisementData:(NSDictionary<NSString*, id>*)advertisementData RSSI:(NSNumber*)RSSI {
    self.owner->discovered(peripheral, advertisementData);
}
- (void)centralManager:(CBCentralManager*)central didConnectPeripheral:(CBPeripheral*)peripheral {
    self.owner->connected(peripheral);
}
- (void)centralManager:(CBCentralManager*)central didFailToConnectPeripheral:(CBPeripheral*)peripheral error:(NSError*)error {
    self.owner->disconnected(peripheral);
}
- (void)centralManager:(CBCentralManager*)central didDisconnectPeripheral:(CBPeripheral*)peripheral error:(NSError*)error {
    self.owner->disconnected(peripheral);
}
- (void)peripheral:(CBPeripheral*)peripheral didDiscoverServices:(NSError*)error { self.owner->servicesDiscovered(peripheral); }
- (void)peripheral:(CBPeripheral*)peripheral didDiscoverCharacteristicsForService:(CBService*)service error:(NSError*)error {
    self.owner->characteristicsDiscovered(peripheral, service);
}
- (void)peripheral:(CBPeripheral*)peripheral didUpdateValueForCharacteristic:(CBCharacteristic*)characteristic error:(NSError*)error {
    if(error == nil) self.owner->valueUpdated(peripheral, characteristic);
}
- (void)peripheral:(CBPeripheral*)peripheral didWriteValueForCharacteristic:(CBCharacteristic*)characteristic error:(NSError*)error {
    self.owner->valueWritten(peripheral, characteristic, error);
}
- (void)peripheral:(CBPeripheral*)peripheral didUpdateNotificationStateForCharacteristic:(CBCharacteristic*)characteristic
             error:(NSError*)error {
    self.owner->notifyStateUpdated(peripheral, characteristic, error);
}
- (void)peripheralManager:(CBPeripheralManager*)peripheral didReceiveReadRequest:(CBATTRequest*)request {
    self.owner->readRequest(request);
}
- (void)peripheralManager:(CBPeripheralManager*)peripheral didReceiveWriteRequests:(NSArray<CBATTRequest*>*)requests {
    self.owner->writeRequests(requests);
}
- (void)peripheralManager:(CBPeripheralManager*)peripheral central:(CBCentral*)central
    didSubscribeToCharacteristic:(CBCharacteristic*)characteristic {
    self.owner->subscribed(central, true);
}
- (void)peripheralManager:(CBPeripheralManager*)peripheral central:(CBCentral*)central
    didUnsubscribeFromCharacteristic:(CBCharacteristic*)characteristic {
    self.owner->subscribed(central, false);
}
@end

MBLEBackend* bb::rmt::createPlatformMBLEBackend() {
    return new MacBackend;
}

// The commercial droid protocols (Droid Depot, Sphero) need a BLE central; macOS doesn't have one yet (CoreBluetooth
// would do it), so their init() fails here. Linux has one (ble_bluez.cpp).
#include "CommercialBLE/BBRBLECentral.h"
bb::rmt::BLECentral* bb::rmt::createBLECentral() {
    return nullptr;
}
