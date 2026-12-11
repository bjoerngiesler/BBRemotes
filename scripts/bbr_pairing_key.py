"""
bbr_pairing_key.py -- turns the builder's password into the 128-bit pairing key and hands it to the compiler as
BBR_PAIRING_KEY (32 hex digits). The password itself never reaches the firmware.

As a PlatformIO script it runs by itself: library.json names it as the library's extraScript, so every project
that uses BBRemotes gets it, and the define reaches the library's sources (src/MCS/BBRMProtocol.cpp reads it).

  - The password is the first line of bbr_password.txt in the project folder (next to platformio.ini). Leading
    and trailing whitespace is ignored. Keep the file out of git (.gitignore: bbr_password.txt).
  - Missing file: the build stops -- a droid without a key can't be paired. A project whose nodes can get the
    key at runtime (the Monaco remotes: password entered on the remote) sets
        custom_bbr_password = optional
    in its platformio.ini; then a missing file only gives a note.
  - Shorter than 10 characters: a warning. The key is only as strong as the password.

Without PlatformIO (Arduino IDE, arduino-cli, other build systems), run it by hand:

    python3 scripts/bbr_pairing_key.py 'my password'      # or: ... --file bbr_password.txt

It prints the key; then either call MProtocol::setDefaultPairingKey(PairingKey::fromHex("<key>")) in setup()
before creating protocols, or pass the define, e.g.
    arduino-cli compile --build-property 'build.extra_flags=-DBBR_PAIRING_KEY="<key>"' ...

Must compute exactly what PairingKey::fromPassword() (src/BBRCrypto.cpp) computes.
"""
import hashlib
import hmac
import os
import sys

PAIRING_SALT = b"BBRemotes pairing key v1"
PAIRING_ITERATIONS = 4096
KEY_SIZE = 16
MIN_RECOMMENDED_LENGTH = 10
PASSWORD_FILE = "bbr_password.txt"


def pairing_key(password):
    return hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), PAIRING_SALT, PAIRING_ITERATIONS, KEY_SIZE).hex()


def key_id(key_hex):
    """PairingKey::keyID(): the first 4 bytes of HMAC(key, "id"), little-endian -- a non-secret fingerprint."""
    mac = hmac.new(bytes.fromhex(key_hex), b"id", hashlib.sha256).digest()
    return int.from_bytes(mac[:4], "little")


def read_password(path):
    with open(path, "r", encoding="utf-8") as f:
        line = f.readline()
    return line.strip()


def _check_s2(env):
    """The ESP32-S2 has no Bluetooth, and NimBLE-Arduino (the library's dependency on ESP32s) doesn't compile
    there. PlatformIO can't leave a dependency out per board, so the project has to: say how, instead of a page
    of NimBLE errors."""
    if env.BoardConfig().get("build.mcu", "") != "esp32s2":
        return
    ignored = env.GetProjectOption("lib_ignore", [])
    if isinstance(ignored, str):
        ignored = [ignored]
    if "NimBLE-Arduino" not in [i.strip() for i in ignored]:
        sys.stderr.write(
            "\nBBRemotes: the ESP32-S2 has no Bluetooth, and NimBLE-Arduino doesn't compile for it.\n"
            "Add this line to the [env] of this board in platformio.ini:\n"
            "    lib_ignore = NimBLE-Arduino\n\n")
        env.Exit(1)


def _platformio(env):
    _check_s2(env)
    project_dir = env.subst("$PROJECT_DIR")
    path = os.path.join(project_dir, PASSWORD_FILE)
    try:
        optional = env.GetProjectOption("custom_bbr_password", "required").strip().lower() == "optional"
    except Exception:
        optional = False
    if not os.path.isfile(path):
        if optional:
            print("BBRemotes: no %s -- building without a compiled-in pairing key" % PASSWORD_FILE)
            return
        sys.stderr.write(
            "\nBBRemotes: %s is missing.\n"
            "Create it in %s with your droid password on the first line, and add it to .gitignore.\n"
            "Remotes and Monaco Deck pair with this droid using the same password (see doc/Security.md).\n\n"
            % (PASSWORD_FILE, project_dir))
        env.Exit(1)
    password = read_password(path)
    if not password:
        sys.stderr.write("\nBBRemotes: %s is empty -- put the password on its first line.\n\n" % path)
        env.Exit(1)
    if len(password) < MIN_RECOMMENDED_LENGTH:
        print("BBRemotes: WARNING: the password in %s is shorter than %d characters -- choose a longer one"
              % (PASSWORD_FILE, MIN_RECOMMENDED_LENGTH))
    key = pairing_key(password)
    env.Append(CPPDEFINES=[("BBR_PAIRING_KEY", '\\"%s\\"' % key)])
    # Only the fingerprint goes to the build log, never the key.
    print("BBRemotes: pairing key from %s (key ID %08x)" % (PASSWORD_FILE, key_id(key)))


def _main(argv):
    if len(argv) == 3 and argv[1] == "--file":
        password = read_password(argv[2])
    elif len(argv) == 2 and not argv[1].startswith("--"):
        password = argv[1]
    else:
        sys.stderr.write("usage: %s <password> | --file <bbr_password.txt>\n" % os.path.basename(argv[0]))
        return 2
    if not password:
        sys.stderr.write("empty password\n")
        return 1
    if len(password) < MIN_RECOMMENDED_LENGTH:
        sys.stderr.write("warning: shorter than %d characters -- choose a longer password\n" % MIN_RECOMMENDED_LENGTH)
    key = pairing_key(password)
    print(key)
    sys.stderr.write("key ID %08x\n" % key_id(key))
    return 0


try:
    Import("env")  # noqa: F821 -- defined by SCons when PlatformIO runs this as an extra script
    _platformio(env)  # noqa: F821
except NameError:
    if __name__ == "__main__":
        sys.exit(_main(sys.argv))
