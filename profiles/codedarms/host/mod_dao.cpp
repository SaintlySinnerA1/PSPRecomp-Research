#include "mod_dao.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

namespace vcs::mod::dao {
namespace {

[[noreturn]] void fail(const std::string &message) { throw std::runtime_error(message); }

std::string lower(std::string text) {
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool ends_with(const std::string &text, const std::string &suffix) {
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool glob_match(const char *pattern, const char *text) {
    if (*pattern == '\0') return *text == '\0';
    if (*pattern == '*') return glob_match(pattern + 1, text) || (*text != '\0' && glob_match(pattern, text + 1));
    if (*text == '\0') return false;
    if (*pattern == '?' || *pattern == *text) return glob_match(pattern + 1, text + 1);
    return false;
}

std::uint16_t le16(const std::uint8_t *p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }
std::uint32_t le32(const std::uint8_t *p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
std::uint64_t le64(const std::uint8_t *p) { return le32(p) | (static_cast<std::uint64_t>(le32(p + 4)) << 32); }
float lef(const std::uint8_t *p) {
    const std::uint32_t bits = le32(p);
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

float half_to_float(std::uint16_t h) {
    const std::uint32_t sign = (h >> 15) & 1u, exponent = (h >> 10) & 0x1Fu, mantissa = h & 0x3FFu;
    float value;
    if (exponent == 0u) value = std::ldexp(static_cast<float>(mantissa), -24);
    else if (exponent == 31u) value = mantissa != 0u ? NAN : INFINITY;
    else value = std::ldexp(static_cast<float>(mantissa | 0x400u), static_cast<int>(exponent) - 25);
    return sign != 0u ? -value : value;
}

std::string utf16_name(const std::uint8_t *p, std::size_t chars) {
    std::string out;
    for (std::size_t i = 0; i < chars; ++i) {
        const std::uint16_t c = le16(p + i * 2u);
        if (c == 0u) break;
        out.push_back(c < 0x80u ? static_cast<char>(c) : '?');
    }
    return out;
}

std::vector<std::uint8_t> read_file(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) fail("cannot open " + path.string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

// ---------------------------------------------------------------- archives

struct Resource {
    std::filesystem::path file;
    std::uint64_t offset{0};
    std::uint32_t size{0};
    bool loose{false};
};

std::mutex g_mutex;
std::filesystem::path g_root;
bool g_root_set{false};
bool g_indexed{false};
std::unordered_map<std::string, Resource> g_index;

std::filesystem::path find_root() {
    std::vector<std::filesystem::path> candidates;
    if (const char *env = std::getenv("PSPRECOMP_DAO_DIR"); env != nullptr && *env != '\0') candidates.emplace_back(env);
    for (const char *steam : {"C:/Program Files (x86)/Steam/steamapps/common", "C:/Program Files/Steam/steamapps/common",
                              "D:/SteamLibrary/steamapps/common", "E:/SteamLibrary/steamapps/common"})
        for (const char *game : {"Dragon Age Ultimate Edition", "Dragon Age Origins", "Dragon Age Origins Ultimate Edition"})
            candidates.push_back(std::filesystem::path(steam) / game);
    candidates.emplace_back("C:/Program Files (x86)/Dragon Age");
    for (const auto &candidate : candidates) {
        std::error_code ec;
        if (std::filesystem::is_directory(candidate / "packages" / "core" / "data", ec)) return candidate;
    }
    return {};
}

// ERF V2.0 (and RIM, same layout) and uncompressed, unencrypted V2.2.
void index_erf(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    std::uint8_t header[56];
    if (!file.read(reinterpret_cast<char *>(header), sizeof header)) return;
    const std::string magic = utf16_name(header, 8);
    std::size_t entry_size = 0, start = 0;
    if (magic == "ERF V2.0") {
        entry_size = 72;
        start = 32;
    } else if (magic == "ERF V2.2") {
        const std::uint32_t flags = le32(header + 32);
        if ((flags & 0xF0u) != 0u || (flags & 0xE0000000u) != 0u) return;  // encrypted / compressed
        entry_size = 76;
        start = 56;
    } else {
        return;
    }
    const std::uint32_t count = le32(header + 16);
    if (count == 0u || count > 1000000u) return;
    std::vector<std::uint8_t> toc(static_cast<std::size_t>(count) * entry_size);
    file.seekg(static_cast<std::streamoff>(start));
    if (!file.read(reinterpret_cast<char *>(toc.data()), static_cast<std::streamsize>(toc.size()))) return;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint8_t *e = toc.data() + static_cast<std::size_t>(i) * entry_size;
        std::string name = lower(utf16_name(e, 32));
        if (name.empty()) continue;
        g_index.try_emplace(std::move(name), Resource{path, le32(e + 64), le32(e + 68), false});
    }
}

bool skipped_folder(const std::string &name) {
    return name == "audio" || name == "movies" || name == "talktables" || name == "env" || name == "medium" ||
           name == "cursors";
}

// Everything under `folder`: archives, plus loose files when `loose`.
void index_folder(const std::filesystem::path &folder, bool loose) {
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) return;
    std::vector<std::filesystem::path> files, folders;
    for (const auto &entry : std::filesystem::directory_iterator(folder, ec)) {
        if (entry.is_directory(ec)) folders.push_back(entry.path());
        else files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    std::sort(folders.begin(), folders.end());
    for (const auto &path : files) {
        const std::string extension = lower(path.extension().string());
        if (extension == ".erf" || extension == ".rim") index_erf(path);
        else if (loose) g_index.try_emplace(lower(path.filename().string()), Resource{path, 0, 0, true});
    }
    for (const auto &path : folders)
        if (!skipped_folder(lower(path.filename().string()))) index_folder(path, loose);
}

void ensure_index() {
    if (g_indexed) return;
    g_indexed = true;
    g_index.clear();
    if (!g_root_set) {
        g_root = find_root();
        g_root_set = true;
    }
    if (g_root.empty()) return;
    const auto core = g_root / "packages" / "core";
    // First found wins: overrides and patches before the base game, the base
    // game before DLC.
    index_folder(core / "override", true);
    index_folder(core / "patch", false);
    index_folder(core / "data", false);
    index_folder(core / "textures" / "high", false);
    index_folder(core / "textures" / "medium", false);
    index_folder(g_root / "Addins", false);
    index_folder(g_root / "modules", false);
}

std::vector<std::uint8_t> read_resource(const Resource &resource) {
    if (resource.loose) return read_file(resource.file);
    std::ifstream file(resource.file, std::ios::binary);
    std::vector<std::uint8_t> bytes(resource.size);
    file.seekg(static_cast<std::streamoff>(resource.offset));
    if (!file.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        fail("cannot read " + resource.file.string());
    return bytes;
}

// ---------------------------------------------------------------- GFF 4.0

class Gff {
public:
    struct Value {
        std::uint16_t tid{0};
        std::uint16_t flags{0};
        std::uint32_t pos{0};
        bool valid{false};
        bool is_list() const { return valid && (flags & 0x8000u) != 0u; }
        bool is_struct() const { return valid && !is_list() && (flags & 0x4000u) != 0u; }
    };

    explicit Gff(std::vector<std::uint8_t> bytes, const std::string &name) : bytes_(std::move(bytes)), name_(name) {
        if (bytes_.size() < 28u || std::memcmp(bytes_.data(), "GFF V4.0", 8) != 0) fail(name_ + ": not a GFF 4.0 file");
        if (std::memcmp(bytes_.data() + 8, "PC  ", 4) != 0) fail(name_ + ": not a PC GFF file");
        file_type_.assign(reinterpret_cast<const char *>(bytes_.data() + 12), 4);
        const std::uint32_t count = le32(bytes_.data() + 20);
        data_ = le32(bytes_.data() + 24);
        need(28u, count * 16ull);
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint8_t *s = bytes_.data() + 28u + i * 16u;
            Struct st;
            st.type.assign(reinterpret_cast<const char *>(s), 4);
            const std::uint32_t fields = le32(s + 4), offset = le32(s + 8);
            st.size = le32(s + 12);
            need(offset, fields * 12ull);
            for (std::uint32_t f = 0; f < fields; ++f) {
                const std::uint8_t *e = bytes_.data() + offset + f * 12u;
                st.fields.push_back({le32(e), le16(e + 4), le16(e + 6), le32(e + 8)});
            }
            structs_.push_back(std::move(st));
        }
        if (structs_.empty()) fail(name_ + ": no structs");
    }

    const std::string &file_type() const { return file_type_; }
    Value root() const { return {0, 0x4000, data_, true}; }

    std::string type(const Value &v) const { return v.is_struct() ? structs_.at(v.tid).type : std::string(); }

    Value get(const Value &s, std::uint32_t label) const {
        if (!s.is_struct()) return {};
        for (const Field &f : structs_.at(s.tid).fields)
            if (f.label == label) return normalize(f.tid, f.flags, s.pos + f.index);
        return {};
    }

    std::vector<Value> items(const Value &list) const {
        std::vector<Value> out;
        if (!list.is_list()) return out;
        need(list.pos, 4);
        const std::uint32_t ref = le32(at(list.pos));
        if (ref == 0xFFFFFFFFu) return out;
        std::uint32_t p = data_ + ref;
        need(p, 4);
        const std::uint32_t count = le32(at(p));
        p += 4;
        const std::uint16_t flags = static_cast<std::uint16_t>(list.flags & ~0x8000u);
        std::uint32_t step;
        if (list.tid == 0xFFFFu) step = 8;
        else if (flags & 0x2000u) step = 4;
        else if (flags & 0x4000u) step = structs_.at(list.tid).size;
        else step = basic_size(list.tid);
        need(p, static_cast<std::uint64_t>(count) * step);
        out.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) out.push_back(normalize(list.tid, flags, p + i * step));
        return out;
    }

    // A raw byte list (vertex / index data).
    std::pair<const std::uint8_t *, std::size_t> bytes(const Value &list) const {
        if (!list.is_list()) return {nullptr, 0};
        const std::uint32_t ref = le32(at(list.pos));
        if (ref == 0xFFFFFFFFu) return {nullptr, 0};
        const std::uint32_t p = data_ + ref;
        need(p, 4);
        const std::uint32_t count = le32(at(p));
        need(p + 4u, count);
        return {at(p + 4u), count};
    }

    std::int64_t integer(const Value &v, std::int64_t fallback = 0) const {
        if (!v.valid || v.is_list() || v.is_struct()) return fallback;
        switch (v.tid) {
        case 0: return *at(v.pos);
        case 1: return static_cast<std::int8_t>(*at(v.pos));
        case 2: return le16(at(v.pos));
        case 3: return static_cast<std::int16_t>(le16(at(v.pos)));
        case 4: return le32(at(v.pos));
        case 5: return static_cast<std::int32_t>(le32(at(v.pos)));
        case 6:
        case 7: return static_cast<std::int64_t>(le64(at(v.pos)));
        case 8: return static_cast<std::int64_t>(lef(at(v.pos)));
        default: return fallback;
        }
    }
    std::uint64_t u64(const Value &v) const {
        return v.valid && (v.tid == 6 || v.tid == 7) ? le64(at(v.pos)) : static_cast<std::uint64_t>(integer(v));
    }
    float number(const Value &v, float fallback = 0.0f) const {
        if (!v.valid || v.is_list() || v.is_struct()) return fallback;
        if (v.tid == 8) return lef(at(v.pos));
        if (v.tid == 9) {
            double d;
            std::memcpy(&d, at(v.pos), sizeof d);
            return static_cast<float>(d);
        }
        return static_cast<float>(integer(v));
    }
    // Vector3f / Vector4f / Quaternion / Color4f
    bool floats(const Value &v, float *out, int count) const {
        if (!v.valid || v.is_list() || v.is_struct()) return false;
        const int have = v.tid == 10 ? 3 : (v.tid == 12 || v.tid == 13 || v.tid == 15) ? 4 : 0;
        if (have < count) return false;
        for (int i = 0; i < count; ++i) out[i] = lef(at(v.pos + 4u * i));
        return true;
    }
    std::string string(const Value &v) const {
        if (!v.valid || v.tid != 14) return {};
        const std::uint32_t ref = le32(at(v.pos));
        if (ref == 0xFFFFFFFFu) return {};
        const std::uint32_t p = data_ + ref;
        need(p, 4);
        const std::uint32_t chars = le32(at(p));
        need(p + 4u, chars * 2ull);
        return utf16_name(at(p + 4u), chars);
    }

private:
    struct Field {
        std::uint32_t label;
        std::uint16_t tid;
        std::uint16_t flags;
        std::uint32_t index;
    };
    struct Struct {
        std::string type;
        std::uint32_t size{0};
        std::vector<Field> fields;
    };

    static std::uint32_t basic_size(std::uint16_t tid) {
        switch (tid) {
        case 0: case 1: return 1;
        case 2: case 3: return 2;
        case 4: case 5: case 8: case 14: return 4;
        case 6: case 7: case 9: case 17: return 8;
        case 10: return 12;
        case 12: case 13: case 15: return 16;
        case 16: return 64;
        default: return 4;
        }
    }

    const std::uint8_t *at(std::uint32_t pos) const {
        need(pos, 1);
        return bytes_.data() + pos;
    }
    void need(std::uint64_t pos, std::uint64_t size) const {
        if (pos + size > bytes_.size()) fail(name_ + ": data out of range (damaged file?)");
    }

    Value normalize(std::uint16_t tid, std::uint16_t flags, std::uint32_t pos) const {
        if (flags & 0x8000u) return {tid, flags, pos, true};
        if (tid == 0xFFFFu) {
            need(pos, 8);
            const std::uint32_t type = le32(at(pos)), ref = le32(at(pos + 4u));
            if (ref == 0xFFFFFFFFu) return {};
            const auto ft = static_cast<std::uint16_t>(type & 0xFFFFu);
            const auto ff = static_cast<std::uint16_t>(type >> 16);
            if (ff & 0x8000u) return {ft, ff, data_ + ref, true};
            return normalize(ft, static_cast<std::uint16_t>(ff & ~0x2000u), data_ + ref);
        }
        if (flags & 0x2000u) {
            need(pos, 4);
            const std::uint32_t ref = le32(at(pos));
            if (ref == 0xFFFFFFFFu) return {};
            pos = data_ + ref;
            flags = static_cast<std::uint16_t>(flags & ~0x2000u);
        }
        if ((flags & 0x4000u) && tid >= structs_.size()) fail(name_ + ": bad struct index");
        return {tid, flags, pos, true};
    }

    std::vector<std::uint8_t> bytes_;
    std::string name_;
    std::string file_type_;
    std::uint32_t data_{0};
    std::vector<Struct> structs_;
};

// GFF labels used here.
enum : std::uint32_t {
    kName = 6000, kMaterial = 6001, kMshFile = 6005, kChunkName = 6006, kTranslation = 6047, kRotation = 6048,
    kExportName = 6052, kBoneIndex = 6254, kBonesUsed = 6255, kChildren = 6999,
    kChunks = 8021, kVertexData = 8022, kIndexData = 8023, kChunkTitle = 2, kVertexSize = 8000, kVertexCount = 8001,
    kIndexCount = 8002, kPrimitive = 8003, kIndexFormat = 8004, kBaseVertex = 8005, kVertexOffset = 8006,
    kStartIndex = 8009, kDecl = 8025, kDeclStream = 8026, kDeclOffset = 8027, kDeclType = 8028, kDeclUsage = 8029,
    kDeclUsageIndex = 8030,
    kAnimNodes = 4005, kAnimName = 4006, kAnimLength = 4009, kTrackName = 4000, kTrackKeys = 4004, kKeyTime = 4035,
    kKeyValue = 4036, kKeyValueY = 4037, kKeyValueZ = 4038,
};

// ---------------------------------------------------------------- DDS

void dxt_colors(const std::uint8_t *block, std::uint8_t colors[4][4], bool dxt1) {
    const std::uint16_t c0 = le16(block), c1 = le16(block + 2);
    const auto expand = [](std::uint16_t c, std::uint8_t *out) {
        out[0] = static_cast<std::uint8_t>(((c >> 11) & 31) * 255 / 31);
        out[1] = static_cast<std::uint8_t>(((c >> 5) & 63) * 255 / 63);
        out[2] = static_cast<std::uint8_t>((c & 31) * 255 / 31);
        out[3] = 255;
    };
    expand(c0, colors[0]);
    expand(c1, colors[1]);
    if (!dxt1 || c0 > c1) {
        for (int i = 0; i < 3; ++i) {
            colors[2][i] = static_cast<std::uint8_t>((2 * colors[0][i] + colors[1][i]) / 3);
            colors[3][i] = static_cast<std::uint8_t>((colors[0][i] + 2 * colors[1][i]) / 3);
        }
        colors[2][3] = colors[3][3] = 255;
    } else {
        for (int i = 0; i < 3; ++i) colors[2][i] = static_cast<std::uint8_t>((colors[0][i] + colors[1][i]) / 2);
        colors[2][3] = 255;
        colors[3][0] = colors[3][1] = colors[3][2] = colors[3][3] = 0;
    }
}

// BC4-style 8-byte alpha block into 16 values.
void bc4_block(const std::uint8_t *block, std::uint8_t out[16]) {
    const int a0 = block[0], a1 = block[1];
    int table[8];
    table[0] = a0;
    table[1] = a1;
    if (a0 > a1) {
        for (int i = 1; i < 7; ++i) table[i + 1] = ((7 - i) * a0 + i * a1) / 7;
    } else {
        for (int i = 1; i < 5; ++i) table[i + 1] = ((5 - i) * a0 + i * a1) / 5;
        table[6] = 0;
        table[7] = 255;
    }
    std::uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= static_cast<std::uint64_t>(block[2 + i]) << (8 * i);
    for (int i = 0; i < 16; ++i) out[i] = static_cast<std::uint8_t>(table[(bits >> (3 * i)) & 7u]);
}

int mask_shift(std::uint32_t mask) {
    if (mask == 0u) return 0;
    int shift = 0;
    while ((mask & 1u) == 0u) {
        mask >>= 1;
        ++shift;
    }
    return shift;
}

std::uint8_t mask_value(std::uint32_t pixel, std::uint32_t mask) {
    if (mask == 0u) return 255;
    const std::uint32_t value = (pixel & mask) >> mask_shift(mask);
    const std::uint32_t max = mask >> mask_shift(mask);
    return static_cast<std::uint8_t>(max == 0u ? 0u : value * 255u / max);
}

// ---------------------------------------------------------------- model import

Mat4 rigid_inverse(const Mat4 &m) {
    Mat4 r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r(i, j) = m(j, i);
    for (int i = 0; i < 3; ++i) r(i, 3) = -(r(i, 0) * m(0, 3) + r(i, 1) * m(1, 3) + r(i, 2) * m(2, 3));
    return r;
}

struct PartNode {
    std::string name;
    int parent{-1};  // within the part
    Vec3 translation;
    Quat rotation;
    int bone{-1};
    std::vector<std::string> exports;
};

struct PartMesh {
    int parent{-1};  // part node
    std::string name;
    std::string material;
    std::string chunk;
    Vec3 translation;
    Quat rotation;
    std::vector<int> bones_used;
};

struct Part {
    std::string msh;
    std::vector<PartNode> nodes;
    std::vector<PartMesh> meshes;
};

void read_transform(const Gff &g, const Gff::Value &item, Vec3 &t, Quat &r) {
    const std::string type = g.type(item);
    float v[4];
    if (type == "trsl" && g.floats(g.get(item, kTranslation), v, 3)) t = {v[0], v[1], v[2]};
    if (type == "rota" && g.floats(g.get(item, kRotation), v, 4)) r = normalize(Quat{v[0], v[1], v[2], v[3]});
}

void walk_mmh(const Gff &g, const Gff::Value &parent_value, int parent, Part &part) {
    for (const Gff::Value &child : g.items(g.get(parent_value, kChildren))) {
        const std::string type = g.type(child);
        if (type == "node") {
            PartNode node;
            node.name = g.string(g.get(child, kName));
            node.parent = parent;
            node.bone = static_cast<int>(g.integer(g.get(child, kBoneIndex), -1));
            for (const Gff::Value &item : g.items(g.get(child, kChildren))) {
                read_transform(g, item, node.translation, node.rotation);
                if (g.type(item) == "xprt") {
                    const std::string name = lower(g.string(g.get(item, kExportName)));
                    if (!name.empty()) node.exports.push_back(name);
                }
            }
            part.nodes.push_back(node);
            walk_mmh(g, child, static_cast<int>(part.nodes.size()) - 1, part);
        } else if (type == "mshh") {
            PartMesh mesh;
            mesh.parent = parent;
            mesh.name = g.string(g.get(child, kName));
            mesh.material = g.string(g.get(child, kMaterial));
            mesh.chunk = g.string(g.get(child, kChunkName));
            for (const Gff::Value &item : g.items(g.get(child, kChildren))) read_transform(g, item, mesh.translation, mesh.rotation);
            for (const Gff::Value &bone : g.items(g.get(child, kBonesUsed)))
                mesh.bones_used.push_back(static_cast<int>(g.integer(bone, -1)));
            part.meshes.push_back(mesh);
        }
    }
}

std::string with_extension(std::string name, const char *extension) {
    name = lower(name);
    if (!ends_with(name, extension)) name += extension;
    return name;
}

struct Decl {
    int offset{0};
    int type{-1};
};

// One element as up to four floats (D3DDECLTYPE).
bool read_element(const std::uint8_t *p, int type, float out[4]) {
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;
    switch (type) {
    case 0: case 1: case 2: case 3:
        for (int i = 0; i <= type; ++i) out[i] = lef(p + 4 * i);
        return true;
    case 4:  // D3DCOLOR (BGRA)
        out[0] = p[2] / 255.0f;
        out[1] = p[1] / 255.0f;
        out[2] = p[0] / 255.0f;
        out[3] = p[3] / 255.0f;
        return true;
    case 5:  // UBYTE4
        for (int i = 0; i < 4; ++i) out[i] = p[i];
        return true;
    case 6: case 7:  // SHORT2 / SHORT4
        for (int i = 0; i < (type == 6 ? 2 : 4); ++i) out[i] = static_cast<std::int16_t>(le16(p + 2 * i));
        return true;
    case 8:  // UBYTE4N
        for (int i = 0; i < 4; ++i) out[i] = p[i] / 255.0f;
        return true;
    case 9: case 10:  // SHORT2N / SHORT4N
        for (int i = 0; i < (type == 9 ? 2 : 4); ++i) out[i] = static_cast<std::int16_t>(le16(p + 2 * i)) / 32767.0f;
        return true;
    case 11: case 12:  // USHORT2N / USHORT4N
        for (int i = 0; i < (type == 11 ? 2 : 4); ++i) out[i] = le16(p + 2 * i) / 65535.0f;
        return true;
    case 15: case 16:  // FLOAT16_2 / FLOAT16_4
        for (int i = 0; i < (type == 15 ? 2 : 4); ++i) out[i] = half_to_float(le16(p + 2 * i));
        return true;
    default: return false;
    }
}

class Importer {
public:
    Importer(const LoadOptions &options, Model &model) : options_(options), model_(model) {}

    void load(const std::string &mmh) {
        // Node 0 turns DAO's Z-up, front +Y into the game's Y-up, front +Z:
        // (x, y, z) -> (-x, z, y), a half turn about (0, 1, 1).
        ModelNode root;
        root.name = "dao_root";
        root.rotation = Quat{0.0f, 0.70710678f, 0.70710678f, 0.0f};
        model_.nodes.push_back(root);
        model_.roots.push_back(0);
        load_part(mmh, true);
        for (const std::string &part : options_.parts) {
            try {
                load_part(part, false);
            } catch (const std::exception &error) {
                model_.warnings.push_back(std::string("part skipped: ") + error.what());
            }
        }
        load_animations();
    }

    // Level props: every model shares one Model (and its material and
    // texture caches) but gets its own skeleton. Returns the first node
    // added; the model's nodes run from there to the end.
    int load_static(const std::string &mmh) {
        if (model_.nodes.empty()) {
            ModelNode root;
            root.name = "dao_level_root";
            model_.nodes.push_back(root);
            model_.roots.push_back(0);
        }
        node_names_.clear();
        exports_.clear();
        const int first = static_cast<int>(model_.nodes.size());
        load_part(mmh, true);
        return first;
    }

private:
    std::vector<std::uint8_t> fetch(const std::string &name) { return read(name, options_.folders); }

    int material(const std::string &mao_name) {
        const std::string key = lower(mao_name);
        if (const auto it = materials_.find(key); it != materials_.end()) return it->second;
        ModelMaterial material;
        material.name = mao_name;
        std::string diffuse, shader, packed_hair;
        try {
            const std::vector<std::uint8_t> bytes = fetch(with_extension(key, ".mao"));
            const std::string xml(bytes.begin(), bytes.end());
            const auto attribute = [&](std::size_t from, const char *name) {
                const std::string needle = std::string(name) + "=\"";
                const std::size_t at = xml.find(needle, from);
                if (at == std::string::npos) return std::string();
                const std::size_t start = at + needle.size(), end = xml.find('"', start);
                return end == std::string::npos ? std::string() : xml.substr(start, end - start);
            };
            if (const std::size_t at = xml.find("<Material "); at != std::string::npos) shader = lower(attribute(at, "Name"));
            // The diffuse map; level terrain has none, but its baked
            // low-detail map (one colour texture per tile) does the job.
            std::string low_lod, packed;
            for (std::size_t at = xml.find("<Texture "); at != std::string::npos; at = xml.find("<Texture ", at + 1)) {
                const std::string slot = attribute(at, "Name");
                if (slot == "mml_tDiffuse" && diffuse.empty()) diffuse = attribute(at, "ResName");
                if (slot == "LowLodMap" && low_lod.empty()) low_lod = attribute(at, "ResName");
                if (slot == "mml_tPackedTexture" && packed.empty()) packed = attribute(at, "ResName");
            }
            if (diffuse.empty()) diffuse = low_lod;
            if (diffuse.empty() && !packed.empty() && shader.find("hair") != std::string::npos) packed_hair = packed;
            if (shader == "terrain.mat") terrain_material(xml, attribute);
        } catch (const std::exception &error) {
            model_.warnings.push_back(std::string("material: ") + error.what());
        }
        material.blend = shader.find("hair") != std::string::npos || shader.find("alpha") != std::string::npos ||
                         shader.find("blend") != std::string::npos;
        material.double_sided = material.blend;
        if (!diffuse.empty()) material.image = image(diffuse, material.blend);
        else if (!packed_hair.empty()) material.image = hair_image(packed_hair);
        model_.materials.push_back(material);
        const int index = static_cast<int>(model_.materials.size()) - 1;
        materials_[key] = index;
        if (pending_terrain_ >= 0) material_terrain_[index] = pending_terrain_;
        pending_terrain_ = -1;
        return index;
    }

    // terrain.mat: the palette atlas, its two weight masks and the tiling of
    // each palette cell (mml_vPalette_parameters: inset u, v and tiling size
    // u, v; mml_vPalette_dimensions: cell size u, v; mml_mUVScaleValues: the
    // repeats of tiles 0..7).
    template <typename Attribute>
    void terrain_material(const std::string &xml, const Attribute &attribute) {
        std::string palette, mask_a, mask_b;
        for (std::size_t at = xml.find("<Texture "); at != std::string::npos; at = xml.find("<Texture ", at + 1)) {
            const std::string slot = attribute(at, "Name");
            if (slot == "palette") palette = attribute(at, "ResName");
            if (slot == "MaskA") mask_a = attribute(at, "ResName");
            if (slot == "MaskA2") mask_b = attribute(at, "ResName");
        }
        const auto values = [&](const char *name) {
            std::vector<float> out;
            const std::size_t at = xml.find(std::string("Name=\"") + name + "\"");
            if (at == std::string::npos) return out;
            std::istringstream in(attribute(at, "value"));
            for (float v; in >> v;) out.push_back(v);
            return out;
        };
        const std::vector<float> parameters = values("mml_vPalette_parameters"), dimensions = values("mml_vPalette_dimensions"),
                                 scales = values("mml_mUVScaleValues");
        if (palette.empty() || mask_a.empty() || mask_b.empty() || parameters.size() < 4u || dimensions.size() < 2u ||
            scales.size() < 8u)
            return;
        LevelTerrain terrain;
        terrain.palette = image(palette, false);
        terrain.mask_a = image(mask_a, true);
        terrain.mask_b = image(mask_b, true);
        if (terrain.palette < 0 || terrain.mask_a < 0 || terrain.mask_b < 0) return;
        for (int i = 0; i < 8; ++i) terrain.repeat[i] = scales[i];
        terrain.inset_u = parameters[0];
        terrain.inset_v = parameters[1];
        terrain.inner_u = parameters[2];
        terrain.inner_v = parameters[3];
        terrain.cell_u = dimensions[0];
        terrain.cell_v = dimensions[1];
        terrains_.push_back(terrain);
        pending_terrain_ = static_cast<int>(terrains_.size()) - 1;
    }

public:
    // Terrain materials found so far, and which model material uses which.
    std::vector<LevelTerrain> &terrains() { return terrains_; }
    int terrain_of(int material) const {
        const auto found = material_terrain_.find(material);
        return found != material_terrain_.end() ? found->second : -1;
    }

private:

    // A packed hair texture (g: strand shading, b: coverage) as a tinted,
    // alpha-blended picture.
    int hair_image(const std::string &name) {
        const std::string key = lower(name) + "|hair";
        if (const auto it = images_.find(key); it != images_.end()) return it->second;
        int index = -1;
        try {
            const std::vector<std::uint8_t> bytes = fetch(with_extension(name, ".dds"));
            Image picture = decode_dds(bytes.data(), bytes.size());
            for (std::size_t i = 0; i + 3 < picture.rgba.size(); i += 4) {
                const float shade = std::min(1.0f, 0.35f + 2.2f * picture.rgba[i + 1] / 255.0f);
                const std::uint8_t coverage = picture.rgba[i + 2];
                for (int c = 0; c < 3; ++c)
                    picture.rgba[i + c] = static_cast<std::uint8_t>(std::clamp(options_.hair_color[c] * shade, 0.0f, 1.0f) * 255.0f + 0.5f);
                picture.rgba[i + 3] = coverage;
            }
            model_.images.push_back(std::move(picture));
            index = static_cast<int>(model_.images.size()) - 1;
        } catch (const std::exception &error) {
            model_.warnings.push_back(std::string("texture: ") + error.what());
        }
        images_[key] = index;
        return index;
    }

    int image(const std::string &name, bool keep_alpha) {
        const std::string key = lower(name) + (keep_alpha ? "|a" : "");
        if (const auto it = images_.find(key); it != images_.end()) return it->second;
        int index = -1;
        try {
            const std::vector<std::uint8_t> bytes = fetch(with_extension(name, ".dds"));
            Image picture = decode_dds(bytes.data(), bytes.size());
            if (!keep_alpha)
                for (std::size_t i = 3; i < picture.rgba.size(); i += 4) picture.rgba[i] = 255;
            model_.images.push_back(std::move(picture));
            index = static_cast<int>(model_.images.size()) - 1;
        } catch (const std::exception &error) {
            model_.warnings.push_back(std::string("texture: ") + error.what());
        }
        images_[key] = index;
        return index;
    }

    void load_part(const std::string &name, bool main) {
        const std::string file = with_extension(name, ".mmh");
        const Gff g(fetch(file), file);
        Part part;
        part.msh = g.string(g.get(g.root(), kMshFile));
        walk_mmh(g, g.root(), -1, part);
        if (part.nodes.empty()) fail(file + ": no skeleton nodes");

        // Merge the part's nodes into the model by name.
        std::vector<int> merged(part.nodes.size(), -1);
        std::vector<Mat4> part_globals(part.nodes.size());
        for (std::size_t i = 0; i < part.nodes.size(); ++i) {
            const PartNode &node = part.nodes[i];
            const Mat4 local = compose(node.translation, node.rotation, {1.0f, 1.0f, 1.0f});
            part_globals[i] = node.parent >= 0 ? part_globals[node.parent] * local : local;
            const std::string key = lower(node.name);
            auto it = node_names_.find(key);
            if (it == node_names_.end() || (main && key.empty())) {
                ModelNode out;
                out.name = node.name;
                out.translation = node.translation;
                out.rotation = node.rotation;
                out.parent = node.parent >= 0 ? merged[node.parent] : 0;
                model_.nodes.push_back(out);
                const int index = static_cast<int>(model_.nodes.size()) - 1;
                model_.nodes[out.parent].children.push_back(index);
                it = node_names_.emplace(key, index).first;
            }
            merged[i] = it->second;
            for (const std::string &name_export : node.exports) exports_.try_emplace(name_export, merged[i]);
        }

        if (part.meshes.empty()) return;
        if (part.msh.empty()) fail(file + ": has meshes but names no .msh file");
        const std::string msh_name = with_extension(part.msh, ".msh");
        const Gff mesh_file(fetch(msh_name), msh_name);
        const Gff::Value mesh_root = mesh_file.root();
        const auto vertex_bytes = mesh_file.bytes(mesh_file.get(mesh_root, kVertexData));
        const auto index_bytes = mesh_file.bytes(mesh_file.get(mesh_root, kIndexData));
        std::map<std::string, Gff::Value> chunks;
        for (const Gff::Value &chunk : mesh_file.items(mesh_file.get(mesh_root, kChunks)))
            chunks[lower(mesh_file.string(mesh_file.get(chunk, kChunkTitle)))] = chunk;

        // Bone index (within the part) to part node.
        std::map<int, int> bone_nodes;
        for (std::size_t i = 0; i < part.nodes.size(); ++i)
            if (part.nodes[i].bone >= 0) bone_nodes.emplace(part.nodes[i].bone, static_cast<int>(i));

        for (const PartMesh &mesh : part.meshes) {
            const auto chunk_it = chunks.find(lower(mesh.chunk));
            if (chunk_it == chunks.end()) {
                model_.warnings.push_back(msh_name + ": no mesh chunk " + mesh.chunk);
                continue;
            }
            ModelPrimitive primitive;
            if (!read_chunk(mesh_file, chunk_it->second, vertex_bytes, index_bytes, primitive, msh_name)) continue;
            primitive.material = material(mesh.material);

            ModelNode node;
            node.name = mesh.name;
            node.parent = mesh.parent >= 0 ? merged[mesh.parent] : 0;
            node.translation = mesh.translation;
            node.rotation = mesh.rotation;
            if (primitive.skinned && !mesh.bones_used.empty()) {
                ModelSkin skin;
                for (const int bone : mesh.bones_used) {
                    const auto found = bone_nodes.find(bone);
                    if (found == bone_nodes.end()) {
                        skin.joints.push_back(-1);
                        skin.inverse_bind.push_back(Mat4{});
                    } else {
                        skin.joints.push_back(merged[found->second]);
                        skin.inverse_bind.push_back(rigid_inverse(part_globals[found->second]));
                    }
                }
                model_.skins.push_back(std::move(skin));
                node.skin = static_cast<int>(model_.skins.size()) - 1;
            } else {
                primitive.skinned = false;
            }
            model_.meshes.push_back({std::move(primitive)});
            node.mesh = static_cast<int>(model_.meshes.size()) - 1;
            model_.nodes.push_back(node);
            const int index = static_cast<int>(model_.nodes.size()) - 1;
            model_.nodes[node.parent].children.push_back(index);
        }
    }

    bool read_chunk(const Gff &g, const Gff::Value &chunk, std::pair<const std::uint8_t *, std::size_t> vertex_bytes,
                    std::pair<const std::uint8_t *, std::size_t> index_bytes, ModelPrimitive &out,
                    const std::string &file) {
        const auto field = [&](std::uint32_t label) { return g.integer(g.get(chunk, label)); };
        const std::int64_t stride = field(kVertexSize), vertex_count = field(kVertexCount);
        const std::int64_t index_count = field(kIndexCount), vertex_offset = field(kVertexOffset);
        const std::int64_t start_index = field(kStartIndex), base_vertex = field(kBaseVertex);
        const bool wide = field(kIndexFormat) != 0;
        if (field(kPrimitive) != 0) {
            model_.warnings.push_back(file + ": only triangle lists are supported");
            return false;
        }
        if (stride <= 0 || vertex_count <= 0 || vertex_offset < 0 ||
            static_cast<std::uint64_t>(vertex_offset + stride * vertex_count) > vertex_bytes.second) {
            model_.warnings.push_back(file + ": vertex data out of range");
            return false;
        }
        const int index_size = wide ? 4 : 2;
        if (start_index < 0 || static_cast<std::uint64_t>((start_index + index_count) * index_size) > index_bytes.second) {
            model_.warnings.push_back(file + ": index data out of range");
            return false;
        }
        Decl position, normal, uv, weights, joints;
        for (const Gff::Value &d : g.items(g.get(chunk, kDecl))) {
            if (g.integer(g.get(d, kDeclStream)) < 0) break;
            const Decl decl{static_cast<int>(g.integer(g.get(d, kDeclOffset))), static_cast<int>(g.integer(g.get(d, kDeclType)))};
            const std::int64_t usage = g.integer(g.get(d, kDeclUsage)), usage_index = g.integer(g.get(d, kDeclUsageIndex));
            if (usage_index != 0) continue;
            if (usage == 0) position = decl;
            else if (usage == 1) weights = decl;
            else if (usage == 2) joints = decl;
            else if (usage == 3) normal = decl;
            else if (usage == 5) uv = decl;
        }
        if (position.type < 0) {
            model_.warnings.push_back(file + ": mesh has no positions");
            return false;
        }
        out.skinned = weights.type >= 0 && joints.type >= 0;
        out.vertices.resize(static_cast<std::size_t>(vertex_count));
        float e[4];
        for (std::int64_t i = 0; i < vertex_count; ++i) {
            const std::uint8_t *v = vertex_bytes.first + vertex_offset + i * stride;
            ModelVertex &mv = out.vertices[static_cast<std::size_t>(i)];
            const auto get = [&](const Decl &decl) {
                return decl.type >= 0 && decl.offset >= 0 && decl.offset < stride && read_element(v + decl.offset, decl.type, e);
            };
            if (get(position)) mv.position = {e[0], e[1], e[2]};
            if (get(normal)) {
                const float length = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
                if (length > 0.0f) mv.normal = {e[0] / length, e[1] / length, e[2] / length};
            }
            if (get(uv)) {
                mv.u = e[0];
                mv.v = e[1];
            }
            if (out.skinned) {
                if (get(weights))
                    for (int k = 0; k < 4; ++k) mv.weights[k] = std::max(0.0f, e[k]);
                if (get(joints))
                    for (int k = 0; k < 4; ++k) mv.joints[k] = static_cast<std::uint16_t>(std::max(0.0f, e[k]));
            }
        }
        out.indices.reserve(static_cast<std::size_t>(index_count));
        for (std::int64_t i = 0; i < index_count; ++i) {
            const std::uint8_t *p = index_bytes.first + (start_index + i) * index_size;
            const std::int64_t index = (wide ? static_cast<std::int64_t>(le32(p)) : le16(p)) + base_vertex;
            if (index < 0 || index >= vertex_count) {
                model_.warnings.push_back(file + ": index out of range");
                return false;
            }
            out.indices.push_back(static_cast<std::uint32_t>(index));
        }
        out.indices.resize(out.indices.size() / 3u * 3u);
        return true;
    }

    void load_animations() {
        std::vector<std::string> names;
        for (std::string pattern : options_.animations) {
            pattern = lower(pattern);
            if (pattern.find_first_of("*?") == std::string::npos) {
                names.push_back(with_extension(pattern, ".ani"));
                continue;
            }
            if (!ends_with(pattern, ".ani") && !ends_with(pattern, "*")) pattern += ".ani";
            for (const std::string &name : find(pattern, 100000))
                if (ends_with(name, ".ani")) names.push_back(name);
            for (const auto &folder : options_.folders) {
                std::error_code ec;
                for (const auto &entry : std::filesystem::directory_iterator(folder, ec)) {
                    const std::string file = lower(entry.path().filename().string());
                    if (ends_with(file, ".ani") && glob_match(pattern.c_str(), file.c_str())) names.push_back(file);
                }
            }
        }
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        for (const std::string &name : names) {
            try {
                load_animation(name);
            } catch (const std::exception &error) {
                model_.warnings.push_back(std::string("animation skipped: ") + error.what());
            }
        }
    }

    void load_animation(const std::string &file) {
        const Gff g(fetch(file), file);
        const Gff::Value root = g.root();
        ModelAnimation animation;
        animation.name = file.substr(0, file.size() - 4);
        animation.duration = g.number(g.get(root, kAnimLength));
        if (!(animation.duration > 0.0f)) animation.duration = 0.0f;
        for (const Gff::Value &track : g.items(g.get(root, kAnimNodes))) {
            const std::string name = lower(g.string(g.get(track, kTrackName)));
            const auto target = exports_.find(name);
            if (target == exports_.end()) continue;
            Gff::Value keys = g.get(track, kTrackKeys);
            if (keys.is_struct()) keys = g.get(keys, kTrackKeys);  // through the `list` wrapper
            AnimationChannel channel;
            channel.node = target->second;
            const bool rotation = ends_with(name, "_rotation");
            const bool translation = ends_with(name, "_translation");
            if (!rotation && !translation) continue;
            channel.path = rotation ? AnimationChannel::Path::rotation : AnimationChannel::Path::translation;
            const ModelNode &bind = model_.nodes[channel.node];
            for (const Gff::Value &key : g.items(keys)) {
                const std::string type = g.type(key);
                const float time = static_cast<float>(g.integer(g.get(key, kKeyTime))) / 65535.0f * animation.duration;
                if (rotation && type == "quat") {
                    const Gff::Value value = g.get(key, kKeyValue);
                    float full[4];
                    Quat q;
                    if (g.floats(value, full, 4)) q = normalize(Quat{full[0], full[1], full[2], full[3]});
                    else if (value.valid && (value.tid == 4 || value.tid == 5)) q = decode_quat32(static_cast<std::uint32_t>(g.integer(value)));
                    else if (value.valid && (value.tid == 6 || value.tid == 7)) q = decode_quat(g.u64(value));
                    else continue;
                    channel.values.insert(channel.values.end(), {q.x, q.y, q.z, q.w});
                } else if (translation && type == "vec3") {
                    // Translation keys are offsets from the bind position.
                    channel.values.push_back(bind.translation.x + g.number(g.get(key, kKeyValue)));
                    channel.values.push_back(bind.translation.y + g.number(g.get(key, kKeyValueY)));
                    channel.values.push_back(bind.translation.z + g.number(g.get(key, kKeyValueZ)));
                } else {
                    continue;
                }
                channel.times.push_back(time);
            }
            if (channel.times.empty()) continue;
            // Keys must be in time order for sampling.
            for (std::size_t i = 1; i < channel.times.size(); ++i)
                if (channel.times[i] < channel.times[i - 1]) channel.times[i] = channel.times[i - 1];
            animation.channels.push_back(std::move(channel));
        }
        model_.animations.push_back(std::move(animation));
    }

    // 64-bit "smallest three": 21+21+20 bits of the three kept components
    // (offset binary, range +-1/sqrt2), then 2 bits saying which is dropped.
    static Quat decode_quat(std::uint64_t v) {
        constexpr float kRange = 0.70710678f;
        float c[3] = {
            static_cast<float>((v >> 43) & 0x1FFFFFu) / 2097151.0f,
            static_cast<float>((v >> 22) & 0x1FFFFFu) / 2097151.0f,
            static_cast<float>((v >> 2) & 0xFFFFFu) / 1048575.0f,
        };
        for (float &x : c) x = (x * 2.0f - 1.0f) * kRange;
        const float dropped = std::sqrt(std::max(0.0f, 1.0f - c[0] * c[0] - c[1] * c[1] - c[2] * c[2]));
        float q[4];
        const int missing = static_cast<int>(v & 3u);
        for (int i = 0, k = 0; i < 4; ++i) q[i] = i == missing ? dropped : c[k++];
        return normalize(Quat{q[0], q[1], q[2], q[3]});
    }

    // 32-bit form of the same: 10+10+10 bits, then the 2-bit index.
    static Quat decode_quat32(std::uint32_t v) {
        constexpr float kRange = 0.70710678f;
        float c[3] = {
            static_cast<float>((v >> 22) & 0x3FFu) / 1023.0f,
            static_cast<float>((v >> 12) & 0x3FFu) / 1023.0f,
            static_cast<float>((v >> 2) & 0x3FFu) / 1023.0f,
        };
        for (float &x : c) x = (x * 2.0f - 1.0f) * kRange;
        const float dropped = std::sqrt(std::max(0.0f, 1.0f - c[0] * c[0] - c[1] * c[1] - c[2] * c[2]));
        float q[4];
        const int missing = static_cast<int>(v & 3u);
        for (int i = 0, k = 0; i < 4; ++i) q[i] = i == missing ? dropped : c[k++];
        return normalize(Quat{q[0], q[1], q[2], q[3]});
    }

    const LoadOptions &options_;
    Model &model_;
    std::map<std::string, int> node_names_;
    std::map<std::string, int> exports_;
    std::map<std::string, int> materials_;
    std::map<std::string, int> images_;
    std::vector<LevelTerrain> terrains_;
    std::map<int, int> material_terrain_;
    int pending_terrain_{-1};
};

// ---------------------------------------------------------------- levels

Mat4 rotation_matrix(const Quat &q) { return compose({}, q, {1.0f, 1.0f, 1.0f}); }

Quat quat_multiply(const Quat &a, const Quat &b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

// Model space -> level space pieces, merged by texture.
struct PieceKey {
    int image;
    bool blend;
    int terrain;
    bool operator<(const PieceKey &o) const {
        if (image != o.image) return image < o.image;
        if (blend != o.blend) return blend < o.blend;
        return terrain < o.terrain;
    }
};

// Nodes [first_node, end_node) are one model.
template <typename TerrainOf>
void add_model_instance(const Model &model, int first_node, int end_node, const Mat4 &place,
                        std::map<PieceKey, LevelPiece> &pieces, const TerrainOf &terrain_of) {
    std::vector<Mat4> globals(model.nodes.size());
    const auto end = static_cast<std::size_t>(end_node);
    for (std::size_t n = static_cast<std::size_t>(first_node); n < end; ++n) {
        const ModelNode &node = model.nodes[n];
        const Mat4 local = compose(node.translation, node.rotation, node.scale);
        globals[n] = node.parent >= first_node ? globals[node.parent] * local : local;
    }
    for (std::size_t n = static_cast<std::size_t>(first_node); n < end; ++n) {
        const ModelNode &node = model.nodes[n];
        if (node.mesh < 0) continue;
        // Skinned meshes are stored in model space (the bind pose).
        const Mat4 to_level = node.skin >= 0 ? place : place * globals[n];
        for (const ModelPrimitive &primitive : model.meshes[node.mesh]) {
            const ModelMaterial *material = primitive.material >= 0 ? &model.materials[primitive.material] : nullptr;
            const PieceKey key{material != nullptr ? material->image : -1, material != nullptr && material->blend,
                               terrain_of(primitive.material)};
            LevelPiece &piece = pieces[key];
            piece.image = key.image;
            piece.blend = key.blend;
            piece.terrain = key.terrain;
            const auto base = static_cast<std::uint32_t>(piece.vertices.size());
            for (ModelVertex v : primitive.vertices) {
                v.position = transform_point(to_level, v.position);
                v.normal = transform_vector(to_level, v.normal);
                piece.vertices.push_back(v);
            }
            for (const std::uint32_t index : primitive.indices) piece.indices.push_back(base + index);
        }
    }
}

// PhysX NXUSTREAM2 XML ("<level>.opf"): static collision as triangles.
class OpfReader {
public:
    explicit OpfReader(std::string xml) : xml_(std::move(xml)) {}

    void read(std::vector<Vec3> &triangles, std::vector<std::string> &warnings) {
        std::map<std::string, std::pair<std::vector<float>, std::vector<std::uint32_t>>> meshes;
        for (std::size_t at = xml_.find("<NxTriangleMeshDesc "); at != std::string::npos;
             at = xml_.find("<NxTriangleMeshDesc ", at + 1)) {
            const std::size_t end = xml_.find("</NxTriangleMeshDesc>", at);
            if (end == std::string::npos) break;
            const std::string id = attribute(at, end, "id");
            auto &mesh = meshes[id];
            mesh.first = numbers(element(at, end, "points"));
            for (const float f : numbers(element(at, end, "triangles"))) mesh.second.push_back(static_cast<std::uint32_t>(f));
        }
        std::size_t skipped = 0;
        for (std::size_t at = xml_.find("<NxActorDesc "); at != std::string::npos; at = xml_.find("<NxActorDesc ", at + 1)) {
            const std::size_t end = xml_.find("</NxActorDesc>", at);
            if (end == std::string::npos) break;
            if (flag(at, end, "NX_AF_DISABLE_COLLISION")) continue;
            const Mat4 actor = pose(element(at, end, "globalPose"));
            for (std::size_t s = xml_.find("<Nx", at + 1); s != std::string::npos && s < end; s = xml_.find("<Nx", s + 1)) {
                std::string kind;
                for (const char *k : {"NxTriangleMeshShapeDesc", "NxBoxShapeDesc", "NxCapsuleShapeDesc", "NxSphereShapeDesc",
                                      "NxConvexShapeDesc", "NxPlaneShapeDesc"})
                    if (xml_.compare(s + 1, std::strlen(k), k) == 0 && !std::isalnum(static_cast<unsigned char>(xml_[s + 1 + std::strlen(k)])))
                        kind = k;
                if (kind.empty()) continue;
                const std::size_t shape_end = xml_.find("</" + kind + ">", s);
                if (shape_end == std::string::npos || shape_end > end) break;
                const std::size_t tag_end = xml_.find('>', s);
                const bool off = flag(s, shape_end, "NX_SF_DISABLE_COLLISION") || flag(s, shape_end, "NX_TRIGGER_ON_ENTER") ||
                                 flag(s, shape_end, "NX_TRIGGER_ON_STAY");
                const Mat4 world = actor * pose(element(s, shape_end, "localPose"));
                if (off) {
                    s = shape_end;
                    continue;
                }
                if (kind == "NxTriangleMeshShapeDesc") {
                    const auto it = meshes.find(attribute(s, tag_end, "meshData"));
                    if (it != meshes.end()) {
                        const auto &[points, tris] = it->second;
                        for (std::size_t t = 0; t + 2 < tris.size(); t += 3)
                            for (int k = 0; k < 3; ++k) {
                                const std::size_t i = tris[t + k] * 3u;
                                if (i + 2 >= points.size()) break;
                                triangles.push_back(transform_point(world, {points[i], points[i + 1], points[i + 2]}));
                            }
                    }
                } else if (kind == "NxBoxShapeDesc") {
                    const std::vector<float> d = numbers(attribute(s, tag_end, "dimensions"));
                    if (d.size() == 3) add_box(world, d[0], d[1], d[2], triangles);
                } else if (kind == "NxCapsuleShapeDesc") {
                    const float radius = std::strtof(attribute(s, tag_end, "radius").c_str(), nullptr);
                    const float height = std::strtof(attribute(s, tag_end, "height").c_str(), nullptr);
                    add_capsule(world, radius, height, triangles);
                } else if (kind == "NxSphereShapeDesc") {
                    const float radius = std::strtof(attribute(s, tag_end, "radius").c_str(), nullptr);
                    add_capsule(world, radius, 0.0f, triangles);
                } else {
                    ++skipped;
                }
                s = shape_end;
            }
        }
        if (skipped != 0u) warnings.push_back("collision: " + std::to_string(skipped) + " convex/plane shapes skipped");
    }

private:
    std::string attribute(std::size_t from, std::size_t to, const char *name) const {
        const std::string needle = std::string(" ") + name + "=\"";
        const std::size_t at = xml_.find(needle, from);
        if (at == std::string::npos || at > to) return {};
        const std::size_t start = at + needle.size(), end = xml_.find('"', start);
        return end == std::string::npos ? std::string() : xml_.substr(start, end - start);
    }
    std::string element(std::size_t from, std::size_t to, const char *name) const {
        const std::string open = std::string("<") + name + ">", close = std::string("</") + name + ">";
        const std::size_t at = xml_.find(open, from);
        if (at == std::string::npos || at > to) return {};
        const std::size_t end = xml_.find(close, at);
        return end == std::string::npos ? std::string() : xml_.substr(at + open.size(), end - at - open.size());
    }
    bool flag(std::size_t from, std::size_t to, const char *name) const { return element(from, to, name) == "true"; }
    static std::vector<float> numbers(const std::string &text) {
        std::vector<float> out;
        const char *p = text.c_str();
        char *next = nullptr;
        for (;;) {
            const float value = std::strtof(p, &next);
            if (next == p) break;
            out.push_back(value);
            p = next;
        }
        return out;
    }
    // "r00 r01 r02  r10 r11 r12  r20 r21 r22  tx ty tz" (rows).
    static Mat4 pose(const std::string &text) {
        const std::vector<float> v = numbers(text);
        Mat4 m;
        if (v.size() < 12) return m;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) m(r, c) = v[static_cast<std::size_t>(r * 3 + c)];
        m(0, 3) = v[9];
        m(1, 3) = v[10];
        m(2, 3) = v[11];
        return m;
    }
    static void add_box(const Mat4 &m, float x, float y, float z, std::vector<Vec3> &out) {
        const Vec3 c[8] = {{-x, -y, -z}, {x, -y, -z}, {x, y, -z}, {-x, y, -z}, {-x, -y, z}, {x, -y, z}, {x, y, z}, {-x, y, z}};
        static const int faces[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {2, 3, 7, 6}, {1, 2, 6, 5}, {0, 4, 7, 3}};
        for (const auto &f : faces) {
            const int tri[6] = {f[0], f[1], f[2], f[0], f[2], f[3]};
            for (const int i : tri) out.push_back(transform_point(m, c[i]));
        }
    }
    // Along local Y; an octagonal prism with pointed caps is close enough.
    static void add_capsule(const Mat4 &m, float radius, float height, std::vector<Vec3> &out) {
        constexpr int kSides = 8;
        const float half = height * 0.5f;
        const Vec3 top{0.0f, half + radius, 0.0f}, bottom{0.0f, -half - radius, 0.0f};
        for (int i = 0; i < kSides; ++i) {
            const float a0 = 6.2831853f * i / kSides, a1 = 6.2831853f * (i + 1) / kSides;
            const Vec3 p0{std::cos(a0) * radius, half, std::sin(a0) * radius}, p1{std::cos(a1) * radius, half, std::sin(a1) * radius};
            const Vec3 q0{p0.x, -half, p0.z}, q1{p1.x, -half, p1.z};
            for (const Vec3 &v : {p0, p1, q1, p0, q1, q0, top, p1, p0, bottom, q0, q1}) out.push_back(transform_point(m, v));
        }
    }

    std::string xml_;
};

std::vector<std::filesystem::path> level_folders(const std::filesystem::path &root, const std::string &name) {
    std::vector<std::filesystem::path> out;
    std::error_code ec;
    const auto try_env = [&](const std::filesystem::path &env) {
        if (std::filesystem::is_directory(env / name, ec) || std::filesystem::is_regular_file(env / (name + ".opf"), ec))
            out.push_back(env);
    };
    try_env(root / "packages" / "core" / "env");
    for (const auto &addin : std::filesystem::directory_iterator(root / "Addins", ec)) {
        try_env(addin.path() / "core" / "env");
        try_env(addin.path() / "module" / "env");
    }
    return out;
}

} // namespace

std::filesystem::path root() {
    std::lock_guard lock(g_mutex);
    if (!g_root_set) {
        g_root = find_root();
        g_root_set = true;
    }
    return g_root;
}

void set_root(const std::filesystem::path &path) {
    std::lock_guard lock(g_mutex);
    g_root = path;
    g_root_set = true;
    g_indexed = false;
}

std::size_t resource_count() {
    std::lock_guard lock(g_mutex);
    ensure_index();
    return g_index.size();
}

std::vector<std::string> find(const std::string &pattern, std::size_t limit) {
    std::lock_guard lock(g_mutex);
    ensure_index();
    const std::string p = lower(pattern);
    std::vector<std::string> out;
    for (const auto &[name, resource] : g_index)
        if (glob_match(p.c_str(), name.c_str())) out.push_back(name);
    std::sort(out.begin(), out.end());
    if (out.size() > limit) out.resize(limit);
    return out;
}

std::vector<std::uint8_t> read(const std::string &name, const std::vector<std::filesystem::path> &folders) {
    const std::filesystem::path as_path(name);
    std::error_code ec;
    if (as_path.is_absolute() && std::filesystem::is_regular_file(as_path, ec)) return read_file(as_path);
    const std::string file = as_path.filename().string();
    for (const auto &folder : folders) {
        if (std::filesystem::is_regular_file(folder / name, ec)) return read_file(folder / name);
        if (std::filesystem::is_regular_file(folder / file, ec)) return read_file(folder / file);
    }
    Resource resource;
    {
        std::lock_guard lock(g_mutex);
        ensure_index();
        const auto it = g_index.find(lower(file));
        if (it == g_index.end()) {
            if (g_root.empty())
                fail(file + " not found (Dragon Age: Origins install not found: set PSPRECOMP_DAO_DIR or dao.root())");
            fail(file + " not found in the Dragon Age: Origins files");
        }
        resource = it->second;
    }
    return read_resource(resource);
}

Image decode_dds(const std::uint8_t *data, std::size_t size) {
    if (size < 128u || std::memcmp(data, "DDS ", 4) != 0) fail("not a DDS file");
    const std::uint32_t height = le32(data + 12), width = le32(data + 16);
    std::uint32_t pf_flags = le32(data + 80);
    const std::uint32_t bit_count = le32(data + 88);
    const std::uint32_t masks[4] = {le32(data + 92), le32(data + 96), le32(data + 100), le32(data + 104)};
    std::string fourcc(reinterpret_cast<const char *>(data + 84), 4);
    if (width == 0u || height == 0u || width > 16384u || height > 16384u) fail("bad DDS size");
    std::size_t offset = 128u;
    if ((pf_flags & 4u) && fourcc == "DX10") {
        if (size < 148u) fail("truncated DDS");
        const std::uint32_t dxgi = le32(data + 128);
        offset = 148u;
        if (dxgi == 71u || dxgi == 72u) fourcc = "DXT1";
        else if (dxgi == 74u || dxgi == 75u) fourcc = "DXT3";
        else if (dxgi == 77u || dxgi == 78u) fourcc = "DXT5";
        else if (dxgi == 80u) fourcc = "ATI1";
        else if (dxgi == 83u) fourcc = "ATI2";
        else if (dxgi == 28u || dxgi == 29u) {
            fourcc.clear();
            pf_flags = 0x41u;
        } else fail("DDS DXGI format " + std::to_string(dxgi) + " is not supported");
    }
    Image image;
    image.width = static_cast<int>(width);
    image.height = static_cast<int>(height);
    image.rgba.assign(static_cast<std::size_t>(width) * height * 4u, 255);
    const std::uint8_t *pixels = data + offset;
    const std::size_t available = size - offset;
    const auto put = [&](std::uint32_t x, std::uint32_t y, const std::uint8_t *rgba) {
        if (x >= width || y >= height) return;
        std::memcpy(&image.rgba[(static_cast<std::size_t>(y) * width + x) * 4u], rgba, 4);
    };
    if (pf_flags & 4u) {
        const bool dxt1 = fourcc == "DXT1", dxt3 = fourcc == "DXT3", dxt5 = fourcc == "DXT5" || fourcc == "DXT4";
        const bool bc4 = fourcc == "ATI1" || fourcc == "BC4U", bc5 = fourcc == "ATI2" || fourcc == "BC5U";
        if (!dxt1 && !dxt3 && !dxt5 && !bc4 && !bc5) fail("DDS format " + fourcc + " is not supported");
        const std::size_t block = dxt1 || bc4 ? 8u : 16u;
        const std::uint32_t bw = (width + 3u) / 4u, bh = (height + 3u) / 4u;
        if (available < static_cast<std::size_t>(bw) * bh * block) fail("truncated DDS");
        for (std::uint32_t by = 0; by < bh; ++by)
            for (std::uint32_t bx = 0; bx < bw; ++bx) {
                const std::uint8_t *b = pixels + (static_cast<std::size_t>(by) * bw + bx) * block;
                std::uint8_t out[16][4];
                if (bc4 || bc5) {
                    std::uint8_t r[16], g[16];
                    bc4_block(b, r);
                    if (bc5) bc4_block(b + 8, g);
                    for (int i = 0; i < 16; ++i) {
                        out[i][0] = r[i];
                        out[i][1] = bc5 ? g[i] : r[i];
                        out[i][2] = bc5 ? 255 : r[i];
                        out[i][3] = 255;
                    }
                } else {
                    const std::uint8_t *colour = dxt1 ? b : b + 8;
                    std::uint8_t colors[4][4];
                    dxt_colors(colour, colors, dxt1);
                    const std::uint32_t bits = le32(colour + 4);
                    for (int i = 0; i < 16; ++i) std::memcpy(out[i], colors[(bits >> (2 * i)) & 3u], 4);
                    if (dxt3)
                        for (int i = 0; i < 16; ++i) out[i][3] = static_cast<std::uint8_t>(((b[i / 2] >> (4 * (i & 1))) & 15) * 17);
                    if (dxt5) {
                        std::uint8_t alpha[16];
                        bc4_block(b, alpha);
                        for (int i = 0; i < 16; ++i) out[i][3] = alpha[i];
                    }
                }
                for (int i = 0; i < 16; ++i) put(bx * 4u + (i & 3), by * 4u + (i >> 2), out[i]);
            }
        return image;
    }
    if (bit_count != 8u && bit_count != 16u && bit_count != 24u && bit_count != 32u) fail("DDS bit depth not supported");
    const std::uint32_t bytes_per_pixel = bit_count / 8u;
    if (available < static_cast<std::size_t>(width) * height * bytes_per_pixel) fail("truncated DDS");
    const bool luminance = (pf_flags & 0x20000u) != 0u, alpha_only = (pf_flags & 0x2u) != 0u && (pf_flags & 0x40u) == 0u && !luminance;
    std::uint32_t r_mask = masks[0], g_mask = masks[1], b_mask = masks[2], a_mask = (pf_flags & 1u) ? masks[3] : 0u;
    if (r_mask == 0u && g_mask == 0u && b_mask == 0u && !luminance && !alpha_only) {
        if (bit_count == 32u) r_mask = 0xFF0000u, g_mask = 0xFF00u, b_mask = 0xFFu, a_mask = 0xFF000000u;
        else if (bit_count == 24u) r_mask = 0xFF0000u, g_mask = 0xFF00u, b_mask = 0xFFu;
        else fail("DDS pixel layout not supported");
    }
    for (std::uint32_t y = 0; y < height; ++y)
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint8_t *p = pixels + (static_cast<std::size_t>(y) * width + x) * bytes_per_pixel;
            std::uint32_t pixel = 0;
            for (std::uint32_t i = 0; i < bytes_per_pixel; ++i) pixel |= static_cast<std::uint32_t>(p[i]) << (8u * i);
            std::uint8_t rgba[4];
            if (alpha_only) {
                rgba[0] = rgba[1] = rgba[2] = 255;
                rgba[3] = mask_value(pixel, masks[3] != 0u ? masks[3] : 0xFFu);
            } else if (luminance) {
                rgba[0] = rgba[1] = rgba[2] = mask_value(pixel, r_mask != 0u ? r_mask : 0xFFu);
                rgba[3] = a_mask != 0u ? mask_value(pixel, a_mask) : 255;
            } else {
                rgba[0] = mask_value(pixel, r_mask);
                rgba[1] = mask_value(pixel, g_mask);
                rgba[2] = mask_value(pixel, b_mask);
                rgba[3] = a_mask != 0u ? mask_value(pixel, a_mask) : 255;
            }
            put(x, y, rgba);
        }
    return image;
}

void mount(const std::filesystem::path &path) {
    std::lock_guard lock(g_mutex);
    ensure_index();
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) index_folder(path, false);
    else index_erf(path);
}

Level load_level(const std::string &name_in, const LevelOptions &options) {
    const std::string name = lower(name_in);
    const std::filesystem::path install = root();
    if (install.empty()) fail("Dragon Age: Origins install not found (set PSPRECOMP_DAO_DIR or dao.root())");
    const std::vector<std::filesystem::path> envs = level_folders(install, name);
    if (envs.empty()) fail("no level folder named " + name);
    for (const auto &env : envs) mount(env / name);

    Level level;
    level.name = name;
    try {
        // Area settings: field labels from the toolset (AREA 3025 sky, 3150
        // light direction, 3149 / 3152 ambient and sky light, ATMO 22500,
        // CLDS 22600).
        const Gff g(read(name + ".arl", envs), name + ".arl");  // loose beside the level folder
        const Gff::Value area = g.root();
        Atmosphere &a = level.atmosphere;
        float v[4];
        a.skybox = lower(g.string(g.get(area, 3025)));
        if (g.floats(g.get(area, 3150), v, 3)) {
            const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (length > 0.0f) a.to_sun = {-v[0] / length, -v[1] / length, -v[2] / length};
        }
        if (g.floats(g.get(area, 3149), v, 3)) a.ambient = {v[0], v[1], v[2]};
        if (g.floats(g.get(area, 3152), v, 3)) a.sky_light = {v[0], v[1], v[2]};
        const Gff::Value atmosphere = g.get(area, 22500);
        if (g.floats(g.get(atmosphere, 22519), v, 3)) a.sun_color = {v[0], v[1], v[2]};
        const Gff::Value clouds = g.get(area, 22600);
        a.cloud_cover = g.number(g.get(clouds, 22620), a.cloud_cover);
        a.cloud_sharpness = g.number(g.get(clouds, 22621), a.cloud_sharpness);
        a.wind_degrees = g.number(g.get(clouds, 22622), a.wind_degrees);
        if (g.floats(g.get(clouds, 22625), v, 3)) a.cloud_shade = {v[0], v[1], v[2]};
        a.found = true;
    } catch (const std::exception &error) {
        level.warnings.push_back(std::string("no area settings: ") + error.what());
    }
    Model model;
    LoadOptions load_options;
    Importer importer(load_options, model);
    std::map<std::string, std::pair<int, int>> loaded;  // model -> node range (first -1 = failed)
    std::map<PieceKey, LevelPiece> pieces;

    std::vector<std::string> rooms;
    for (const std::string &room : find(name + "*.rml", 100000))
        if (!ends_with(room, "_1.rml")) rooms.push_back(room);
    if (rooms.empty()) fail(name + ": no room layouts (.rml)");
    for (const std::string &room_name : rooms) {
        const Gff g(read(room_name), room_name);
        const Gff::Value room = g.root();
        float v[4];
        Vec3 room_position;
        Quat room_rotation;
        if (g.floats(g.get(room, 4), v, 3)) room_position = {v[0], v[1], v[2]};
        if (g.floats(g.get(room, 5), v, 4)) room_rotation = normalize(Quat{v[0], v[1], v[2], v[3]});
        const Mat4 room_matrix = compose(room_position, room_rotation, {1.0f, 1.0f, 1.0f});
        for (const Gff::Value &instance : g.items(g.get(room, 3050))) {
            std::string model_name = lower(g.string(g.get(instance, 3062)));
            if (model_name.empty() || model_name.rfind("fx", 0) == 0) continue;
            if (!options.water && model_name.find("_water_") != std::string::npos) continue;
            if (!options.vistas && model_name.rfind("vst_", 0) == 0) continue;
            Vec3 position;
            Quat rotation;
            if (g.floats(g.get(instance, 4), v, 3)) position = {v[0], v[1], v[2]};
            if (g.floats(g.get(instance, 5), v, 4)) rotation = normalize(Quat{v[0], v[1], v[2], v[3]});
            auto it = loaded.find(model_name);
            if (it == loaded.end()) {
                int first = -1;
                try {
                    try {
                        first = importer.load_static(model_name);
                    } catch (const std::exception &) {
                        // Some layouts name a model without its detail
                        // suffix ("tve_bridge_05.mmh" is tve_bridge_05_0.mmh).
                        const std::string stem = model_name.substr(0, model_name.rfind('.'));
                        if (ends_with(stem, "_0")) throw;
                        first = importer.load_static(stem + "_0.mmh");
                    }
                } catch (const std::exception &error) {
                    level.warnings.push_back(std::string("model skipped: ") + error.what());
                }
                it = loaded.emplace(model_name, std::make_pair(first, static_cast<int>(model.nodes.size()))).first;
            }
            if (it->second.first < 0) continue;
            const Mat4 place = room_matrix * compose(position, rotation, {1.0f, 1.0f, 1.0f});
            add_model_instance(model, it->second.first, it->second.second, place, pieces,
                               [&](int material) { return importer.terrain_of(material); });
            ++level.instances;
        }
    }
    for (auto &[key, piece] : pieces) {
        for (const ModelVertex &vertex : piece.vertices) {
            const Vec3 &p = vertex.position;
            level.min = {std::min(level.min.x, p.x), std::min(level.min.y, p.y), std::min(level.min.z, p.z)};
            level.max = {std::max(level.max.x, p.x), std::max(level.max.y, p.y), std::max(level.max.z, p.z)};
        }
        if (!piece.indices.empty()) level.pieces.push_back(std::move(piece));
    }
    level.images = std::move(model.images);
    level.terrains = std::move(importer.terrains());
    for (std::string &warning : model.warnings) level.warnings.push_back(std::move(warning));

    if (options.collision) {
        for (const auto &env : envs) {
            const std::filesystem::path opf = env / (name + ".opf");
            std::error_code ec;
            if (!std::filesystem::is_regular_file(opf, ec)) continue;
            const std::vector<std::uint8_t> bytes = read_file(opf);
            std::string xml(bytes.begin(), bytes.end());  // after two size words
            OpfReader(std::move(xml)).read(level.collision, level.warnings);
            break;
        }
        if (level.collision.empty()) level.warnings.push_back("no collision (.opf) found");
    }
    return level;
}

Model load_model(const std::string &mmh, const LoadOptions &options) {
    Model model;
    Importer(options, model).load(mmh);
    return model;
}

} // namespace vcs::mod::dao
