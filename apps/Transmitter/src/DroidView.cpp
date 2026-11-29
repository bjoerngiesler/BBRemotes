#include "DroidView.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <unordered_map>

#if __has_include("models/DOModel.inc")
#include "models/DOModel.inc"
#define HAVE_DO_MODEL 1
#else
#define HAVE_DO_MODEL 0
#endif

static const float D2R = 3.14159265f / 180.0f;

// ---- tiny math ----
struct V3 { float x, y, z; };
static V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V3 operator*(V3 a, float f) { return {a.x * f, a.y * f, a.z * f}; }
static float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static V3 normalize(V3 a) { float l = sqrtf(dot(a, a)); return l > 0 ? a * (1.0f / l) : a; }

struct M3 {
    float m[3][3];
    V3 operator*(V3 v) const {
        return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z,
                m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
                m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
    }
    M3 operator*(const M3& o) const {
        M3 r;
        for(int i = 0; i < 3; i++) for(int j = 0; j < 3; j++)
            r.m[i][j] = m[i][0] * o.m[0][j] + m[i][1] * o.m[1][j] + m[i][2] * o.m[2][j];
        return r;
    }
};
static M3 rotX(float a) { float c = cosf(a), s = sinf(a); return {{{1, 0, 0}, {0, c, -s}, {0, s, c}}}; }
static M3 rotY(float a) { float c = cosf(a), s = sinf(a); return {{{c, 0, s}, {0, 1, 0}, {-s, 0, c}}}; }
static M3 rotZ(float a) { float c = cosf(a), s = sinf(a); return {{{c, -s, 0}, {s, c, 0}, {0, 0, 1}}}; }

// ---- base64 ----
static std::vector<uint8_t> decodeBase64(const char* const* chunks) {
    static int8_t table[256];
    static bool init = false;
    if(!init) {
        memset(table, -1, sizeof(table));
        const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for(int i = 0; i < 64; i++) table[(uint8_t)a[i]] = i;
        init = true;
    }
    std::vector<uint8_t> out;
    uint32_t acc = 0;
    int bits = 0;
    for(int c = 0; chunks[c] != nullptr; c++) {
        for(const char* p = chunks[c]; *p; p++) {
            int8_t v = table[(uint8_t)*p];
            if(v < 0) continue; // '=' padding
            acc = (acc << 6) | v;
            bits += 6;
            if(bits >= 8) { bits -= 8; out.push_back((acc >> bits) & 0xff); }
        }
    }
    return out;
}

bool DroidView::haveBuiltinDO() { return HAVE_DO_MODEL; }

size_t DroidView::triangles() const {
    size_t n = 0;
    for(const Part& p: parts_) n += p.idx.size() / 3;
    return n;
}

bool DroidView::loadDO() {
#if !HAVE_DO_MODEL
    return false;
#else
    std::vector<uint8_t> bin = decodeBase64(DO_MODEL_DATA);
    // colors as in the simulation (wheels light grey, chassis blue grey, neck dark, head light)
    struct Col { const char* name; float r, g, b; } cols[] = {
        {"wheelL", 0.80f, 0.82f, 0.85f}, {"wheelR", 0.80f, 0.82f, 0.85f}, {"chassis", 0.34f, 0.44f, 0.55f},
        {"neck", 0.42f, 0.46f, 0.52f}, {"head", 0.86f, 0.88f, 0.90f},
    };
    parts_.clear();
    for(const ModelPartInfo& info: DO_MODEL_PARTS) {
        size_t vBytes = size_t(info.nV) * 3 * sizeof(float);
        size_t iBytes = size_t(info.nI) * (info.i32 ? 4 : 2);
        if(info.vOff + vBytes > bin.size() || info.iOff + iBytes > bin.size()) { parts_.clear(); return false; }
        Part p;
        p.name = info.name;
        p.v.resize(size_t(info.nV) * 3);
        memcpy(p.v.data(), bin.data() + info.vOff, vBytes);
        p.idx.resize(info.nI);
        for(unsigned i = 0; i < info.nI; i++) {
            uint32_t ix = 0;
            if(info.i32) memcpy(&ix, bin.data() + info.iOff + 4 * i, 4);
            else { uint16_t s; memcpy(&s, bin.data() + info.iOff + 2 * i, 2); ix = s; }
            if(ix >= info.nV) { parts_.clear(); return false; }
            p.idx[i] = ix;
        }
        p.r = p.g = p.b = 0.7f;
        for(auto& c: cols) if(p.name == c.name) { p.r = c.r; p.g = c.g; p.b = c.b; }
        parts_.push_back(std::move(p));
    }
    memcpy(headPivot_, DO_MODEL_HEAD_PIVOT, sizeof(headPivot_));

    // Tyres: the CAD wheels are rims; the simulation adds open cylinders (r 126 mm, 34 mm wide, at +-50 mm).
    for(float zc: {-0.05f, 0.05f}) {
        Part t;
        t.name = zc < 0 ? "tyreL" : "tyreR";
        const int N = 48;
        const float R = 0.126f, hw = 0.017f;
        for(int i = 0; i < N; i++) {
            float a = i * 2 * 3.14159265f / N;
            for(float dz: {-hw, hw}) { t.v.push_back(R * cosf(a)); t.v.push_back(R * sinf(a)); t.v.push_back(zc + dz); }
        }
        for(int i = 0; i < N; i++) {
            uint32_t a0 = 2 * i, a1 = 2 * i + 1, b0 = 2 * ((i + 1) % N), b1 = b0 + 1;
            t.idx.insert(t.idx.end(), {a0, b0, a1, a1, b0, b1});
        }
        t.r = 0.19f; t.g = 0.21f; t.b = 0.23f;
        parts_.push_back(std::move(t));
    }
    articulated_ = true;
    return !parts_.empty();
#endif
}

// ---- model files ----

namespace {

// A part while loading: global vertex indices, remapped to the part's own vertices at the end.
struct LoadPart { std::string name; float r = 0.72f, g = 0.74f, b = 0.78f; std::vector<uint32_t> idx; };

std::string lowerExt(const std::string& path) {
    size_t dot = path.find_last_of('.');
    std::string e = dot == std::string::npos ? "" : path.substr(dot + 1);
    for(char& c: e) c = (char)tolower((unsigned char)c);
    return e;
}

std::string dirOf(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? "" : path.substr(0, slash + 1);
}

std::map<std::string, V3> readMtl(const std::string& path) {
    std::map<std::string, V3> colors;
    std::ifstream f(path);
    std::string line, current;
    while(std::getline(f, line)) {
        std::istringstream ls(line);
        std::string key;
        ls >> key;
        if(key == "newmtl") { ls >> std::ws; std::getline(ls, current); }
        else if(key == "Kd" && !current.empty()) { V3 c{0.7f, 0.7f, 0.7f}; ls >> c.x >> c.y >> c.z; colors[current] = c; }
    }
    return colors;
}

bool readObj(const std::string& path, std::vector<V3>& verts, std::vector<LoadPart>& parts, std::string& error) {
    std::ifstream f(path);
    if(!f) { error = "Can't open " + path; return false; }
    std::map<std::string, V3> mtl;
    std::string line, object = "model";
    V3 color{0.72f, 0.74f, 0.78f};
    auto newPart = [&] {
        if(parts.empty() || !parts.back().idx.empty()) parts.emplace_back();
        parts.back().name = object; parts.back().r = color.x; parts.back().g = color.y; parts.back().b = color.z;
    };
    newPart();
    std::vector<long> face;
    while(std::getline(f, line)) {
        if(line.size() < 2) continue;
        std::istringstream ls(line);
        std::string key;
        ls >> key;
        if(key == "v") { V3 v{0, 0, 0}; ls >> v.x >> v.y >> v.z; verts.push_back(v); }
        else if(key == "f") {
            face.clear();
            std::string tok;
            while(ls >> tok) {
                long i = strtol(tok.c_str(), nullptr, 10); // "7", "7/1", "7//3", "7/1/3": the vertex is first
                if(i < 0) i = long(verts.size()) + i; else i -= 1;
                if(i < 0 || i >= long(verts.size())) { error = "Bad face in " + path; return false; }
                face.push_back(i);
            }
            for(size_t k = 1; k + 1 < face.size(); k++) // polygons as fans
                parts.back().idx.insert(parts.back().idx.end(), {uint32_t(face[0]), uint32_t(face[k]), uint32_t(face[k + 1])});
        }
        else if(key == "o" || key == "g") { ls >> std::ws; std::getline(ls, object); if(object.empty()) object = "model"; newPart(); }
        else if(key == "usemtl") {
            std::string name; ls >> std::ws; std::getline(ls, name);
            auto it = mtl.find(name);
            if(it != mtl.end()) color = it->second;
            newPart();
        }
        else if(key == "mtllib") {
            std::string name; ls >> std::ws; std::getline(ls, name);
            for(auto& kv: readMtl(dirOf(path) + name)) mtl[kv.first] = kv.second;
        }
    }
    return true;
}

bool readStl(const std::string& path, std::vector<V3>& verts, std::vector<LoadPart>& parts, std::string& error) {
    FILE* f = fopen(path.c_str(), "rb");
    if(f == nullptr) { error = "Can't open " + path; return false; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<char> data(size > 0 ? size : 0);
    size_t got = fread(data.data(), 1, data.size(), f);
    fclose(f);
    if(got != data.size() || data.size() < 15) { error = "Can't read " + path; return false; }
    parts.emplace_back();
    parts.back().name = "model";
    uint32_t n = 0;
    if(data.size() >= 84) memcpy(&n, data.data() + 80, 4);
    bool binary = data.size() >= 84 && size_t(84) + size_t(n) * 50 == data.size();
    if(binary) {
        verts.reserve(size_t(n) * 3);
        for(uint32_t t = 0; t < n; t++) {
            const char* rec = data.data() + 84 + size_t(t) * 50 + 12; // skip the normal
            for(int k = 0; k < 3; k++) { V3 v; memcpy(&v, rec + 12 * k, 12); verts.push_back(v); }
        }
    } else {
        std::istringstream in(std::string(data.begin(), data.end()));
        std::string key;
        while(in >> key) if(key == "vertex") { V3 v{0, 0, 0}; in >> v.x >> v.y >> v.z; verts.push_back(v); }
        verts.resize(verts.size() / 3 * 3);
        if(verts.empty()) { error = path + " is neither a binary nor a text STL file"; return false; }
    }
    for(uint32_t i = 0; i < verts.size(); i++) parts.back().idx.push_back(i);
    return true;
}

} // namespace

bool DroidView::loadFile(const std::string& path, bool zUp, int quarterTurns, std::string& error) {
    std::vector<V3> verts;
    std::vector<LoadPart> loadParts;
    std::string ext = lowerExt(path);
    bool ok;
    if(ext == "obj") ok = readObj(path, verts, loadParts, error);
    else if(ext == "stl") ok = readStl(path, verts, loadParts, error);
    else { error = "Unknown model format \"." + ext + "\" (OBJ and STL work)"; return false; }
    if(!ok) return false;
    size_t tris = 0;
    for(auto& p: loadParts) tris += p.idx.size() / 3;
    if(tris == 0) { error = "No triangles in " + path; return false; }
    // The renderer sorts every triangle each frame: much more than this gets too slow for 60 fps.
    if(tris > 400000) { error = "The model has " + std::to_string(tris) + " triangles; reduce it to 400,000 or fewer"; return false; }

    // Orientation: y up, front towards +x
    M3 orient = rotY(quarterTurns * 90 * D2R);
    if(zUp) orient = orient * M3{{{1, 0, 0}, {0, 0, 1}, {0, -1, 0}}};
    for(V3& v: verts) v = orient * v;
    // Size and place: largest extent 0.40 m (like D-O with its antennas), centred where the camera looks
    V3 lo = verts[0], hi = verts[0];
    for(const V3& v: verts) {
        lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
        hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
    }
    float extent = std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z));
    if(!(extent > 0)) { error = "The model has no size"; return false; }
    float scale = 0.40f / extent;
    V3 mid = (lo + hi) * 0.5f;
    const V3 target = {0, 0.11f, 0};

    std::vector<Part> parts;
    std::unordered_map<uint32_t, uint32_t> remap;
    for(LoadPart& lp: loadParts) {
        if(lp.idx.empty()) continue;
        Part p;
        p.name = lp.name; p.r = lp.r; p.g = lp.g; p.b = lp.b;
        remap.clear();
        for(uint32_t gi: lp.idx) {
            auto it = remap.find(gi);
            if(it == remap.end()) {
                it = remap.emplace(gi, uint32_t(p.v.size() / 3)).first;
                V3 v = (verts[gi] - mid) * scale + target;
                p.v.insert(p.v.end(), {v.x, v.y, v.z});
            }
            p.idx.push_back(it->second);
        }
        parts.push_back(std::move(p));
    }
    parts_ = std::move(parts);
    articulated_ = false;
    return true;
}

void DroidView::draw(ImDrawList* dl, ImVec2 center, float focal, const Camera& cam, const Pose& pose) {
    if(parts_.empty()) return;

    // Model frame (as in the simulation): x forward, y up, z to the droid's right, meters, origin at the axle.
    // Camera orbits the target on a sphere, looking at it.
    const V3 target = {0, 0.11f, 0};
    float az = cam.azimuth * D2R, el = cam.elevation * D2R;
    V3 eye = target + V3{cosf(el) * sinf(az), sinf(el), cosf(el) * cosf(az)} * cam.distance;
    V3 fwd = normalize(target - eye);
    V3 right = normalize(cross(fwd, V3{0, 1, 0}));
    V3 up = cross(right, fwd);
    V3 light = normalize(right * -0.4f + up * 0.8f - fwd * 0.5f); // from the upper left, behind the camera

    M3 yaw = rotY(-pose.yaw * D2R);
    tris_.clear();
    for(const Part& p: parts_) {
        M3 rot = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
        V3 offset = {0, 0, 0};
        if(!articulated_) {}
        else if(p.name == "wheelL" || p.name == "wheelR" || p.name == "tyreL" || p.name == "tyreR") rot = rotZ(-pose.wheelAngle);
        else if(p.name == "chassis") rot = rotZ(pose.bodyTilt * D2R); // + swings the chassis forward, as in the simulation
        else if(p.name == "head") {
            // three.js 'YXZ' Euler as in the simulation: heading about y, then roll about x, then pitch about z
            rot = rotY(-pose.headHeading * D2R) * rotX(-pose.headRoll * D2R) * rotZ(pose.headPitch * D2R);
            offset = {headPivot_[0], headPivot_[1], headPivot_[2]};
        }
        M3 full = yaw * rot;
        V3 off = yaw * offset;

        size_t nV = p.v.size() / 3;
        scratch_.resize(nV * 3);
        for(size_t i = 0; i < nV; i++) {
            V3 w = full * V3{p.v[3 * i], p.v[3 * i + 1], p.v[3 * i + 2]} + off;
            scratch_[3 * i] = w.x; scratch_[3 * i + 1] = w.y; scratch_[3 * i + 2] = w.z;
        }
        auto W = [&](uint32_t i) { return V3{scratch_[3 * i], scratch_[3 * i + 1], scratch_[3 * i + 2]}; };
        for(size_t t = 0; t + 2 < p.idx.size(); t += 3) {
            V3 a = W(p.idx[t]), b = W(p.idx[t + 1]), c = W(p.idx[t + 2]);
            // Two-sided: the CAD export's winding isn't consistent everywhere, and the depth sort handles hidden
            // faces anyway. The normal is turned towards the viewer for the shading.
            V3 n = cross(b - a, c - a);
            if(dot(n, eye - a) < 0) n = n * -1.0f;
            n = normalize(n);
            float shade = 0.38f + 0.62f * std::max(0.0f, dot(n, light));
            V3 ra = a - eye, rb = b - eye, rc = c - eye;
            float za = dot(ra, fwd), zb = dot(rb, fwd), zc = dot(rc, fwd);
            if(za < 0.05f || zb < 0.05f || zc < 0.05f) continue; // behind the camera
            auto proj = [&](V3 r, float z) { return ImVec2(center.x + dot(r, right) / z * focal, center.y - dot(r, up) / z * focal); };
            Tri tri;
            tri.depth = za + zb + zc;
            tri.a = proj(ra, za); tri.b = proj(rb, zb); tri.c = proj(rc, zc);
            tri.col = IM_COL32((int)(255 * p.r * shade), (int)(255 * p.g * shade), (int)(255 * p.b * shade), 255);
            tris_.push_back(tri);
        }
    }
    std::sort(tris_.begin(), tris_.end(), [](const Tri& x, const Tri& y) { return x.depth > y.depth; });

    // Anti-aliased fill would add a fringe to every one of these small triangles: off for the model.
    ImDrawListFlags saved = dl->Flags;
    dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    for(const Tri& t: tris_) dl->AddTriangleFilled(t.a, t.b, t.c, t.col);
    dl->Flags = saved;
}
