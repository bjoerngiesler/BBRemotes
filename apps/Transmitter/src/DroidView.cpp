#include "DroidView.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "models/DOModel.inc"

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

bool DroidView::loadDO() {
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
    return !parts_.empty();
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
        M3 rot;
        V3 offset = {0, 0, 0};
        if(p.name == "wheelL" || p.name == "wheelR" || p.name == "tyreL" || p.name == "tyreR") rot = rotZ(-pose.wheelAngle);
        else if(p.name == "chassis") rot = rotZ(pose.bodyTilt * D2R); // + swings the chassis forward, as in the simulation
        else if(p.name == "head") {
            // three.js 'YXZ' Euler as in the simulation: heading about y, then roll about x, then pitch about z
            rot = rotY(-pose.headHeading * D2R) * rotX(-pose.headRoll * D2R) * rotZ(pose.headPitch * D2R);
            offset = {headPivot_[0], headPivot_[1], headPivot_[2]};
        } else rot = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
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
