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

Parameter& Parameter::min(double v) { min_ = fromDouble(type_, v); hasMin_ = (type_ != TYPE_BOOL); return *this; }
Parameter& Parameter::max(double v) { max_ = fromDouble(type_, v); hasMax_ = (type_ != TYPE_BOOL); return *this; }
Parameter& Parameter::step(double v) { step_ = fromDouble(type_, v); return *this; }
Parameter& Parameter::help(const std::string& h) { help_ = h; return *this; }
Parameter& Parameter::readOnly(bool ro) { readOnly_ = ro; return *this; }
Parameter& Parameter::onChange(std::function<void(Parameter&, Source)> cb) { changeCB_ = cb; return *this; }

float Parameter::asFloat() const { return float(toDouble(type_, value())); }
int32_t Parameter::asInt() const { ParameterValue v = value(); return type_ == TYPE_FLOAT ? int32_t(lroundf(v.f)) : v.i; }
bool Parameter::asBool() const { return toDouble(type_, value()) != 0; }

bool Parameter::inBounds(ParameterValue v) const {
    if(type_ == TYPE_FLOAT && (isnan(v.f) || isinf(v.f))) return false;
    double d = toDouble(type_, v);
    if(hasMin_ && d < toDouble(type_, min_)) return false;
    if(hasMax_ && d > toDouble(type_, max_)) return false;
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

bool Parameter::setFromString(const std::string& str, Source source) {
    if(type_ == TYPE_BOOL) {
        if(str == "true" || str == "yes" || str == "on" || str == "1") return set(1, source);
        if(str == "false" || str == "no" || str == "off" || str == "0") return set(0, source);
        return false;
    }
    if(str.empty()) return false;
    char* end = nullptr;
    double v = strtod(str.c_str(), &end);
    if(end == nullptr || *end != 0) return false; // trailing garbage
    if(type_ == TYPE_INT && v != floor(v)) return false;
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
    return formatValue(type_, value());
}

std::string Parameter::description() const {
    std::string s = valueString();
    if(hasMin_ || hasMax_) {
        s += " [";
        s += hasMin_ ? formatValue(type_, min_) : "-inf";
        s += "..";
        s += hasMax_ ? formatValue(type_, max_) : "inf";
        s += "]";
    }
    if(readOnly_) s += " (read-only)";
    if(!help_.empty()) s += ": " + help_;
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
    if(p->name().empty() || p->name().size() > MAX_PARAM_NAME_LEN) {
        bb::rmt::printf("Error: parameter name \"%s\" in group \"%s\" is empty or longer than %d characters -- not registered\n",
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
    if(name.empty() || name.size() > MAX_GROUP_NAME_LEN || groups_.size() >= 255) {
        bb::rmt::printf("Error: parameter group \"%s\" is empty, longer than %d characters, or there are too many groups -- not created\n",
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
static const uint32_t PARAM_STORAGE_MAGIC = 0x50524242; // "BBRP"
static const uint8_t PARAM_STORAGE_VERSION = 1;

struct __attribute__ ((packed)) ParamStorageHeader {
    uint32_t magic;
    uint8_t version;
    uint8_t count;
};

struct __attribute__ ((packed)) ParamStorageRecord {
    FixedString<MAX_PARAM_NAME_LEN> name;
    uint8_t type;
    uint32_t value;
};

static const size_t PARAM_STORAGE_MAX_SIZE = sizeof(ParamStorageHeader) + 255 * sizeof(ParamStorageRecord) + sizeof(uint32_t);

bool ParameterRegistry::save() {
    if(writeFn_ == nullptr) {
        bb::rmt::printf("Error: no parameter storage functions set\n");
        return false;
    }
    bool ok = true;
    for(auto& g: groups_) {
        std::vector<uint8_t> buf(sizeof(ParamStorageHeader) + g->numParameters() * sizeof(ParamStorageRecord) + sizeof(uint32_t));
        ParamStorageHeader h = {PARAM_STORAGE_MAGIC, PARAM_STORAGE_VERSION, g->numParameters()};
        memcpy(buf.data(), &h, sizeof(h));
        for(uint8_t i=0; i<g->numParameters(); i++) {
            Parameter* p = g->parameterAt(i);
            ParamStorageRecord r;
            r.name = p->name();
            r.type = p->type();
            r.value = p->value().raw;
            memcpy(buf.data() + sizeof(h) + i * sizeof(r), &r, sizeof(r));
        }
        uint32_t crc = crc32(buf.data(), buf.size() - sizeof(uint32_t));
        memcpy(buf.data() + buf.size() - sizeof(uint32_t), &crc, sizeof(crc));
        if(!writeFn_(g->name(), buf.data(), buf.size())) {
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
    std::vector<uint8_t> buf(PARAM_STORAGE_MAX_SIZE);
    for(auto& g: groups_) {
        int n = readFn_(g->name(), buf.data(), buf.size());
        if(n < 0) continue; // never saved
        ParamStorageHeader h;
        if(n < int(sizeof(h) + sizeof(uint32_t))) {
            bb::rmt::printf("Warning: stored parameter group \"%s\" too short, ignored\n", g->name().c_str());
            continue;
        }
        memcpy(&h, buf.data(), sizeof(h));
        size_t expected = sizeof(h) + h.count * sizeof(ParamStorageRecord) + sizeof(uint32_t);
        uint32_t crc;
        memcpy(&crc, buf.data() + n - sizeof(uint32_t), sizeof(crc));
        if(h.magic != PARAM_STORAGE_MAGIC || h.version != PARAM_STORAGE_VERSION || size_t(n) != expected ||
           crc != crc32(buf.data(), n - sizeof(uint32_t))) {
            bb::rmt::printf("Warning: stored parameter group \"%s\" invalid (magic, version, size or CRC), ignored\n", g->name().c_str());
            continue;
        }
        for(uint8_t i=0; i<h.count; i++) {
            ParamStorageRecord r;
            memcpy(&r, buf.data() + sizeof(h) + i * sizeof(r), sizeof(r));
            Parameter* p = g->find(std::string(r.name));
            if(p == nullptr || p->type() != r.type) continue; // removed or changed type: keep the default
            ParameterValue v;
            v.raw = r.value;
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
