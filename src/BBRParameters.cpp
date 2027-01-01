#include <errno.h>
#include "BBRParameters.h"
#include <math.h>
#include <limits.h>

using namespace bb;
using namespace bb::rmt;

// ------------------------------------------------------------------------------------------------
// Parameter
// ------------------------------------------------------------------------------------------------

Parameter::Parameter(const std::string& name, Type type,
                     std::function<ParameterValue()> getter, std::function<void(ParameterValue)> setter):
    name_(name), type_(type), getter_(getter), setter_(setter) {
    min_.raw = max_.raw = 0;
    step_ = fromDouble(type, type == TYPE_FLOAT ? 0.1 : 1);
}

Parameter::Parameter(const std::string& name, std::function<std::string()> getter,
                     std::function<void(const std::string&)> setter, uint8_t maxLen):
    name_(name), type_(TYPE_STRING), str_(new StringAccess{getter, setter}) {
    if(maxLen > MAX_STRING_PARAM_LEN) maxLen = MAX_STRING_PARAM_LEN;
    min_.raw = 0;
    max_.i = maxLen;
    hasMax_ = true;
    step_.raw = 0;
    getter_ = []{ ParameterValue v; v.raw = 0; return v; };
}

ParameterValue Parameter::fromDouble(Type type, double v) {
    ParameterValue pv;
    switch(type) {
    case TYPE_BOOL:
        pv.i = (v != 0) ? 1 : 0;
        break;
    case TYPE_INT:
        if(isnan(v)) v = 0;
        if(v > INT32_MAX) v = INT32_MAX;
        if(v < INT32_MIN) v = INT32_MIN;
        pv.i = int32_t(lround(v));
        break;
    case TYPE_FLOAT:
    default:
        pv.f = float(v);
        break;
    }
    return pv;
}

double Parameter::toDouble(Type type, ParameterValue v) {
    switch(type) {
    case TYPE_BOOL:  return v.i != 0 ? 1 : 0;
    case TYPE_INT:   return v.i;
    case TYPE_FLOAT:
    default:         return v.f;
    }
}

// Bounds and step don't apply to bools; for strings the maximum length is fixed at registration.
Parameter& Parameter::min(double v) { if(type_ != TYPE_STRING) { min_ = fromDouble(type_, v); hasMin_ = (type_ != TYPE_BOOL); } return *this; }
Parameter& Parameter::max(double v) { if(type_ != TYPE_STRING) { max_ = fromDouble(type_, v); hasMax_ = (type_ != TYPE_BOOL); } return *this; }
Parameter& Parameter::step(double v) { if(type_ != TYPE_STRING) step_ = fromDouble(type_, v); return *this; }
Parameter& Parameter::secret(bool s) { secret_ = s; return *this; }
Parameter& Parameter::help(const char* h) { helpLiteral_ = h; helpOwned_.reset(); return *this; }
Parameter& Parameter::help(const std::string& h) { helpOwned_.reset(new std::string(h)); helpLiteral_ = nullptr; return *this; }
Parameter& Parameter::readOnly(bool ro) { readOnly_ = ro; return *this; }
Parameter& Parameter::onChange(std::function<void(Parameter&, Source)> cb) { changeCB_ = cb; return *this; }

float Parameter::asFloat() const { ParameterValue v = value(); return type_ == TYPE_FLOAT ? v.f : float(v.i); }
int32_t Parameter::asInt() const { ParameterValue v = value(); return type_ == TYPE_FLOAT ? int32_t(lroundf(v.f)) : v.i; }
bool Parameter::asBool() const { ParameterValue v = value(); return type_ == TYPE_FLOAT ? v.f != 0 : v.i != 0; }

bool Parameter::inBounds(ParameterValue v) const {
    if(type_ == TYPE_STRING) return false; // strings are set with setString()
    // Compared in the parameter's own type, not as double: no double arithmetic on boards without an FPU.
    if(type_ == TYPE_FLOAT) {
        if(isnan(v.f) || isinf(v.f)) return false;
        if(hasMin_ && v.f < min_.f) return false;
        if(hasMax_ && v.f > max_.f) return false;
        return true;
    }
    if(hasMin_ && v.i < min_.i) return false;
    if(hasMax_ && v.i > max_.i) return false;
    return true;
}

bool Parameter::setValue(ParameterValue v, Source source) {
    if(readOnly_) return false;
    if(type_ == TYPE_BOOL) v.i = (v.i != 0) ? 1 : 0;
    if(!inBounds(v)) return false;
    setter_(v);
    if(changeCB_) changeCB_(*this, source);
    if(registryCB_) registryCB_(*this, source);
    return true;
}

bool Parameter::set(double v, Source source) {
    if(type_ == TYPE_FLOAT && (isnan(v) || isinf(v))) return false;
    // Don't let the int conversion clamp an out-of-range value into range.
    if(type_ == TYPE_INT && (v > INT32_MAX || v < INT32_MIN)) return false;
    return setValue(fromDouble(type_, v), source);
}

std::string Parameter::stringValue() const {
    return (type_ == TYPE_STRING && str_ && str_->get) ? str_->get() : valueString();
}

bool Parameter::setString(const std::string& str, Source source) {
    if(type_ != TYPE_STRING || readOnly_ || str.size() > maxLength()) return false;
    if(str_ && str_->set) str_->set(str);
    if(changeCB_) changeCB_(*this, source);
    if(registryCB_) registryCB_(*this, source);
    return true;
}

bool Parameter::setFromString(const std::string& str, Source source) {
    if(type_ == TYPE_STRING) return setString(str, source);
    if(type_ == TYPE_BOOL) {
        if(str == "true" || str == "yes" || str == "on" || str == "1") return set(1, source);
        if(str == "false" || str == "no" || str == "off" || str == "0") return set(0, source);
        return false;
    }
    if(str.empty()) return false;
    char* end = nullptr;
    if(type_ == TYPE_INT) { // integers as integers: exact, and no floating point at all
        errno = 0;
        long l = strtol(str.c_str(), &end, 10);
        if(end != nullptr && *end != 0) { // "5.0" or "1e3": fine if it is a whole number
            double d = strtod(str.c_str(), &end);
            if(end == nullptr || *end != 0 || !(d >= INT32_MIN && d <= INT32_MAX) || double(long(d)) != d) return false;
            l = long(d);
        } else if(end == nullptr || errno == ERANGE || l > INT32_MAX || l < INT32_MIN) return false;
        ParameterValue pv;
        pv.i = int32_t(l);
        return setValue(pv, source);
    }
    double v = strtod(str.c_str(), &end);
    if(end == nullptr || *end != 0) return false; // trailing garbage
    return set(v, source);
}

static std::string formatValue(Parameter::Type type, ParameterValue v) {
    char buf[32];
    switch(type) {
    case Parameter::TYPE_BOOL: return v.i ? "true" : "false";
    case Parameter::TYPE_INT:  snprintf(buf, sizeof(buf), "%ld", (long)v.i); return buf;
    default:                   snprintf(buf, sizeof(buf), "%g", (double)v.f); return buf;
    }
}

std::string Parameter::valueString() const {
    if(type_ == TYPE_STRING) return (str_ && str_->get) ? str_->get() : "";
    return formatValue(type_, value());
}

std::string Parameter::description() const {
    std::string s = secret_ ? "****" : (type_ == TYPE_STRING ? "\"" + valueString() + "\"" : valueString());
    if(type_ == TYPE_STRING) {
        char buf[24];
        snprintf(buf, sizeof(buf), " (max %d chars)", maxLength());
        s += buf;
        if(readOnly_) s += " (read-only)";
        if(hasHelp()) s += ": " + helpText();
        return s;
    }
    if(hasMin_ || hasMax_) {
        s += " [";
        s += hasMin_ ? formatValue(type_, min_) : "-inf";
        s += "..";
        s += hasMax_ ? formatValue(type_, max_) : "inf";
        s += "]";
    }
    if(readOnly_) s += " (read-only)";
    if(hasHelp()) s += ": " + helpText();
    return s;
}

// ------------------------------------------------------------------------------------------------
// ParameterGroup
// ------------------------------------------------------------------------------------------------

// Returned when registration fails, so fluent calls on the result still work. Never part of a group.
static Parameter& dummyParameter() {
    static ParameterValue store;
    static Parameter dummy("<invalid>", Parameter::TYPE_INT, []{ return store; }, [](ParameterValue v){ store = v; });
    return dummy;
}

Parameter& ParameterGroup::addParameter(std::unique_ptr<Parameter> p) {
    if(!isValidPackedName(p->name(), MAX_PARAM_NAME_LEN)) {
        bb::rmt::printf("Error: parameter name \"%s\" in group \"%s\" must be 1..%d characters of [A-Za-z0-9_] -- not registered\n",
                        p->name().c_str(), name_.c_str(), MAX_PARAM_NAME_LEN);
        return dummyParameter();
    }
    if(find(p->name()) != nullptr) {
        bb::rmt::printf("Error: parameter \"%s\" already exists in group \"%s\" -- not registered\n", p->name().c_str(), name_.c_str());
        return dummyParameter();
    }
    if(parameters_.size() >= 255) {
        bb::rmt::printf("Error: group \"%s\" is full (255 parameters) -- \"%s\" not registered\n", name_.c_str(), p->name().c_str());
        return dummyParameter();
    }
    if(registry_ != nullptr) {
        ParameterRegistry* reg = registry_;
        ParameterGroup* self = this;
        p->setRegistryCallback([reg, self](Parameter& param, Parameter::Source s) { reg->parameterChanged(*self, param, s); });
    }
    parameters_.push_back(std::move(p));
    return *parameters_.back();
}

Parameter& ParameterGroup::add(const std::string& name, bool& var) {
    bool* v = &var;
    return addParameter(std::unique_ptr<Parameter>(new Parameter(name, Parameter::TYPE_BOOL,
        [v]{ ParameterValue pv; pv.i = *v ? 1 : 0; return pv; }, [v](ParameterValue pv){ *v = (pv.i != 0); })));
}

Parameter& ParameterGroup::add(const std::string& name, int& var) {
    int* v = &var;
    return addParameter(std::unique_ptr<Parameter>(new Parameter(name, Parameter::TYPE_INT,
        [v]{ ParameterValue pv; pv.i = int32_t(*v); return pv; }, [v](ParameterValue pv){ *v = int(pv.i); })));
}

Parameter& ParameterGroup::add(const std::string& name, unsigned int& var) {
    unsigned int* v = &var;
    Parameter& p = addParameter(std::unique_ptr<Parameter>(new Parameter(name, Parameter::TYPE_INT,
        [v]{ ParameterValue pv; pv.i = *v > INT32_MAX ? INT32_MAX : int32_t(*v); return pv; },
        [v](ParameterValue pv){ *v = pv.i < 0 ? 0 : (unsigned int)pv.i; })));
    return p.min(0);
}

Parameter& ParameterGroup::add(const std::string& name, float& var) {
    float* v = &var;
    return addParameter(std::unique_ptr<Parameter>(new Parameter(name, Parameter::TYPE_FLOAT,
        [v]{ ParameterValue pv; pv.f = *v; return pv; }, [v](ParameterValue pv){ *v = pv.f; })));
}

Parameter& ParameterGroup::add(const std::string& name, std::string& var, uint8_t maxLen) {
    std::string* v = &var;
    return addParameter(std::unique_ptr<Parameter>(new Parameter(name, [v]{ return *v; }, [v](const std::string& s){ *v = s; }, maxLen)));
}

Parameter& ParameterGroup::addString(const std::string& name, std::function<std::string()> get,
                                     std::function<void(const std::string&)> set, uint8_t maxLen) {
    return addParameter(std::unique_ptr<Parameter>(new Parameter(name, get, set, maxLen)));
}

Parameter& ParameterGroup::addBool(const std::string& name, std::function<bool()> get, std::function<void(bool)> set) {
    return addParameter(std::unique_ptr<Parameter>(new Parameter(name, Parameter::TYPE_BOOL,
        [get]{ ParameterValue pv; pv.i = get() ? 1 : 0; return pv; }, [set](ParameterValue pv){ set(pv.i != 0); })));
}

Parameter& ParameterGroup::addInt(const std::string& name, std::function<int32_t()> get, std::function<void(int32_t)> set) {
    return addParameter(std::unique_ptr<Parameter>(new Parameter(name, Parameter::TYPE_INT,
        [get]{ ParameterValue pv; pv.i = get(); return pv; }, [set](ParameterValue pv){ set(pv.i); })));
}

Parameter& ParameterGroup::addFloat(const std::string& name, std::function<float()> get, std::function<void(float)> set) {
    return addParameter(std::unique_ptr<Parameter>(new Parameter(name, Parameter::TYPE_FLOAT,
        [get]{ ParameterValue pv; pv.f = get(); return pv; }, [set](ParameterValue pv){ set(pv.f); })));
}

Parameter* ParameterGroup::find(const std::string& name) {
    for(auto& p: parameters_) if(p->name() == name) return p.get();
    return nullptr;
}

// ------------------------------------------------------------------------------------------------
// ParameterRegistry
// ------------------------------------------------------------------------------------------------

ParameterRegistry& ParameterRegistry::global() {
    static ParameterRegistry registry; // function-local: safe to use from other static initializers
    return registry;
}

ParameterGroup& ParameterRegistry::group(const std::string& name) {
    ParameterGroup* g = findGroup(name);
    if(g != nullptr) return *g;
    if(!isValidPackedName(name, MAX_GROUP_NAME_LEN) || groups_.size() >= 255) {
        bb::rmt::printf("Error: parameter group \"%s\" must be 1..%d characters of [A-Za-z0-9_] (or there are too many groups) -- not created\n",
                        name.c_str(), MAX_GROUP_NAME_LEN);
        static ParameterGroup dummy("<invalid>", nullptr);
        return dummy;
    }
    groups_.push_back(std::unique_ptr<ParameterGroup>(new ParameterGroup(name, this)));
    return *groups_.back();
}

ParameterGroup* ParameterRegistry::findGroup(const std::string& name) {
    for(auto& g: groups_) if(g->name() == name) return g.get();
    return nullptr;
}

Parameter* ParameterRegistry::find(const std::string& group, const std::string& name) {
    ParameterGroup* g = findGroup(group);
    return g == nullptr ? nullptr : g->find(name);
}

// Stored format per group: header, records, CRC32 over both. Records are matched by name on load.
// Record: packed name, type, length, then `length` bytes (4 for numbers: ParameterValue::raw; strings: chars).
static const uint32_t PARAM_STORAGE_MAGIC = 0x50524242; // "BBRP"
static const uint8_t PARAM_STORAGE_VERSION = 2;

struct BBR_PACKED ParamStorageHeader {
    uint32_t magic;
    uint8_t version;
    uint8_t count;
};

struct BBR_PACKED ParamStorageRecordHeader {
    PackedName<PARAM_NAME_BYTES> name;
    uint8_t type;
    uint8_t length;
};

static const size_t PARAM_STORAGE_MAX_SIZE = sizeof(ParamStorageHeader) +
    255 * (sizeof(ParamStorageRecordHeader) + MAX_STRING_PARAM_LEN) + sizeof(uint32_t);

static void appendBytes(std::vector<uint8_t>& buf, const void* data, size_t len) {
    buf.insert(buf.end(), (const uint8_t*)data, (const uint8_t*)data + len);
}

bool ParameterRegistry::save() {
    if(writeFn_ == nullptr) {
        bb::rmt::printf("Error: no parameter storage functions set\n");
        return false;
    }
    bool ok = true;
    for(auto& g: groups_) {
        std::vector<uint8_t> buf;
        ParamStorageHeader h = {PARAM_STORAGE_MAGIC, PARAM_STORAGE_VERSION, g->numParameters()};
        appendBytes(buf, &h, sizeof(h));
        for(uint8_t i=0; i<g->numParameters(); i++) {
            Parameter* p = g->parameterAt(i);
            ParamStorageRecordHeader r;
            r.name = p->name();
            r.type = p->type();
            if(p->type() == Parameter::TYPE_STRING) {
                std::string v = p->stringValue();
                r.length = uint8_t(v.size());
                appendBytes(buf, &r, sizeof(r));
                appendBytes(buf, v.data(), v.size());
            } else {
                uint32_t raw = p->value().raw;
                r.length = sizeof(raw);
                appendBytes(buf, &r, sizeof(r));
                appendBytes(buf, &raw, sizeof(raw));
            }
        }
        uint32_t crc = crc32(buf.data(), buf.size());
        appendBytes(buf, &crc, sizeof(crc));
        if(!writeFn_(storageKey(g->name()), buf.data(), buf.size())) {
            bb::rmt::printf("Error: could not save parameter group \"%s\"\n", g->name().c_str());
            ok = false;
        }
    }
    return ok;
}

bool ParameterRegistry::load(bool notify) {
    if(readFn_ == nullptr) {
        bb::rmt::printf("Error: no parameter storage functions set\n");
        return false;
    }
    std::vector<uint8_t> buf;
    for(auto& g: groups_) {
        // Start with room for what this group saves now, not PARAM_STORAGE_MAX_SIZE (~20 KB, too much for small
        // boards such as the SAMD21 with 32 KB RAM). If the read fills the buffer, the stored group may be larger
        // (a firmware update removed parameters): read again with twice the room.
        size_t size = sizeof(ParamStorageHeader) + sizeof(uint32_t) + 64;
        for(uint8_t i=0; i<g->numParameters(); i++) {
            Parameter* p = g->parameterAt(i);
            size += sizeof(ParamStorageRecordHeader) + (p->type() == Parameter::TYPE_STRING ? p->maxLength() : sizeof(uint32_t));
        }
        if(size > PARAM_STORAGE_MAX_SIZE) size = PARAM_STORAGE_MAX_SIZE;
        int n;
        while(true) {
            buf.resize(size);
            n = readFn_(storageKey(g->name()), buf.data(), buf.size());
            if(n < int(size) || size == PARAM_STORAGE_MAX_SIZE) break;
            size = 2 * size < PARAM_STORAGE_MAX_SIZE ? 2 * size : PARAM_STORAGE_MAX_SIZE;
        }
        if(n < 0) continue; // never saved
        ParamStorageHeader h;
        uint32_t crc;
        if(n < int(sizeof(h) + sizeof(crc))) {
            bb::rmt::printf("Warning: stored parameter group \"%s\" too short, ignored\n", g->name().c_str());
            continue;
        }
        memcpy(&h, buf.data(), sizeof(h));
        memcpy(&crc, buf.data() + n - sizeof(crc), sizeof(crc));
        size_t end = n - sizeof(crc);
        if(h.magic != PARAM_STORAGE_MAGIC || h.version != PARAM_STORAGE_VERSION || crc != crc32(buf.data(), end)) {
            bb::rmt::printf("Warning: stored parameter group \"%s\" invalid (magic, version or CRC), ignored\n", g->name().c_str());
            continue;
        }
        size_t pos = sizeof(h);
        for(uint8_t i=0; i<h.count; i++) {
            ParamStorageRecordHeader r;
            if(pos + sizeof(r) > end) break;
            memcpy(&r, buf.data() + pos, sizeof(r));
            pos += sizeof(r);
            if(pos + r.length > end) break;
            const uint8_t* data = buf.data() + pos;
            pos += r.length;

            Parameter* p = g->find(std::string(r.name));
            if(p == nullptr || p->type() != r.type) continue; // removed or changed type: keep the default
            if(p->type() == Parameter::TYPE_STRING) {
                std::string v((const char*)data, r.length);
                if(v.size() > p->maxLength()) {
                    bb::rmt::printf("Warning: stored value of %s.%s is too long, keeping the default\n", g->name().c_str(), p->name().c_str());
                    continue;
                }
                if(notify && !p->isReadOnly()) p->setString(v, Parameter::SOURCE_LOCAL);
                else p->assignStringSilently(v);
                continue;
            }
            if(r.length != sizeof(uint32_t)) continue;
            ParameterValue v;
            memcpy(&v.raw, data, sizeof(v.raw));
            if(!p->inBounds(v)) {
                bb::rmt::printf("Warning: stored value of %s.%s is out of bounds, keeping %s\n",
                                g->name().c_str(), p->name().c_str(), p->valueString().c_str());
                continue;
            }
            if(notify && !p->isReadOnly()) p->setValue(v, Parameter::SOURCE_LOCAL);
            else p->assignSilently(v);
        }
    }
    return true;
}

std::string ParameterRegistry::storageKey(const std::string& groupName) {
    if(groupName.size() <= 15) return groupName;
    char hex[9];
    snprintf(hex, sizeof(hex), "%08lx", (unsigned long)crc32((const uint8_t*)groupName.data(), groupName.size()));
    return groupName.substr(0, 7) + hex;
}

std::string ParameterRegistry::toString() const {
    std::string s;
    for(auto& g: groups_) {
        s += g->name() + ":\n";
        for(uint8_t i=0; i<g->numParameters(); i++) {
            Parameter* p = g->parameterAt(i);
            s += "\t" + p->name() + " = " + p->description() + "\n";
        }
    }
    return s;
}
