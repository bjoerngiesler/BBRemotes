// ESP-NOW encryption probe. Serial commands (one per line), answers start with "OK", "ERR" or "RX":
//   mac                          -> OK <own mac>
//   pmk <32 hex>                 set the primary master key
//   peer <mac> <0|1> [lmk hex]   add or modify a peer, encrypted or not
//   del <mac>                    remove a peer
//   send <mac|ff> <text>         send (ff:ff:.. = broadcast; added as unencrypted peer if missing)
//   maxenc                       how many encrypted peers can be added (fake addresses, removed again)
//   pbkdf2 <password>            derive a pairing key, print it and the time
// Received frames: RX <src mac> <text>
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "BBRCrypto.h"

static bool parseMac(const String& s, uint8_t mac[6]) {
    if(s == "ff") { memset(mac, 0xff, 6); return true; }
    int v[6];
    if(sscanf(s.c_str(), "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return false;
    for(int i = 0; i < 6; i++) mac[i] = v[i];
    return true;
}
static bool parseHex16(const String& s, uint8_t out[16]) {
    bb::rmt::PairingKey k = bb::rmt::PairingKey::fromHex(s.c_str());
    if(!k.valid) return false;
    memcpy(out, k.bytes, 16);
    return true;
}

static void onRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
    char buf[251];
    int n = len < 250 ? len : 250;
    memcpy(buf, data, n); buf[n] = 0;
    const uint8_t* m = info->src_addr;
    Serial.printf("RX %02x:%02x:%02x:%02x:%02x:%02x %s\n", m[0], m[1], m[2], m[3], m[4], m[5], buf);
}

static void onSent(const wifi_tx_info_t* info, esp_now_send_status_t st) { Serial.printf("TX %s\n", st == ESP_NOW_SEND_SUCCESS ? "acked" : "not acked"); }

void setup() {
    Serial.begin(115200);
    WiFi.mode(WIFI_STA);
    esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
    if(esp_now_init() != ESP_OK) Serial.println("ERR esp_now_init");
    esp_now_register_recv_cb(onRecv);
    esp_now_register_send_cb(onSent);
    Serial.println("READY");
}

static void command(String line) {
    line.trim();
    int sp = line.indexOf(' ');
    String cmd = sp < 0 ? line : line.substring(0, sp), rest = sp < 0 ? "" : line.substring(sp + 1);
    if(cmd == "mac") { Serial.printf("OK %s\n", WiFi.macAddress().c_str()); return; }
    if(cmd == "chan") { uint8_t c; wifi_second_chan_t s2; esp_wifi_get_channel(&c, &s2); int8_t pw; esp_wifi_get_max_tx_power(&pw); Serial.printf("OK chan %d power %d\n", c, pw); return; }
    if(cmd == "pmk") {
        uint8_t k[16];
        if(!parseHex16(rest, k)) { Serial.println("ERR key"); return; }
        Serial.printf("%s pmk %d\n", esp_now_set_pmk(k) == ESP_OK ? "OK" : "ERR", 0);
        return;
    }
    if(cmd == "peer") {
        // peer <mac> <0|1> [lmk]
        String a = rest, b, c;
        int s1 = a.indexOf(' '); b = a.substring(s1 + 1); a = a.substring(0, s1);
        int s2 = b.indexOf(' '); if(s2 >= 0) { c = b.substring(s2 + 1); b = b.substring(0, s2); }
        esp_now_peer_info_t p = {};
        if(!parseMac(a, p.peer_addr)) { Serial.println("ERR mac"); return; }
        p.channel = 0; p.ifidx = WIFI_IF_STA;
        p.encrypt = b == "1";
        if(p.encrypt && !parseHex16(c, p.lmk)) { Serial.println("ERR lmk"); return; }
        esp_err_t e = esp_now_is_peer_exist(p.peer_addr) ? esp_now_mod_peer(&p) : esp_now_add_peer(&p);
        Serial.printf("%s peer %s\n", e == ESP_OK ? "OK" : "ERR", esp_err_to_name(e));
        return;
    }
    if(cmd == "del") {
        uint8_t m[6];
        if(!parseMac(rest, m)) { Serial.println("ERR mac"); return; }
        esp_err_t e = esp_now_del_peer(m);
        Serial.printf("%s del %s\n", e == ESP_OK ? "OK" : "ERR", esp_err_to_name(e));
        return;
    }
    if(cmd == "send") {
        int s1 = rest.indexOf(' ');
        uint8_t m[6];
        if(s1 < 0 || !parseMac(rest.substring(0, s1), m)) { Serial.println("ERR mac"); return; }
        if(!esp_now_is_peer_exist(m)) {
            esp_now_peer_info_t p = {}; memcpy(p.peer_addr, m, 6); p.channel = 0; p.ifidx = WIFI_IF_STA; p.encrypt = false;
            esp_now_add_peer(&p);
        }
        String text = rest.substring(s1 + 1);
        esp_err_t e = esp_now_send(m, (const uint8_t*)text.c_str(), text.length());
        Serial.printf("%s send %s\n", e == ESP_OK ? "OK" : "ERR", esp_err_to_name(e));
        return;
    }
    if(cmd == "maxenc") {
        int n = 0;
        esp_now_peer_info_t p = {};
        p.channel = 0; p.ifidx = WIFI_IF_STA; p.encrypt = true;
        memset(p.lmk, 0x5a, 16);
        for(int i = 0; i < 30; i++) {
            uint8_t m[6] = {0x02, 0x00, 0x00, 0x00, 0x00, uint8_t(i)};
            memcpy(p.peer_addr, m, 6);
            if(esp_now_add_peer(&p) != ESP_OK) break;
            n++;
        }
        for(int i = 0; i < n; i++) { uint8_t m[6] = {0x02, 0, 0, 0, 0, uint8_t(i)}; esp_now_del_peer(m); }
        esp_now_peer_num_t num; esp_now_get_peer_num(&num);
        Serial.printf("OK maxenc %d (now %d peers, %d encrypted)\n", n, num.total_num, num.encrypt_num);
        return;
    }
    if(cmd == "pbkdf2") {
        unsigned long t0 = micros();
        bb::rmt::PairingKey k = bb::rmt::PairingKey::fromPassword(rest.c_str());
        unsigned long t1 = micros();
        Serial.printf("OK pbkdf2 %s %08lx %lu us\n", k.toHex().c_str(), (unsigned long)k.keyID(), t1 - t0);
        return;
    }
    Serial.println("ERR unknown");
}

void loop() {
    static String line;
    while(Serial.available()) {
        char c = Serial.read();
        if(c == '\n') { command(line); line = ""; }
        else if(c != '\r') line += c;
    }
    delay(1);
}
