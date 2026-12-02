// Hardware test for BBRemotes per-block storage on ESP32 with real NVS. Run via test/hardware/run.py.
// Phase 1 stores 16 protocols and restarts; phase 2 verifies after the real reboot.
// Uses its own NVS namespace "bbrtest" -- never touches Monaco Remotes' "rss".
#include <LibBBRemotes.h>
#include <nvs_flash.h>
#include <nvs.h>

using namespace bb::rmt;
typedef ProtocolFactory PF;

static const char* NS = "bbrtest";
static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if(c) Serial.printf("  ok    %s\n", #c); else { failures++; Serial.printf("  FAIL  %s  (line %d)\n", #c, __LINE__); } } while(0)

// ---- Same mapping as Monaco Remotes' RemoteSubsys::memoryRead/memoryWrite (minus its 1 s delay) ----
static void storageKey(uint8_t index, char key[NVS_KEY_NAME_MAX_SIZE]) {
    if(index == PF::STORAGE_DIRECTORY_INDEX) snprintf(key, NVS_KEY_NAME_MAX_SIZE, "proto_dir");
    else snprintf(key, NVS_KEY_NAME_MAX_SIZE, "proto_%u", (unsigned int)index);
}

static bool memoryRead(uint8_t index, void* data, size_t size) {
    nvs_handle_t h; char key[NVS_KEY_NAME_MAX_SIZE]; storageKey(index, key);
    if(nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return false;
    size_t stored = size;
    esp_err_t err = nvs_get_blob(h, key, data, &stored);
    nvs_close(h);
    return err == ESP_OK && stored == size;
}

static unsigned long writeMicros = 0; static int writeCount = 0;
static bool memoryWrite(uint8_t index, const void* data, size_t size) {
    unsigned long t0 = micros();
    nvs_handle_t h; char key[NVS_KEY_NAME_MAX_SIZE]; storageKey(index, key);
    if(nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return false;
    esp_err_t err = nvs_set_blob(h, key, data, size);
    if(err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    writeMicros += micros() - t0; writeCount++;
    if(err != ESP_OK) Serial.printf("  write %s failed: %s\n", key, esp_err_to_name(err));
    return err == ESP_OK;
}

static int getPhase() {
    nvs_handle_t h; int32_t phase = 0;
    if(nvs_open(NS, NVS_READONLY, &h) == ESP_OK) { nvs_get_i32(h, "phase", &phase); nvs_close(h); }
    return phase;
}
static void setPhase(int32_t phase) {
    nvs_handle_t h;
    if(nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) { nvs_set_i32(h, "phase", phase); nvs_commit(h); nvs_close(h); }
}

// Distinct, checkable content per protocol: i%8+1 paired nodes, 5*(n+1) mixes for node n (at most 180 mappings < 254), node name "N<i>".
static void buildProtocol(Protocol* p, int i) {
    p->init("N" + std::to_string(i));
    for(int n=0; n<=i % 8; n++) {
        NodeDescription d = {};
        uint8_t mac[6] = {0x42, uint8_t(i), 0, 0, 0, uint8_t(n)};
        d.addr.fromMACAddress(mac);
        d.name = "Node" + std::to_string(n);
        d.isReceiver = true;
        p->Protocol::pairWith(d);
        for(int m=0; m<5*(n+1); m++) p->mixManager(d.addr).setMix(m, AxisMix((m+i) % 19, INTERP_LIN_CENTERED));
    }
}

static bool verifyProtocol(Protocol* p, int i) {
    if(p == nullptr) return false;
    if(p->nodeName() != "N" + std::to_string(i)) return false;
    if((int)p->pairedNodes().size() != i % 8 + 1) return false;
    for(int n=0; n<=i % 8; n++) {
        const NodeDescription& d = p->pairedNodes()[n];
        if(d.addr.byte[1] != uint8_t(i) || d.addr.byte[5] != uint8_t(n)) return false;
        MixManager& mm = p->mixManager(d.addr);
        int expected = 5*(n+1);
        if(mm.numMixes() != expected) return false;
        if(mm.mixForInput(expected-1).axis1 != ((expected-1+i) % 19)) return false;
    }
    return true;
}

static Protocol* freshProtocol() {
    Protocol* old = PF::getOrCreateProtocol(MONACO_ESPNOW);
    PF::destroyProtocol(&old);
    return PF::getOrCreateProtocol(MONACO_ESPNOW);
}

void setup() {
    Serial.begin(115200);
    unsigned long t = millis();
    while(!Serial && millis() - t < 5000) delay(10);
    delay(1500);

    if(nvs_flash_init() != ESP_OK) { nvs_flash_erase(); nvs_flash_init(); }
    PF::setMemoryReadFunction(memoryRead);
    PF::setMemoryWriteFunction(memoryWrite);
    const int N = PF::maxProtocolSlots();

    int phase = getPhase();
    Serial.printf("\n=== BBRemotes storage hardware test, phase %d ===\n", phase == 0 ? 1 : 2);
    Serial.printf("StorageDirectory %u bytes, StorageBlock %u bytes, %d slots\n",
                  (unsigned)sizeof(StorageDirectory), (unsigned)sizeof(StorageBlock), N);
    Serial.printf("Free heap %u, largest block %u, min free so far %u\n",
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap(), ESP.getMinFreeHeap());

    if(phase == 0) {
        PF::eraseAll();
        CHECK(PF::commit());
        unsigned long t0 = millis();
        for(int i=0; i<N; i++) {
            Protocol* p = freshProtocol();
            buildProtocol(p, i);
            CHECK(PF::storeProtocol("proto" + std::to_string(i), p));
        }
        CHECK(PF::storeProtocol("onetoomany", freshProtocol()) == false);
        CHECK(PF::setLastUsedProtocolName("proto3"));
        CHECK(PF::commit());
        Serial.printf("Stored %d protocols in %lu ms (%d NVS writes, avg %lu us each)\n",
                      N, millis() - t0, writeCount, writeCount ? writeMicros / writeCount : 0);
        Serial.printf("Min free heap during phase 1: %u\n", ESP.getMinFreeHeap());
        Serial.printf("PHASE1 %s (%d checks, %d failures) -- restarting\n", failures ? "FAILED" : "OK", checks, failures);
        setPhase(failures ? 9 : 1);
        Serial.flush(); delay(500);
        ESP.restart();
    }

    if(phase == 1) {
        Serial.println("After real reboot: verifying");
        std::vector<std::string> names = PF::storedProtocolNames();
        CHECK((int)names.size() == N);
        CHECK(PF::lastUsedProtocolName() == "proto3");
        unsigned long t0 = millis();
        int good = 0;
        for(int i=0; i<N; i++) {
            Protocol* old = PF::getOrCreateProtocol(MONACO_ESPNOW); PF::destroyProtocol(&old);
            if(verifyProtocol(PF::loadProtocol("proto" + std::to_string(i)), i)) good++;
            else Serial.printf("  proto%d did not verify\n", i);
        }
        CHECK(good == N);
        Serial.printf("Loaded and verified %d protocols in %lu ms\n", good, millis() - t0);

        // Corrupt slot 5 directly in NVS: only proto5 may be lost.
        StorageDirectory dir;
        CHECK(memoryRead(PF::STORAGE_DIRECTORY_INDEX, &dir, sizeof dir));
        int s5 = dir.findSlot("proto5");
        CHECK(s5 >= 0);
        StorageBlock* b = new StorageBlock();
        CHECK(memoryRead(uint8_t(s5), b, sizeof(StorageBlock)));
        ((uint8_t*)b)[200] ^= 0xa5;
        CHECK(memoryWrite(uint8_t(s5), b, sizeof(StorageBlock)));
        delete b;
        CHECK(PF::loadProtocol("proto5") == nullptr);
        { Protocol* old = PF::getOrCreateProtocol(MONACO_ESPNOW); PF::destroyProtocol(&old); }
        CHECK(verifyProtocol(PF::loadProtocol("proto6"), 6));
        PF::printStorage(); // must survive the bad block

        // Erase, overwrite, and clean up.
        CHECK(PF::eraseProtocol("proto5"));
        CHECK(PF::storeProtocol("fresh", freshProtocol()));
        CHECK(PF::commit());
        names = PF::storedProtocolNames();
        CHECK((int)names.size() == N);
        CHECK(PF::eraseAll());
        CHECK(PF::commit());
        CHECK(PF::storedProtocolNames().empty());

        Serial.printf("Min free heap over the whole test: %u (free now %u)\n", ESP.getMinFreeHeap(), ESP.getFreeHeap());
        Serial.printf("RESULT %s (%d checks, %d failures)\n", failures ? "FAILED" : "PASSED", checks, failures);
        nvs_handle_t h;
        if(nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) { nvs_erase_all(h); nvs_commit(h); nvs_close(h); } // leave NVS clean
        Serial.println("ALL DONE");
        return;
    }

    if(phase == 9) {
        Serial.println("RESULT FAILED in phase 1 (see log of the previous boot)");
        setPhase(0);
        Serial.println("ALL DONE");
    }
}

void loop() { delay(1000); }
