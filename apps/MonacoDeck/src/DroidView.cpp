#include "DroidView.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <unordered_map>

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
size_t DroidView::triangles() const {
    size_t n = 0;
    for(const Part& p: parts_) n += p.idx.size() / 3;
    return n;
}

void DroidView::loadSimpleDO() {
    parts_.clear();
    parts_.reserve(32);   // part() hands out references: no reallocation while building
    const float PI = 3.14159265f;
    auto part = [&](const char* name, float r, float g, float b) -> Part& {
        parts_.push_back(Part());
        Part& p = parts_.back();
        p.name = name; p.r = r; p.g = g; p.b = b;
        return p;
    };
    auto vtx = [](Part& p, float x, float y, float z) { p.v.insert(p.v.end(), {x, y, z}); return (uint32_t)(p.v.size() / 3 - 1); };
    auto box = [&](Part& p, float x0, float x1, float y0, float y1, float z0, float z1) {
        uint32_t b = (uint32_t)(p.v.size() / 3);
        for(int i = 0; i < 8; i++) vtx(p, i & 1 ? x1 : x0, i & 2 ? y1 : y0, i & 4 ? z1 : z0);
        static const uint32_t f[] = {0,1,3, 0,3,2, 4,6,7, 4,7,5, 0,4,5, 0,5,1, 2,3,7, 2,7,6, 0,2,6, 0,6,4, 1,5,7, 1,7,3};
        for(uint32_t i: f) p.idx.push_back(b + i);
    };
    // cylinder about the z axis (wheel axis) from z0 to z1, with end discs; `from`/`to`: angle range of the side
    // discs only (for coloured segments that show the rotation)
    auto cylinder = [&](Part& p, float r, float z0, float z1, int n, bool rim, float from = 0, float to = 2 * 3.14159265f) {
        uint32_t c0 = vtx(p, 0, 0, z0), c1 = vtx(p, 0, 0, z1);
        for(int i = 0; i < n; i++) {
            float a = from + (to - from) * i / n, b = from + (to - from) * (i + 1) / n;
            uint32_t a0 = vtx(p, r * cosf(a), r * sinf(a), z0), a1 = vtx(p, r * cosf(a), r * sinf(a), z1);
            uint32_t b0 = vtx(p, r * cosf(b), r * sinf(b), z0), b1 = vtx(p, r * cosf(b), r * sinf(b), z1);
            p.idx.insert(p.idx.end(), {c0, b0, a0, c1, a1, b1});
            if(rim) p.idx.insert(p.idx.end(), {a0, b0, a1, a1, b0, b1});
        }
    };
    // wheel halves (the sphere-like main wheel, simplified), each with two orange segments on the outside
    for(float side: {-1.0f, 1.0f}) {
        const char* name = side < 0 ? "wheelL" : "wheelR";
        float zi = side * 0.004f, zo = side * 0.050f;
        cylinder(part(name, 0.90f, 0.88f, 0.83f), 0.118f, std::min(zi, zo), std::max(zi, zo), 40, true);
        for(float a: {0.0f, PI}) {   // a thin disc segment just outside the wheel's outer face
            Part& seg = part(name, 0.93f, 0.50f, 0.18f);
            float zs = zo + side * 0.0015f;
            uint32_t c = vtx(seg, 0, 0, zs);
            for(int i = 0; i < 8; i++) {
                float a0 = a + 0.9f * i / 8, a1 = a + 0.9f * (i + 1) / 8;
                seg.idx.insert(seg.idx.end(), {c, vtx(seg, 0.105f * cosf(a0), 0.105f * sinf(a0), zs), vtx(seg, 0.105f * cosf(a1), 0.105f * sinf(a1), zs)});
            }
        }
    }
    // tyres, as with the CAD model
    for(float zc: {-0.05f, 0.05f}) {
        Part& t = part(zc < 0 ? "tyreL" : "tyreR", 0.19f, 0.21f, 0.23f);
        const int N = 48;
        const float R = 0.1155f, hw = 0.017f;
        for(int i = 0; i < N; i++) {
            float a = i * 2 * PI / N;
            for(float dz: {-hw, hw}) vtx(t, R * cosf(a), R * sinf(a), zc + dz);
        }
        for(int i = 0; i < N; i++) {
            uint32_t a0 = 2 * i, a1 = 2 * i + 1, b0 = 2 * ((i + 1) % N), b1 = b0 + 1;
            t.idx.insert(t.idx.end(), {a0, b0, a1, a1, b0, b1});
        }
    }
    // chassis pendulum (hangs below the axle, between the wheel halves) and the neck
    box(part("chassis", 0.30f, 0.32f, 0.36f), -0.035f, 0.035f, -0.095f, 0.01f, -0.03f, 0.03f);
    box(part("neck", 0.55f, 0.57f, 0.60f), -0.012f, 0.012f, 0.03f, 0.205f, -0.012f, 0.012f);
    // head: dome (vertices relative to the head pivot), black eye at the front (+x), orange band, antenna
    const float RX = 0.085f, RY = 0.075f;
    Part& dome = part("head", 0.92f, 0.90f, 0.86f);
    const int NA = 32, NB = 8;
    uint32_t base = vtx(dome, 0, 0, 0);
    for(int j = 0; j <= NB; j++) {
        float e = (PI / 2) * j / NB;
        for(int i = 0; i < NA; i++) { float a = 2 * PI * i / NA; vtx(dome, RX * cosf(e) * cosf(a), RY * sinf(e), RX * cosf(e) * sinf(a)); }
    }
    auto at = [&](int j, int i) { return base + 1 + (uint32_t)(j * NA + (i % NA)); };
    for(int i = 0; i < NA; i++) dome.idx.insert(dome.idx.end(), {base, at(0, i + 1), at(0, i)});
    for(int j = 0; j < NB; j++)
        for(int i = 0; i < NA; i++) dome.idx.insert(dome.idx.end(), {at(j, i), at(j, i + 1), at(j + 1, i), at(j + 1, i), at(j, i + 1), at(j + 1, i + 1)});
    {   // orange band around the base of the dome
        Part& band = part("head", 0.93f, 0.50f, 0.18f);
        for(int i = 0; i < NA; i++) {
            float a = 2 * PI * i / NA, b = 2 * PI * (i + 1) / NA, R = RX * 1.005f;
            uint32_t a0 = vtx(band, R * cosf(a), 0.004f, R * sinf(a)), a1 = vtx(band, R * cosf(a), 0.018f, R * sinf(a));
            uint32_t b0 = vtx(band, R * cosf(b), 0.004f, R * sinf(b)), b1 = vtx(band, R * cosf(b), 0.018f, R * sinf(b));
            band.idx.insert(band.idx.end(), {a0, b0, a1, a1, b0, b1});
        }
    }
    box(part("head", 0.06f, 0.06f, 0.07f), RX * 0.70f, RX * 0.98f, 0.022f, 0.050f, -0.016f, 0.016f);
    box(part("head", 0.55f, 0.57f, 0.60f), -0.03f, -0.026f, RY * 0.9f, RY + 0.06f, -0.002f, 0.002f);
    headPivot_[0] = 0; headPivot_[1] = 0.215f; headPivot_[2] = 0;
    articulated_ = true; urdfMode_ = false;
    for(Part& p: parts_) smoothNormals(p);
}

// ---- model files ----

namespace {

// A part while loading: global vertex indices, remapped to the part's own vertices at the end.
struct LoadPart { std::string name, material; float r = 0.72f, g = 0.74f, b = 0.78f; std::vector<uint32_t> idx; };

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
    std::string line, object = "model", material;
    V3 color{0.72f, 0.74f, 0.78f};
    auto newPart = [&] {
        if(parts.empty() || !parts.back().idx.empty()) parts.emplace_back();
        parts.back().name = object; parts.back().material = material;
        parts.back().r = color.x; parts.back().g = color.y; parts.back().b = color.z;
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
            material = name;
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

//! Colours by material name: lines "name = r g b" (0..1) or "name = #rrggbb"; lines starting with # are comments.
//! Later files override earlier ones.
void readPalette(std::istream& f, std::map<std::string, V3>& palette) {
    std::string line;
    while(std::getline(f, line)) {
        size_t s = line.find_first_not_of(" \t");
        if(s == std::string::npos || line[s] == '#') continue;
        size_t eq = line.find('=');
        if(eq == std::string::npos) continue;
        std::string name = line.substr(s, eq - s), val = line.substr(eq + 1);
        while(!name.empty() && isspace((unsigned char)name.back())) name.pop_back();
        size_t vs = val.find_first_not_of(" \t");
        if(name.empty() || vs == std::string::npos) continue;
        V3 c{0, 0, 0};
        if(val[vs] == '#') {
            unsigned long rgb = strtoul(val.c_str() + vs + 1, nullptr, 16);
            c = {((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f};
        } else if(sscanf(val.c_str() + vs, "%f %f %f", &c.x, &c.y, &c.z) != 3) continue;
        palette[name] = c;
    }
}

void readPalette(const std::string& path, std::map<std::string, V3>& palette) {
    std::ifstream f(path);
    readPalette(f, palette);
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
    for(Part& p: parts_) smoothNormals(p);
    articulated_ = false; urdfMode_ = false;
    return true;
}

// Model frame (as in the simulation): x forward, y up, z to the droid's right, meters, origin at the axle.
// Camera orbits the target on a sphere, looking at it.
struct ViewBasis { V3 eye, fwd, right, up; };
static ViewBasis viewBasis(const DroidView::Camera& cam) {
    const V3 target = {0, cam.targetY, 0};
    float az = cam.azimuth * D2R, el = cam.elevation * D2R;
    ViewBasis v;
    // an elevation looks from far away, so that every depth stays positive (the depth sort needs that)
    float dist = cam.ortho ? std::max(cam.distance, 20.0f) : cam.distance;
    v.eye = target + V3{cosf(el) * sinf(az), sinf(el), cosf(el) * cosf(az)} * dist;
    v.fwd = normalize(target - v.eye);
    v.right = normalize(cross(v.fwd, V3{0, 1, 0}));
    v.up = cross(v.right, v.fwd);
    return v;
}

void DroidView::drawGround(ImDrawList* dl, ImVec2 center, float focal, const Camera& cam, float groundY,
                           float worldX, float worldZ, const std::vector<std::pair<float, float>>* trail) {
    ViewBasis vb = viewBasis(cam);
    const float NEAR = 0.05f;
    // a line from a to b (model frame), clipped at the near plane
    auto line = [&](V3 a, V3 b, ImU32 col, float thick) {
        V3 ra = a - vb.eye, rb = b - vb.eye;
        float za = dot(ra, vb.fwd), zb = dot(rb, vb.fwd);
        if(za < NEAR && zb < NEAR) return;
        if(za < NEAR) { float f = (NEAR - za) / (zb - za); ra = ra + (rb - ra) * f; za = NEAR; }
        else if(zb < NEAR) { float f = (NEAR - zb) / (za - zb); rb = rb + (ra - rb) * f; zb = NEAR; }
        auto proj = [&](V3 r, float z) { return ImVec2(center.x + dot(r, vb.right) / z * focal, center.y - dot(r, vb.up) / z * focal); };
        dl->AddLine(proj(ra, za), proj(rb, zb), col, thick);
    };
    // grid lines every 0.5 m within 8 m of the droid (whole metres a little brighter), on a 40 % grey plane of the
    // same extent -- clipped at the near plane (Sutherland-Hodgman), then projected
    const float STEP = 0.5f, RANGE = 8.0f;
    float x0 = floorf((worldX - RANGE) / STEP) * STEP, z0 = floorf((worldZ - RANGE) / STEP) * STEP;
    float x1 = floorf((worldX + RANGE) / STEP) * STEP, z1 = floorf((worldZ + RANGE) / STEP) * STEP;
    float ax = x0 - worldX, bx = x1 - worldX, az = z0 - worldZ, bz = z1 - worldZ;   // relative to the droid
    {
        std::vector<V3> poly = {{ax, groundY, az}, {bx, groundY, az}, {bx, groundY, bz}, {ax, groundY, bz}}, clipped;
        for(size_t i = 0; i < poly.size(); i++) {
            V3 a = poly[i] - vb.eye, b = poly[(i + 1) % poly.size()] - vb.eye;
            float za = dot(a, vb.fwd), zb = dot(b, vb.fwd);
            if(za >= NEAR) clipped.push_back(a);
            if((za >= NEAR) != (zb >= NEAR)) clipped.push_back(a + (b - a) * ((NEAR - za) / (zb - za)));
        }
        if(clipped.size() >= 3) {
            std::vector<ImVec2> pts;
            for(V3 r: clipped) { float z = dot(r, vb.fwd); pts.push_back(ImVec2(center.x + dot(r, vb.right) / z * focal, center.y - dot(r, vb.up) / z * focal)); }
            dl->AddConvexPolyFilled(pts.data(), int(pts.size()), IM_COL32(102, 102, 102, 255));
        }
    }
    for(int axis = 0; axis < 2; axis++) {
        float from = axis == 0 ? x0 : z0, to = axis == 0 ? x1 : z1;
        for(int k = 0; from + k * STEP <= to + 1e-4f; k++) {
            float w = from + k * STEP;
            bool major = fabsf(w - roundf(w)) < 0.01f;
            ImU32 col = major ? IM_COL32(150, 150, 150, 255) : IM_COL32(124, 124, 124, 255);
            V3 a, b;
            if(axis == 0) { a = {w - worldX, groundY, az}; b = {w - worldX, groundY, bz}; }
            else          { a = {ax, groundY, w - worldZ}; b = {bx, groundY, w - worldZ}; }
            // split long lines, so near-plane clipping and perspective stay accurate
            for(int s = 0; s < 8; s++) line(a + (b - a) * (s / 8.0f), a + (b - a) * ((s + 1) / 8.0f), col, major ? 1.5f : 1.0f);
        }
    }
    if(trail != nullptr && trail->size() > 1) {
        for(size_t i = 1; i < trail->size(); i++) {
            auto& p = (*trail)[i - 1]; auto& q = (*trail)[i];
            line(V3{p.first - worldX, groundY + 0.002f, p.second - worldZ}, V3{q.first - worldX, groundY + 0.002f, q.second - worldZ},
                 IM_COL32(255, 140, 60, 160), 2.0f);
        }
    }
}

void DroidView::drawGroundDisc(ImDrawList* dl, ImVec2 center, float focal, const Camera& cam, float groundY,
                               float radius, float feather, ImU32 color) {
    ViewBasis vb = viewBasis(cam);
    const int N = 64;
    ImVec2 pts[2 * N + 1];
    auto proj = [&](V3 p, ImVec2& out) {
        V3 r = p - vb.eye;
        float z = dot(r, vb.fwd);
        if(z < 0.05f) return false;
        out = ImVec2(center.x + dot(r, vb.right) / z * focal, center.y - dot(r, vb.up) / z * focal);
        return true;
    };
    if(!proj(V3{0, groundY, 0}, pts[2 * N])) return;
    for(int i = 0; i < N; i++) {
        float a = 6.2831853f * i / N, c = cosf(a), s = sinf(a);
        if(!proj(V3{radius * c, groundY, radius * s}, pts[i]) || !proj(V3{(radius + feather) * c, groundY, (radius + feather) * s}, pts[N + i])) return;
    }
    // a fan from the centre in the colour, then a ring that fades out
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const ImU32 clear = color & ~IM_COL32_A_MASK;
    dl->PrimReserve(N * 3 + N * 6, 2 * N + 1);
    const unsigned base = dl->_VtxCurrentIdx;
    auto idx = [&](unsigned v) { dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + v)); };
    for(int i = 0; i < N; i++) dl->PrimWriteVtx(pts[i], uv, color);
    for(int i = 0; i < N; i++) dl->PrimWriteVtx(pts[N + i], uv, clear);
    dl->PrimWriteVtx(pts[2 * N], uv, color);
    for(unsigned i = 0; i < unsigned(N); i++) {
        unsigned j = (i + 1) % N;
        idx(2 * N); idx(i); idx(j);
        idx(i); idx(N + i); idx(N + j);
        idx(i); idx(N + j); idx(j);
    }
}

void DroidView::drawTrail(ImDrawList* dl, ImVec2 center, float focal, const Camera& cam, float groundY, float worldX, float worldZ,
                          const std::vector<std::pair<float, float>>& trail, ImU32 color, float thickness, ImVec2 fadeMin, ImVec2 fadeMax,
                          float fadeWidth) {
    if(trail.size() < 2) return;
    ViewBasis vb = viewBasis(cam);
    const float NEAR = 0.05f, alpha = float((color >> IM_COL32_A_SHIFT) & 0xff);
    auto proj = [&](V3 r, float z) { return ImVec2(center.x + dot(r, vb.right) / z * focal, center.y - dot(r, vb.up) / z * focal); };
    auto edge = [&](ImVec2 p) {   // 1 inside, 0 at the edge of the rectangle and outside
        float d = fminf(fminf(p.x - fadeMin.x, fadeMax.x - p.x), fminf(p.y - fadeMin.y, fadeMax.y - p.y));
        return fmaxf(0.0f, fminf(1.0f, d / fadeWidth));
    };
    for(size_t i = 1; i < trail.size(); i++) {
        const auto& p = trail[i - 1]; const auto& q = trail[i];
        V3 ra = V3{p.first - worldX, groundY + 0.002f, p.second - worldZ} - vb.eye, rb = V3{q.first - worldX, groundY + 0.002f, q.second - worldZ} - vb.eye;
        float za = dot(ra, vb.fwd), zb = dot(rb, vb.fwd);
        if(za < NEAR && zb < NEAR) continue;
        if(za < NEAR) { float f = (NEAR - za) / (zb - za); ra = ra + (rb - ra) * f; za = NEAR; }
        else if(zb < NEAR) { float f = (NEAR - zb) / (za - zb); rb = rb + (ra - rb) * f; zb = NEAR; }
        ImVec2 a = proj(ra, za), b = proj(rb, zb);
        float age = float(i) / (trail.size() - 1);   // 0 the oldest, 1 the newest
        float k = age * edge(ImVec2((a.x + b.x) / 2, (a.y + b.y) / 2));
        if(k <= 0.01f) continue;
        dl->AddLine(a, b, (color & ~IM_COL32_A_MASK) | (ImU32(alpha * k) << IM_COL32_A_SHIFT), thickness);
    }
}

void DroidView::draw(ImDrawList* dl, ImVec2 center, float focal, const Camera& cam, const Pose& pose) {
    if(urdfMode_) return;   // URDF models: drawURDF()
    render(dl, center, focal, cam, &pose);
}

static M3 m3From(const float* r) { return M3{{{r[0], r[1], r[2]}, {r[3], r[4], r[5]}, {r[6], r[7], r[8]}}}; }
static M3 rpyMatrix(const float* rpy) { return rotZ(rpy[2]) * rotY(rpy[1]) * rotX(rpy[0]); }   // URDF: fixed axes x, y, z
static M3 axisAngle(V3 a, float q) {
    a = normalize(a);
    float c = cosf(q), s = sinf(q), t = 1 - c;
    return M3{{{t * a.x * a.x + c, t * a.x * a.y - s * a.z, t * a.x * a.z + s * a.y},
               {t * a.x * a.y + s * a.z, t * a.y * a.y + c, t * a.y * a.z - s * a.x},
               {t * a.x * a.z - s * a.y, t * a.y * a.z + s * a.x, t * a.z * a.z + c}}};
}

// Forward kinematics in the URDF frame: per link its rotation and position, roots (links that are no joint's child)
// at the origin
static void forwardKinematics(const UrdfModel& urdf_, const std::map<std::string, float>& joints, std::vector<M3>& R, std::vector<V3>& t) {
    size_t n = urdf_.links.size();
    R.assign(n, M3{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}});
    t.assign(n, V3{0, 0, 0});
    std::vector<bool> done(n, true);
    for(const UrdfJoint& j: urdf_.joints) done[urdf_.linkIndex(j.child)] = false;
    for(size_t pass = 0; pass < n; pass++) {
        bool progress = false;
        for(const UrdfJoint& j: urdf_.joints) {
            int pi = urdf_.linkIndex(j.parent), ci = urdf_.linkIndex(j.child);
            if(done[ci] || !done[pi]) continue;
            auto value = [&](const std::string& n) { auto it = joints.find(n); return it == joints.end() ? 0.0f : it->second; };
            float q = j.mimic.empty() ? value(j.name) : value(j.mimic) * j.mimicMultiplier + j.mimicOffset;
            M3 Ro = rpyMatrix(j.rpy);
            V3 to = {j.xyz[0], j.xyz[1], j.xyz[2]};
            M3 Rj = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
            V3 tj = {0, 0, 0};
            V3 axis = {j.axis[0], j.axis[1], j.axis[2]};
            if(j.type == UrdfJoint::REVOLUTE || j.type == UrdfJoint::CONTINUOUS) Rj = axisAngle(axis, q);
            else if(j.type == UrdfJoint::PRISMATIC) tj = normalize(axis) * q;
            R[ci] = R[pi] * Ro * Rj;
            t[ci] = R[pi] * (to + Ro * tj) + t[pi];
            done[ci] = true;
            progress = true;
        }
        if(!progress) break;
    }
}

bool DroidView::loadURDF(const std::string& path, std::string& error, const std::string& colorsFile, const std::string& colors) {
    UrdfModel m;
    if(!m.load(path, error)) return false;
    // colours by material name: the model's own colors.txt, then the builder's (e.g. their droid's paint), then
    // the droid's (a variant that shares the model)
    std::map<std::string, V3> palette;
    readPalette(m.folder + "colors.txt", palette);
    if(!colorsFile.empty()) readPalette(colorsFile, palette);
    if(!colors.empty()) { std::istringstream cs(colors); readPalette(cs, palette); }
    auto colour = [&](Part& p, const std::string& material, float r, float g, float b) {
        auto it = material.empty() ? palette.end() : palette.find(material);
        if(it != palette.end()) { p.r = it->second.x; p.g = it->second.y; p.b = it->second.z; }
        else { p.r = r; p.g = g; p.b = b; }
    };
    std::vector<Part> parts;
    size_t tris = 0;
    for(size_t li = 0; li < m.links.size(); li++) {
        for(const UrdfVisual& vis: m.links[li].visuals) {
            Part p;
            p.name = m.links[li].name;
            p.link = int(li);
            p.cutaway = int(m.links[li].cutaway);
            colour(p, vis.material, vis.rgba[0], vis.rgba[1], vis.rgba[2]);
            M3 R = rpyMatrix(vis.rpy);
            for(int i = 0; i < 3; i++) for(int j = 0; j < 3; j++) p.vis[3 * i + j] = R.m[i][j];
            p.vis[9] = vis.xyz[0]; p.vis[10] = vis.xyz[1]; p.vis[11] = vis.xyz[2];
            auto vtx = [&](float x, float y, float z) { p.v.insert(p.v.end(), {x, y, z}); return uint32_t(p.v.size() / 3 - 1); };
            const float PI = 3.14159265f;
            if(vis.geometry == UrdfVisual::MESH) {
                std::vector<V3> verts;
                std::vector<LoadPart> lp;
                std::string ext = lowerExt(vis.mesh), err;
                bool ok = ext == "stl" ? readStl(vis.mesh, verts, lp, err) : ext == "obj" ? readObj(vis.mesh, verts, lp, err) : false;
                if(!ok) { error = err.empty() ? "Unknown mesh format: " + vis.mesh : err; return false; }
                std::vector<const LoadPart*> groups;
                for(const LoadPart& part: lp) if(!part.idx.empty()) groups.push_back(&part);
                if(groups.size() <= 1) {   // one colour: the visual's
                    for(V3& v: verts) vtx(v.x * vis.meshScale[0], v.y * vis.meshScale[1], v.z * vis.meshScale[2]);
                    for(auto& part: lp) p.idx.insert(p.idx.end(), part.idx.begin(), part.idx.end());
                } else {
                    // an OBJ with several materials: a part per material group, each with its own vertices,
                    // coloured by the palette, else the .mtl file's colour (no material: the visual's colour)
                    for(const LoadPart* g: groups) {
                        Part q;
                        q.name = p.name; q.link = p.link; memcpy(q.vis, p.vis, sizeof(q.vis));
                        if(g->material.empty()) colour(q, vis.material, vis.rgba[0], vis.rgba[1], vis.rgba[2]);
                        else colour(q, g->material, g->r, g->g, g->b);
                        std::vector<uint32_t> remap(verts.size(), UINT32_MAX);
                        for(uint32_t i: g->idx) {
                            if(remap[i] == UINT32_MAX) {
                                remap[i] = uint32_t(q.v.size() / 3);
                                q.v.insert(q.v.end(), {verts[i].x * vis.meshScale[0], verts[i].y * vis.meshScale[1], verts[i].z * vis.meshScale[2]});
                            }
                            q.idx.push_back(remap[i]);
                        }
                        tris += q.idx.size() / 3;
                        parts.push_back(std::move(q));
                    }
                }
            } else if(vis.geometry == UrdfVisual::BOX) {
                float hx = vis.size[0] / 2, hy = vis.size[1] / 2, hz = vis.size[2] / 2;
                for(int i = 0; i < 8; i++) vtx(i & 1 ? hx : -hx, i & 2 ? hy : -hy, i & 4 ? hz : -hz);
                static const uint32_t f[] = {0,2,3, 0,3,1, 4,5,7, 4,7,6, 0,1,5, 0,5,4, 2,6,7, 2,7,3, 0,4,6, 0,6,2, 1,3,7, 1,7,5};
                p.idx.assign(f, f + 36);
            } else if(vis.geometry == UrdfVisual::CYLINDER) {
                const int N = 32;
                float r = vis.radius, h = vis.length / 2;
                uint32_t c0 = vtx(0, 0, -h), c1 = vtx(0, 0, h);
                for(int i = 0; i < N; i++) { float a = 2 * PI * i / N; vtx(r * cosf(a), r * sinf(a), -h); vtx(r * cosf(a), r * sinf(a), h); }
                for(int i = 0; i < N; i++) {
                    uint32_t a0 = 2 + 2 * i, a1 = a0 + 1, b0 = 2 + 2 * ((i + 1) % N), b1 = b0 + 1;
                    p.idx.insert(p.idx.end(), {a0, b0, a1, a1, b0, b1, c0, b0, a0, c1, a1, b1});
                }
            } else {   // sphere
                const int NA = 24, NB = 12;
                float r = vis.radius;
                for(int j = 0; j <= NB; j++) {
                    float e = -PI / 2 + PI * j / NB;
                    for(int i = 0; i < NA; i++) { float a = 2 * PI * i / NA; vtx(r * cosf(e) * cosf(a), r * cosf(e) * sinf(a), r * sinf(e)); }
                }
                for(int j = 0; j < NB; j++)
                    for(int i = 0; i < NA; i++) {
                        uint32_t a = j * NA + i, b = j * NA + (i + 1) % NA, c = a + NA, d = b + NA;
                        p.idx.insert(p.idx.end(), {a, b, c, c, b, d});
                    }
            }
            tris += p.idx.size() / 3;
            if(!p.idx.empty()) parts.push_back(std::move(p));
        }
    }
    if(tris > 400000) { error = "The model has " + std::to_string(tris) + " triangles; reduce it to 400,000 or fewer"; return false; }
    parts_ = std::move(parts);
    for(Part& p: parts_) smoothNormals(p);
    urdf_ = std::move(m);
    urdfMode_ = true;
    articulated_ = false;
    // its height at the zero pose (for framing it in a view)
    std::vector<M3> R;
    std::vector<V3> t;
    forwardKinematics(urdf_, {}, R, t);
    urdfHeight_ = 0;
    V3 lo = {1e9f, 1e9f, 0}, hi = {-1e9f, -1e9f, 0};
    for(const Part& p: parts_) {
        if(p.link < 0 || size_t(p.link) >= R.size()) continue;
        M3 Rv = m3From(p.vis);
        for(size_t i = 0; i + 2 < p.v.size(); i += 3) {
            V3 w = R[p.link] * (Rv * V3{p.v[i], p.v[i + 1], p.v[i + 2]} + V3{p.vis[9], p.vis[10], p.vis[11]}) + t[p.link];
            urdfHeight_ = std::max(urdfHeight_, w.z);
            lo = {std::min(lo.x, w.x), std::min(lo.y, w.y), 0}; hi = {std::max(hi.x, w.x), std::max(hi.y, w.y), 0};
        }
    }
    urdfFootprint_ = hi.x > lo.x ? std::max(hi.x - lo.x, hi.y - lo.y) : 0;
    return true;
}

void DroidView::drawURDF(ImDrawList* dl, ImVec2 center, float focal, const Camera& cam, const std::map<std::string, float>& joints,
                         float groundY) {
    if(!urdfMode_) return;
    size_t n = urdf_.links.size();
    std::vector<M3> R;
    std::vector<V3> t;
    forwardKinematics(urdf_, joints, R, t);
    // into the view frame (x forward, y up, z right): (x, z + groundY, -y)
    const M3 C = {{{1, 0, 0}, {0, 0, 1}, {0, -1, 0}}};
    linkXf_.assign(n * 12, 0);
    for(size_t i = 0; i < n; i++) {
        M3 Rv = C * R[i];
        V3 tv = C * t[i];
        tv.y += groundY;
        for(int a = 0; a < 3; a++) for(int b = 0; b < 3; b++) linkXf_[12 * i + 3 * a + b] = Rv.m[a][b];
        linkXf_[12 * i + 9] = tv.x; linkXf_[12 * i + 10] = tv.y; linkXf_[12 * i + 11] = tv.z;
    }
    render(dl, center, focal, cam, nullptr);
}

void DroidView::smoothNormals(Part& p) {
    // merge vertices at the same position (to 1 micrometre)
    std::unordered_map<uint64_t, uint32_t> at;
    std::vector<float> v;
    std::vector<uint32_t> remap(p.v.size() / 3);
    for(size_t i = 0; i < p.v.size() / 3; i++) {
        auto q = [&](int k) { return uint64_t(int64_t(llroundf(p.v[3 * i + k] * 1e6f)) & 0x1fffff); };
        uint64_t key = q(0) | (q(1) << 21) | (q(2) << 42);
        auto it = at.find(key);
        if(it == at.end()) { it = at.emplace(key, uint32_t(v.size() / 3)).first; v.insert(v.end(), {p.v[3 * i], p.v[3 * i + 1], p.v[3 * i + 2]}); }
        remap[i] = it->second;
    }
    for(uint32_t& i: p.idx) i = remap[i];
    p.v = std::move(v);
    // area-weighted face normals, summed per vertex (orientation: faces of a closed CAD surface agree, mostly)
    p.n.assign(p.v.size(), 0.0f);
    auto V = [&](uint32_t i) { return V3{p.v[3 * i], p.v[3 * i + 1], p.v[3 * i + 2]}; };
    for(size_t t = 0; t + 2 < p.idx.size(); t += 3) {
        V3 n = cross(V(p.idx[t + 1]) - V(p.idx[t]), V(p.idx[t + 2]) - V(p.idx[t]));
        for(int k = 0; k < 3; k++) { uint32_t i = p.idx[t + k]; p.n[3 * i] += n.x; p.n[3 * i + 1] += n.y; p.n[3 * i + 2] += n.z; }
    }
    for(size_t i = 0; i < p.n.size(); i += 3) {
        V3 n = normalize(V3{p.n[i], p.n[i + 1], p.n[i + 2]});
        p.n[i] = n.x; p.n[i + 1] = n.y; p.n[i + 2] = n.z;
    }
}

// The triangle pipeline: per part a rotation and offset into the view frame -- from the pose (the simple D-O), or from
// the URDF link transforms (pose == nullptr) -- then shading, depth sort, drawing.
void DroidView::render(ImDrawList* dl, ImVec2 center, float focal, const Camera& cam, const Pose* posePtr) {
    if(parts_.empty()) return;
    Pose pose0;
    const Pose& pose = posePtr ? *posePtr : pose0;

    ViewBasis vb = viewBasis(cam);
    V3 eye = vb.eye, fwd = vb.fwd, right = vb.right, up = vb.up;
    V3 light = normalize(right * -0.4f + up * 0.8f - fwd * 0.5f); // from the upper left, behind the camera

    // perspective, or orthographic for elevations (focal = pixels per metre)
    const bool ortho = cam.ortho;
    auto proj = [&](V3 r, float z) {
        float k = ortho ? focal : focal / z;
        return ImVec2(center.x + dot(r, right) * k, center.y - dot(r, up) * k);
    };
    const float NEAR = ortho ? -1e9f : 0.05f;   // an elevation draws everything, whatever its depth

    M3 yaw = rotY(-pose.yaw * D2R);
    tris_.clear();
    for(const Part& p: parts_) {
        M3 rot = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
        V3 offset = {0, 0, 0};
        if(p.cutaway == UrdfLink::INSIDE && !cam.cutaway) continue;
        // a shell in a cutaway view: triangles nearer than the link's origin are cut away
        bool cut = cam.cutaway && p.cutaway == UrdfLink::SHELL && posePtr == nullptr;
        float cutDepth = 0;
        if(posePtr == nullptr) {
            if(p.link < 0 || size_t(p.link) * 12 + 12 > linkXf_.size()) continue;
            if(cut) { const float* x = &linkXf_[12 * p.link]; cutDepth = dot(V3{x[9], x[10], x[11]} - eye, fwd); }
            const float* x = &linkXf_[12 * p.link];
            M3 Rl = m3From(x), Rv = m3From(p.vis);
            rot = Rl * Rv;
            offset = Rl * V3{p.vis[9], p.vis[10], p.vis[11]} + V3{x[9], x[10], x[11]};
        }
        else if(!articulated_) {}
        else if(p.name == "wheelL" || p.name == "tyreL") rot = rotZ(-pose.wheelAngle);
        else if(p.name == "wheelR" || p.name == "tyreR") rot = rotZ(-(std::isnan(pose.wheelAngleR) ? pose.wheelAngle : pose.wheelAngleR));
        else if(p.name == "chassis") rot = rotZ(pose.bodyTilt * D2R); // + swings the chassis forward, as in the simulation
        else if(p.name == "neck") rot = rotZ(-pose.neckTilt * D2R);     // + = forward (simulation: neck group rotation -phi)
        else if(p.name == "head") {
            // three.js 'YXZ' Euler as in the simulation: heading about y, then roll about x, then pitch about z; the
            // head sits on the neck, which turns about the axle
            M3 neck = rotZ(-pose.neckTilt * D2R);
            rot = neck * rotY(-pose.headHeading * D2R) * rotX(-pose.headRoll * D2R) * rotZ(pose.headPitch * D2R);
            offset = neck * V3{headPivot_[0], headPivot_[1], headPivot_[2]};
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
        bool smooth = p.n.size() == p.v.size();
        if(smooth) {   // once per vertex, not per triangle corner
            scratchN_.resize(nV * 3);
            for(size_t i = 0; i < nV; i++) {
                V3 nv = full * V3{p.n[3 * i], p.n[3 * i + 1], p.n[3 * i + 2]};
                scratchN_[3 * i] = nv.x; scratchN_[3 * i + 1] = nv.y; scratchN_[3 * i + 2] = nv.z;
            }
        }
        const float CREASE = 0.766f;   // cos 40 deg: where the surface bends more, the corner keeps the face's normal
        auto colour = [&](float shade) { return IM_COL32((int)(255 * p.r * shade), (int)(255 * p.g * shade), (int)(255 * p.b * shade), 255); };
        for(size_t t = 0; t + 2 < p.idx.size(); t += 3) {
            V3 a = W(p.idx[t]), b = W(p.idx[t + 1]), c = W(p.idx[t + 2]);
            // Two-sided: the CAD export's winding isn't consistent everywhere, and the depth sort handles hidden
            // faces anyway. The normal is turned towards the viewer for the shading.
            V3 nf = normalize(cross(b - a, c - a));
            float flip = dot(nf, eye - a) < 0 ? -1.0f : 1.0f;
            V3 n = nf * flip;
            float shade = 0.38f + 0.62f * std::max(0.0f, dot(n, light));
            float sh[3] = {shade, shade, shade};
            if(smooth) {
                // per corner: the vertex normal (rotated with the part), unless the surface bends sharply there
                for(int k = 0; k < 3; k++) {
                    uint32_t i = p.idx[t + k];
                    V3 nv = {scratchN_[3 * i], scratchN_[3 * i + 1], scratchN_[3 * i + 2]};
                    if(dot(nv, nf) < CREASE) continue;
                    sh[k] = 0.38f + 0.62f * std::max(0.0f, dot(nv * flip, light));
                }
            }
            V3 ra = a - eye, rb = b - eye, rc = c - eye;
            float za = dot(ra, fwd), zb = dot(rb, fwd), zc = dot(rc, fwd);
            if(za < NEAR || zb < NEAR || zc < NEAR) continue; // behind the camera
            if(cut && za + zb + zc < 3 * cutDepth) continue;
            Tri tri;
            tri.depth = za + zb + zc;
            tri.a = proj(ra, za); tri.b = proj(rb, zb); tri.c = proj(rc, zc);
            tri.ca = colour(sh[0]); tri.cb = colour(sh[1]); tri.cc = colour(sh[2]);
            tris_.push_back(tri);
        }
    }
    // the scene around the droid (obstacles), flat shaded
    if(scene_ != nullptr) {
        for(const SceneTri& st: *scene_) {
            V3 a = {st.v[0] - sceneOff_[0], st.v[1] - sceneOff_[1], st.v[2] - sceneOff_[2]};
            V3 b = {st.v[3] - sceneOff_[0], st.v[4] - sceneOff_[1], st.v[5] - sceneOff_[2]};
            V3 c = {st.v[6] - sceneOff_[0], st.v[7] - sceneOff_[1], st.v[8] - sceneOff_[2]};
            V3 ra = a - eye, rb = b - eye, rc = c - eye;
            float za = dot(ra, fwd), zb = dot(rb, fwd), zc = dot(rc, fwd);
            if(za < NEAR || zb < NEAR || zc < NEAR) continue;
            V3 n = normalize(cross(b - a, c - a));
            if(dot(n, eye - a) < 0) n = n * -1.0f;
            float shade = 0.38f + 0.62f * std::max(0.0f, dot(n, light));
            ImU32 col = IM_COL32((int)(255 * st.r * shade), (int)(255 * st.g * shade), (int)(255 * st.b * shade), 255);
            Tri tri;
            tri.depth = za + zb + zc;
            tri.a = proj(ra, za); tri.b = proj(rb, zb); tri.c = proj(rc, zc);
            tri.ca = tri.cb = tri.cc = col;
            tris_.push_back(tri);
        }
    }
    // Back to front. A radix sort over (depth key, index): linear time -- std::sort of the triangles themselves
    // took most of the frame for a full-resolution CAD model (300,000+ triangles). Depths are positive, so their
    // float bits sort like the values; inverted, the farthest comes first.
    const size_t n = tris_.size();
    order_.resize(n); orderTmp_.resize(n);
    for(size_t i = 0; i < n; i++) {
        uint32_t bits; memcpy(&bits, &tris_[i].depth, 4);
        order_[i] = (uint64_t)~bits << 32 | (uint32_t)i;
    }
    for(int shift = 32; shift < 64; shift += 8) {   // 4 passes of 8 bits over the key half
        size_t count[257] = {0};
        for(size_t i = 0; i < n; i++) count[((order_[i] >> shift) & 0xff) + 1]++;
        for(int k = 0; k < 256; k++) count[k + 1] += count[k];
        for(size_t i = 0; i < n; i++) orderTmp_[count[(order_[i] >> shift) & 0xff]++] = order_[i];
        order_.swap(orderTmp_);
    }

    // Anti-aliased fill would add a fringe to every one of these small triangles: off for the model.
    ImDrawListFlags saved = dl->Flags;
    dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    // one batch, a colour per corner (Gouraud shading)
    if(!tris_.empty()) {
        ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        dl->PrimReserve(int(tris_.size() * 3), int(tris_.size() * 3));
        for(uint64_t o: order_) {
            const Tri& t = tris_[(uint32_t)o];
            ImDrawIdx i0 = (ImDrawIdx)dl->_VtxCurrentIdx;
            dl->PrimWriteIdx(i0); dl->PrimWriteIdx(i0 + 1); dl->PrimWriteIdx(i0 + 2);
            dl->PrimWriteVtx(t.a, uv, t.ca); dl->PrimWriteVtx(t.b, uv, t.cb); dl->PrimWriteVtx(t.c, uv, t.cc);
        }
    }
    dl->Flags = saved;
}
