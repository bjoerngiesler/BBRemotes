#include "UrdfModel.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>

namespace {

// ---- a minimal XML reader: elements, attributes, nesting; comments, <?...?> and <!...> are skipped
struct XmlNode {
    std::string name;
    std::map<std::string, std::string> attrs;
    std::vector<std::unique_ptr<XmlNode>> children;
    const XmlNode* child(const std::string& n) const {
        for(auto& c: children) if(c->name == n) return c.get();
        return nullptr;
    }
    std::string attr(const std::string& n, const std::string& def = "") const {
        auto it = attrs.find(n);
        return it == attrs.end() ? def : it->second;
    }
};

class XmlReader {
public:
    explicit XmlReader(const std::string& text): s_(text) {}
    std::unique_ptr<XmlNode> parse(std::string& error) {
        auto root = std::make_unique<XmlNode>();
        root->name = "#document";
        std::vector<XmlNode*> stack{root.get()};
        while(p_ < s_.size()) {
            size_t lt = s_.find('<', p_);
            if(lt == std::string::npos) break;
            p_ = lt;
            if(s_.compare(p_, 4, "<!--") == 0) { size_t e = s_.find("-->", p_); if(e == std::string::npos) break; p_ = e + 3; continue; }
            if(s_.compare(p_, 2, "<?") == 0 || s_.compare(p_, 2, "<!") == 0) { size_t e = s_.find('>', p_); if(e == std::string::npos) break; p_ = e + 1; continue; }
            if(s_.compare(p_, 2, "</") == 0) {
                size_t e = s_.find('>', p_);
                if(e == std::string::npos) { error = "unterminated end tag"; return nullptr; }
                std::string n = trim(s_.substr(p_ + 2, e - p_ - 2));
                if(stack.size() < 2 || stack.back()->name != n) { error = "mismatched </" + n + ">"; return nullptr; }
                stack.pop_back();
                p_ = e + 1;
                continue;
            }
            // start tag
            p_++;
            auto node = std::make_unique<XmlNode>();
            node->name = readName();
            bool selfClosing = false;
            while(p_ < s_.size()) {
                skipSpace();
                if(s_[p_] == '/') { selfClosing = true; p_++; continue; }
                if(s_[p_] == '>') { p_++; break; }
                std::string an = readName();
                if(an.empty()) { error = "bad attribute in <" + node->name + ">"; return nullptr; }
                skipSpace();
                if(p_ >= s_.size() || s_[p_] != '=') { error = "attribute " + an + " without value"; return nullptr; }
                p_++;
                skipSpace();
                char q = s_[p_];
                if(q != '"' && q != '\'') { error = "attribute " + an + " not quoted"; return nullptr; }
                size_t e = s_.find(q, p_ + 1);
                if(e == std::string::npos) { error = "unterminated attribute"; return nullptr; }
                node->attrs[an] = s_.substr(p_ + 1, e - p_ - 1);
                p_ = e + 1;
            }
            XmlNode* raw = node.get();
            stack.back()->children.push_back(std::move(node));
            if(!selfClosing) stack.push_back(raw);
        }
        if(stack.size() != 1) { error = "unclosed <" + stack.back()->name + ">"; return nullptr; }
        return root;
    }
private:
    static std::string trim(const std::string& x) {
        size_t a = x.find_first_not_of(" \t\r\n"), b = x.find_last_not_of(" \t\r\n");
        return a == std::string::npos ? "" : x.substr(a, b - a + 1);
    }
    void skipSpace() { while(p_ < s_.size() && isspace((unsigned char)s_[p_])) p_++; }
    std::string readName() {
        size_t a = p_;
        while(p_ < s_.size() && (isalnum((unsigned char)s_[p_]) || s_[p_] == '_' || s_[p_] == ':' || s_[p_] == '-' || s_[p_] == '.')) p_++;
        return s_.substr(a, p_ - a);
    }
    const std::string& s_;
    size_t p_ = 0;
};

void floats(const std::string& text, float* out, int n) {
    std::istringstream in(text);
    for(int i = 0; i < n; i++) { float v; if(in >> v) out[i] = v; }
}

void origin(const XmlNode* n, float* xyz, float* rpy) {
    if(n == nullptr) return;
    floats(n->attr("xyz"), xyz, 3);
    floats(n->attr("rpy"), rpy, 3);
}

} // namespace

int UrdfModel::linkIndex(const std::string& n) const {
    for(size_t i = 0; i < links.size(); i++) if(links[i].name == n) return int(i);
    return -1;
}

bool UrdfModel::load(const std::string& path, std::string& error) {
    std::ifstream f(path);
    if(!f) { error = "Can't open " + path; return false; }
    std::stringstream buf;
    buf << f.rdbuf();
    std::string text = buf.str();
    XmlReader reader(text);
    std::string perr;
    std::unique_ptr<XmlNode> doc = reader.parse(perr);
    if(!doc) { error = path + ": " + perr; return false; }
    const XmlNode* robot = doc->child("robot");
    if(robot == nullptr) { error = path + ": no <robot>"; return false; }

    UrdfModel m;
    m.name = robot->attr("name");
    size_t slash = path.find_last_of("/\\");
    m.folder = slash == std::string::npos ? "" : path.substr(0, slash + 1);
    std::map<std::string, std::vector<float>> materials;   // named materials defined at top level
    for(auto& c: robot->children) {
        if(c->name == "material") {
            std::vector<float> rgba = {0.72f, 0.74f, 0.78f, 1};
            if(const XmlNode* col = c->child("color")) floats(col->attr("rgba"), rgba.data(), 4);
            materials[c->attr("name")] = rgba;
        }
    }
    for(auto& c: robot->children) {
        if(c->name == "link") {
            UrdfLink l;
            l.name = c->attr("name");
            for(auto& v: c->children) {
                if(v->name == "bbr:cutaway") {
                    std::string role = v->attr("role");
                    l.cutaway = role == "shell" ? UrdfLink::SHELL : role == "inside" ? UrdfLink::INSIDE : UrdfLink::NORMAL;
                    continue;
                }
                if(v->name != "visual") continue;
                UrdfVisual vis;
                origin(v->child("origin"), vis.xyz, vis.rpy);
                const XmlNode* g = v->child("geometry");
                if(g == nullptr) continue;
                if(const XmlNode* mesh = g->child("mesh")) {
                    vis.geometry = UrdfVisual::MESH;
                    std::string fn = mesh->attr("filename");
                    if(fn.compare(0, 10, "package://") == 0) fn = fn.substr(fn.find('/', 10) + 1); // package://pkg/file -> file
                    if(fn.compare(0, 7, "file://") == 0) fn = fn.substr(7);
                    vis.mesh = (!fn.empty() && fn[0] == '/') ? fn : m.folder + fn;
                    if(mesh->attrs.count("scale")) floats(mesh->attr("scale"), vis.meshScale, 3);
                } else if(const XmlNode* b = g->child("box")) {
                    vis.geometry = UrdfVisual::BOX;
                    floats(b->attr("size"), vis.size, 3);
                } else if(const XmlNode* cy = g->child("cylinder")) {
                    vis.geometry = UrdfVisual::CYLINDER;
                    vis.radius = strtof(cy->attr("radius", "0.05").c_str(), nullptr);
                    vis.length = strtof(cy->attr("length", "0.1").c_str(), nullptr);
                } else if(const XmlNode* sp = g->child("sphere")) {
                    vis.geometry = UrdfVisual::SPHERE;
                    vis.radius = strtof(sp->attr("radius", "0.05").c_str(), nullptr);
                } else continue;
                if(const XmlNode* mat = v->child("material")) {
                    vis.material = mat->attr("name");
                    if(const XmlNode* col = mat->child("color")) floats(col->attr("rgba"), vis.rgba, 4);
                    else {
                        auto it = materials.find(mat->attr("name"));
                        if(it != materials.end()) for(int i = 0; i < 4; i++) vis.rgba[i] = it->second[i];
                    }
                }
                l.visuals.push_back(vis);
            }
            m.links.push_back(l);
        } else if(c->name == "joint") {
            UrdfJoint j;
            j.name = c->attr("name");
            std::string t = c->attr("type");
            j.type = t == "revolute" ? UrdfJoint::REVOLUTE : t == "continuous" ? UrdfJoint::CONTINUOUS :
                     t == "prismatic" ? UrdfJoint::PRISMATIC : UrdfJoint::FIXED;
            if(const XmlNode* p = c->child("parent")) j.parent = p->attr("link");
            if(const XmlNode* ch = c->child("child")) j.child = ch->attr("link");
            origin(c->child("origin"), j.xyz, j.rpy);
            if(const XmlNode* a = c->child("axis")) floats(a->attr("xyz"), j.axis, 3);
            if(const XmlNode* lim = c->child("limit")) {
                j.hasLimit = true;
                j.lower = strtof(lim->attr("lower", "0").c_str(), nullptr);
                j.upper = strtof(lim->attr("upper", "0").c_str(), nullptr);
            }
            if(const XmlNode* mi = c->child("mimic")) {
                j.mimic = mi->attr("joint");
                j.mimicMultiplier = strtof(mi->attr("multiplier", "1").c_str(), nullptr);
                j.mimicOffset = strtof(mi->attr("offset", "0").c_str(), nullptr);
            }
            for(auto& s: c->children) {
                if(s->name != "bbr:source") continue;
                UrdfSource src;
                if(s->attrs.count("telemetry")) { src.kind = UrdfSource::TELEMETRY; src.key = s->attr("telemetry"); }
                else if(s->attrs.count("state")) { src.kind = UrdfSource::STATE; src.key = s->attr("state"); }
                else if(s->attrs.count("integrate")) { src.kind = UrdfSource::INTEGRATE; src.key = s->attr("integrate"); }
                else if(s->attrs.count("odometry")) { src.kind = UrdfSource::ODOMETRY; src.key = s->attr("odometry"); }
                else continue;
                src.scale = strtof(s->attr("scale", "1").c_str(), nullptr);
                src.offset = strtof(s->attr("offset", "0").c_str(), nullptr);
                j.sources.push_back(src);
            }
            if(j.parent.empty() || j.child.empty()) { error = path + ": joint " + j.name + " without parent or child"; return false; }
            m.joints.push_back(j);
        }
    }
    for(auto& j: m.joints) {
        if(m.linkIndex(j.parent) < 0 || m.linkIndex(j.child) < 0) { error = path + ": joint " + j.name + " names an unknown link"; return false; }
    }
    if(m.links.empty()) { error = path + ": no links"; return false; }
    *this = std::move(m);
    return true;
}
