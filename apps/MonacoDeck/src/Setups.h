// Droid setups: how to reach one droid -- the transport, for a satellite transceiver also its USB port, protocol and
// channel -- and, in a file of its own, the pairing and (for commercial droids) the mixes. Same idea as the Monaco
// Remotes' stored protocols (see doc/menu-structure.md). Each setup lives in <settings>/setups/<id>.txt, its
// pairing in <id>.bin; the description also holds the model the builder chose for this droid; the id never changes, so renaming a setup only rewrites its .txt.
#pragma once

#include <map>
#include <string>
#include <vector>

struct DroidSetup {
    enum Transport { NETWORK, SATELLITE, BLUETOOTH, DROIDDEPOT, SPHERO, PLUGIN };
    std::string id;            // file name in the setups folder, fixed
    std::string name;          // shown; unique among the setups
    int transport = NETWORK;   // NETWORK: Monaco over UDP; SATELLITE: Monaco through a satellite transceiver on USB;
                               // BLUETOOTH: Monaco over BLE; DROIDDEPOT, SPHERO: those droids over BLE; PLUGIN: a
                               // plugin's transport (doc/plugins.md)
    std::string plugin;        // PLUGIN: the transport's id, "<plugin>/<transport>"
    std::map<std::string, std::string> pluginSettings;   // PLUGIN: its settings (DeckSettingField keys), as entered
    std::string satDevice;     // SATELLITE: the USB serial port
    std::string satRadio;      // SATELLITE: empty = a SatBridge board (radio as flashed); else a Monaco remote as the
    int satChannel = 0;        // bridge, switched to this radio ("espnow", "xbee", "ble", "udp") and channel (0: default)
    std::string pairingKey;    // this droid's own password's key (hex; never the password); empty: the default password
    std::vector<std::string> pinnedActions;   // the droid's actions shown as buttons on the main screen ("Group/Name")
    std::string paddleAction[4];              // the action on the back buttons L4, L5, R4, R5 ("Group/Name"; "": none)
    // The model the stage shows for this droid, whatever the droid names: a URDF model (.../model.urdf) or a single
    // OBJ/STL file (with its up axis and quarter turns); empty: the droid's own model ("Automatic")
    std::string model;
    bool modelZUp = false;
    int modelTurns = 0;
    // A camera on the droid, shown on the main screen (not through Monaco: CameraFeed). For now a network camera's
    // URL (MJPEG stream or JPEG snapshot); a USB frame grabber may come as another source.
    bool camera = false;
    std::string cameraUrl;
    std::string skin;          // the skin's folder (Skin.h); empty: your default skin
    // What the droid announced the last time it was connected (DroidInfo): its model, type and variant. The
    // droid list shows that model ("Automatic") while the droid isn't connected.
    std::string droidModel, droidVariant;
    std::string droidName;     // the name it announced, if it differs from `name` (the list shows "name (droidName)")
    int droidType = -1;        // -1: not known yet
    bool modelInherited = false;   // loaded from a setup file without a model line (made before models per droid):
                                   // main gives it the app's model choice once
};

namespace Setups {
    //! Protocol choices for a satellite transceiver: the radio to switch a Monaco remote to ("" = SatBridge board)
    extern const char* const SAT_RADIOS[5];
    extern const char* const SAT_RADIO_NAMES[5];

    //! "Wi-Fi", "Bluetooth", "Satellite, Monaco remote with XBee", ...
    std::string transportName(const DroidSetup& s);
    //! A short badge for lists: "Wi-Fi", "BLE", "Sat XBee", "Droid Depot", "Sphero", a plugin transport's badge
    std::string transportBadge(const DroidSetup& s);
    //! A PLUGIN setup whose transport no loaded plugin offers (removed, or refused after an update). It stays, with
    //! its pairing, and works again once the plugin is back.
    bool pluginMissing(const DroidSetup& s);

    //! All setups in dir, sorted by name
    std::vector<DroidSetup> load(const std::string& dir);
    bool save(const std::string& dir, const DroidSetup& s);
    //! Removes the setup's files (description and pairing)
    void remove(const std::string& dir, const std::string& id);
    std::string pairingFile(const std::string& dir, const std::string& id);
    //! Copies the pairing (and mixes) of one setup to another; false if there is none yet
    bool copyPairing(const std::string& dir, const std::string& fromId, const std::string& toId);
    //! An id no setup in dir uses
    std::string newId(const std::string& dir);
    //! base, or base-2, base-3, ... if another setup (not exceptId) has that name already
    std::string uniqueName(const std::vector<DroidSetup>& setups, const std::string& base, const std::string& exceptId = "");

    //! First start with setups: the per-transport pairing files of older versions (pairing-udp.bin, ...) become
    //! setups named after their transport; the one for `legacy` (the transport the old settings chose) is created
    //! even without a pairing file, so its port and bridge choice survive. Returns the id of that one, or "".
    std::string migrate(const std::string& prefDir, const std::string& dir, const DroidSetup& legacy, bool haveLegacy);
}
