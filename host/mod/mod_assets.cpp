// Loaders for mod content: PNG/TGA/BMP images, WAV sound, glTF 2.0 and OBJ
// models. See mod_assets.hpp.

#include "mod_assets.hpp"
#include "mod_dao.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>

namespace vcs::mod {
namespace {

[[noreturn]] void fail(const std::string &message) { throw std::runtime_error(message); }

std::vector<std::uint8_t> read_file(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) fail("cannot open " + path.string());
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string lower_extension(const std::filesystem::path &path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension;
}

std::uint32_t be32(const std::uint8_t *p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}
std::uint32_t le32(const std::uint8_t *p) {
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}
std::uint16_t le16(const std::uint8_t *p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }

// --- inflate (RFC 1951), after zlib's puff.c --------------------------------

struct BitReader {
    const std::uint8_t *data;
    std::size_t size;
    std::size_t pos{0};
    std::uint32_t buffer{0};
    int count{0};

    int bit() {
        if (count == 0) {
            if (pos >= size) fail("compressed data ends early");
            buffer = data[pos++];
            count = 8;
        }
        const int b = static_cast<int>(buffer & 1u);
        buffer >>= 1;
        --count;
        return b;
    }
    std::uint32_t bits(int n) {
        std::uint32_t value = 0;
        for (int i = 0; i < n; ++i) value |= static_cast<std::uint32_t>(bit()) << i;
        return value;
    }
};

struct Huffman {
    std::uint16_t counts[16]{};
    std::uint16_t symbols[320]{};
};

void build_huffman(Huffman &h, const std::uint8_t *lengths, int n) {
    std::fill(std::begin(h.counts), std::end(h.counts), std::uint16_t{0});
    for (int s = 0; s < n; ++s) ++h.counts[lengths[s]];
    std::uint16_t offsets[16]{};
    for (int len = 1; len < 15; ++len) offsets[len + 1] = static_cast<std::uint16_t>(offsets[len] + h.counts[len]);
    for (int s = 0; s < n; ++s)
        if (lengths[s] != 0) h.symbols[offsets[lengths[s]]++] = static_cast<std::uint16_t>(s);
}

int decode_symbol(BitReader &in, const Huffman &h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; ++len) {
        code |= in.bit();
        const int count = h.counts[len];
        if (code - count < first) return h.symbols[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    fail("bad compressed data (no such code)");
}

constexpr std::uint16_t kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                           31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::uint8_t kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                           2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::uint16_t kDistBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                         193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                         6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

void inflate_codes(BitReader &in, std::vector<std::uint8_t> &out, const Huffman &lengths, const Huffman &distances) {
    for (;;) {
        int symbol = decode_symbol(in, lengths);
        if (symbol < 256) {
            out.push_back(static_cast<std::uint8_t>(symbol));
        } else if (symbol == 256) {
            return;
        } else {
            symbol -= 257;
            if (symbol >= 29) fail("bad compressed data (length code)");
            const std::size_t length = kLengthBase[symbol] + in.bits(kLengthExtra[symbol]);
            const int dist_symbol = decode_symbol(in, distances);
            if (dist_symbol >= 30) fail("bad compressed data (distance code)");
            const std::size_t distance = kDistBase[dist_symbol] + in.bits(kDistExtra[dist_symbol]);
            if (distance > out.size()) fail("bad compressed data (distance too far back)");
            const std::size_t from = out.size() - distance;
            for (std::size_t i = 0; i < length; ++i) out.push_back(out[from + i]);
        }
    }
}

std::vector<std::uint8_t> inflate_raw(const std::uint8_t *data, std::size_t size) {
    BitReader in{data, size};
    std::vector<std::uint8_t> out;
    out.reserve(size * 4u);
    int last = 0;
    do {
        last = in.bit();
        const std::uint32_t type = in.bits(2);
        if (type == 0u) {
            in.buffer = 0u;
            in.count = 0;
            if (in.pos + 4u > size) fail("compressed data ends early");
            const std::uint16_t length = le16(data + in.pos);
            const std::uint16_t inverse = le16(data + in.pos + 2u);
            in.pos += 4u;
            if (static_cast<std::uint16_t>(~inverse) != length) fail("bad stored block");
            if (in.pos + length > size) fail("compressed data ends early");
            out.insert(out.end(), data + in.pos, data + in.pos + length);
            in.pos += length;
        } else if (type == 1u) {
            static const auto fixed = [] {
                std::pair<Huffman, Huffman> tables;
                std::uint8_t lengths[288];
                for (int s = 0; s < 144; ++s) lengths[s] = 8;
                for (int s = 144; s < 256; ++s) lengths[s] = 9;
                for (int s = 256; s < 280; ++s) lengths[s] = 7;
                for (int s = 280; s < 288; ++s) lengths[s] = 8;
                build_huffman(tables.first, lengths, 288);
                std::uint8_t dist[30];
                std::fill(std::begin(dist), std::end(dist), std::uint8_t{5});
                build_huffman(tables.second, dist, 30);
                return tables;
            }();
            inflate_codes(in, out, fixed.first, fixed.second);
        } else if (type == 2u) {
            const int nlen = static_cast<int>(in.bits(5)) + 257;
            const int ndist = static_cast<int>(in.bits(5)) + 1;
            const int ncode = static_cast<int>(in.bits(4)) + 4;
            if (nlen > 286 || ndist > 30) fail("bad compressed data (table sizes)");
            static constexpr int kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            std::uint8_t lengths[320]{};
            for (int i = 0; i < ncode; ++i) lengths[kOrder[i]] = static_cast<std::uint8_t>(in.bits(3));
            Huffman code_table;
            build_huffman(code_table, lengths, 19);
            std::fill(std::begin(lengths), std::end(lengths), std::uint8_t{0});
            int index = 0;
            while (index < nlen + ndist) {
                const int symbol = decode_symbol(in, code_table);
                if (symbol < 16) {
                    lengths[index++] = static_cast<std::uint8_t>(symbol);
                    continue;
                }
                std::uint8_t value = 0;
                int repeat = 0;
                if (symbol == 16) {
                    if (index == 0) fail("bad compressed data (repeat with nothing before)");
                    value = lengths[index - 1];
                    repeat = 3 + static_cast<int>(in.bits(2));
                } else if (symbol == 17) {
                    repeat = 3 + static_cast<int>(in.bits(3));
                } else {
                    repeat = 11 + static_cast<int>(in.bits(7));
                }
                if (index + repeat > nlen + ndist) fail("bad compressed data (too many lengths)");
                while (repeat-- > 0) lengths[index++] = value;
            }
            Huffman length_table, distance_table;
            build_huffman(length_table, lengths, nlen);
            build_huffman(distance_table, lengths + nlen, ndist);
            inflate_codes(in, out, length_table, distance_table);
        } else {
            fail("bad compressed data (block type 3)");
        }
    } while (last == 0);
    return out;
}

// --- base64 -----------------------------------------------------------------

std::vector<std::uint8_t> decode_base64(std::string_view text) {
    std::vector<std::uint8_t> out;
    std::uint32_t accumulator = 0;
    int bits = 0;
    for (const char c : text) {
        int value = -1;
        if (c >= 'A' && c <= 'Z') value = c - 'A';
        else if (c >= 'a' && c <= 'z') value = c - 'a' + 26;
        else if (c >= '0' && c <= '9') value = c - '0' + 52;
        else if (c == '+' || c == '-') value = 62;
        else if (c == '/' || c == '_') value = 63;
        else continue;
        accumulator = (accumulator << 6) | static_cast<std::uint32_t>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>(accumulator >> bits));
        }
    }
    return out;
}

// --- images -------------------------------------------------------------------

std::uint8_t paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    if (pa <= pb && pa <= pc) return static_cast<std::uint8_t>(a);
    if (pb <= pc) return static_cast<std::uint8_t>(b);
    return static_cast<std::uint8_t>(c);
}

Image decode_tga(const std::vector<std::uint8_t> &file) {
    if (file.size() < 18u) fail("TGA file too short");
    const int id_length = file[0];
    const int colormap_type = file[1];
    const int type = file[2];
    const int width = le16(&file[12]);
    const int height = le16(&file[14]);
    const int bpp = file[16];
    const bool top_down = (file[17] & 0x20) != 0;
    if (colormap_type != 0 || (type != 2 && type != 3 && type != 10 && type != 11))
        fail("TGA: only uncompressed or RLE true-colour / grey images are supported");
    if ((type == 2 || type == 10) && bpp != 24 && bpp != 32) fail("TGA: only 24- and 32-bit colour");
    if ((type == 3 || type == 11) && bpp != 8) fail("TGA: only 8-bit grey");
    const int bytes = bpp / 8;
    std::size_t pos = 18u + static_cast<std::size_t>(id_length);
    Image image;
    image.width = width;
    image.height = height;
    image.rgba.resize(static_cast<std::size_t>(width) * height * 4u);
    const std::size_t pixels = static_cast<std::size_t>(width) * height;
    std::vector<std::uint8_t> raw(pixels * bytes);
    if (type == 2 || type == 3) {
        if (pos + raw.size() > file.size()) fail("TGA file too short");
        std::memcpy(raw.data(), &file[pos], raw.size());
    } else {
        std::size_t done = 0;
        while (done < pixels) {
            if (pos >= file.size()) fail("TGA file too short");
            const std::uint8_t header = file[pos++];
            const std::size_t count = (header & 0x7Fu) + 1u;
            if (done + count > pixels) fail("TGA: bad RLE data");
            if (header & 0x80u) {
                if (pos + bytes > file.size()) fail("TGA file too short");
                for (std::size_t i = 0; i < count; ++i) std::memcpy(&raw[(done + i) * bytes], &file[pos], bytes);
                pos += bytes;
            } else {
                if (pos + count * bytes > file.size()) fail("TGA file too short");
                std::memcpy(&raw[done * bytes], &file[pos], count * bytes);
                pos += count * bytes;
            }
            done += count;
        }
    }
    for (int y = 0; y < height; ++y) {
        const int source_row = top_down ? y : height - 1 - y;
        for (int x = 0; x < width; ++x) {
            const std::uint8_t *s = &raw[(static_cast<std::size_t>(source_row) * width + x) * bytes];
            std::uint8_t *d = &image.rgba[(static_cast<std::size_t>(y) * width + x) * 4u];
            if (bytes == 1) {
                d[0] = d[1] = d[2] = s[0];
                d[3] = 255;
            } else {
                d[0] = s[2];
                d[1] = s[1];
                d[2] = s[0];
                d[3] = bytes == 4 ? s[3] : 255;
            }
        }
    }
    return image;
}

Image decode_bmp(const std::vector<std::uint8_t> &file) {
    if (file.size() < 54u || file[0] != 'B' || file[1] != 'M') fail("not a BMP file");
    const std::uint32_t data_offset = le32(&file[10]);
    const std::uint32_t header_size = le32(&file[14]);
    const int width = static_cast<std::int32_t>(le32(&file[18]));
    const int raw_height = static_cast<std::int32_t>(le32(&file[22]));
    const int bpp = le16(&file[28]);
    const std::uint32_t compression = le32(&file[30]);
    const bool top_down = raw_height < 0;
    const int height = std::abs(raw_height);
    if (width <= 0 || height <= 0) fail("BMP: bad size");
    if (compression != 0u && compression != 3u) fail("BMP: compressed BMPs are not supported");
    if (bpp != 8 && bpp != 24 && bpp != 32) fail("BMP: only 8-, 24- and 32-bit");
    const std::size_t stride = ((static_cast<std::size_t>(width) * bpp + 31u) / 32u) * 4u;
    if (data_offset + stride * height > file.size()) fail("BMP file too short");
    Image image;
    image.width = width;
    image.height = height;
    image.rgba.resize(static_cast<std::size_t>(width) * height * 4u);
    const std::uint8_t *palette = &file[14u + header_size];
    bool any_alpha = false;
    for (int y = 0; y < height; ++y) {
        const std::uint8_t *row = &file[data_offset + stride * static_cast<std::size_t>(top_down ? y : height - 1 - y)];
        for (int x = 0; x < width; ++x) {
            std::uint8_t *d = &image.rgba[(static_cast<std::size_t>(y) * width + x) * 4u];
            const std::uint8_t *s = bpp == 8 ? palette + row[x] * 4u : row + x * (bpp / 8);
            d[0] = s[2];
            d[1] = s[1];
            d[2] = s[0];
            d[3] = bpp == 32 ? s[3] : 255;
            if (bpp == 32 && s[3] != 0) any_alpha = true;
        }
    }
    // Most 32-bit BMPs leave the fourth byte zero: opaque, not invisible.
    if (bpp == 32 && !any_alpha)
        for (std::size_t i = 3; i < image.rgba.size(); i += 4) image.rgba[i] = 255;
    return image;
}

// --- sound ------------------------------------------------------------------

Sound decode_wav(const std::vector<std::uint8_t> &file) {
    if (file.size() < 12u || std::memcmp(&file[0], "RIFF", 4) != 0 || std::memcmp(&file[8], "WAVE", 4) != 0)
        fail("not a WAV file");
    int format = 0, channels = 0, rate = 0, bits = 0;
    const std::uint8_t *data = nullptr;
    std::size_t data_size = 0;
    std::size_t pos = 12;
    while (pos + 8u <= file.size()) {
        const std::uint32_t size = le32(&file[pos + 4u]);
        const std::uint8_t *body = &file[pos + 8u];
        const std::size_t available = std::min<std::size_t>(size, file.size() - pos - 8u);
        if (std::memcmp(&file[pos], "fmt ", 4) == 0 && available >= 16u) {
            format = le16(body);
            channels = le16(body + 2);
            rate = static_cast<int>(le32(body + 4));
            bits = le16(body + 14);
            if (format == 0xFFFE && available >= 26u) format = le16(body + 24);
        } else if (std::memcmp(&file[pos], "data", 4) == 0) {
            data = body;
            data_size = available;
        }
        pos += 8u + size + (size & 1u);
    }
    if (data == nullptr || channels <= 0 || rate <= 0) fail("WAV: no fmt or data chunk");
    if (format != 1 && format != 3) fail("WAV: only PCM and float WAVs are supported");
    const int bytes = bits / 8;
    if (bytes <= 0 || (format == 1 && bytes > 4) || (format == 3 && bytes != 4)) fail("WAV: unsupported sample size");
    Sound sound;
    sound.rate = rate;
    sound.channels = channels;
    const std::size_t count = data_size / bytes;
    sound.samples.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint8_t *s = data + i * bytes;
        float value = 0.0f;
        if (format == 3) {
            std::memcpy(&value, s, 4);
        } else if (bytes == 1) {
            value = (static_cast<int>(s[0]) - 128) / 128.0f;
        } else if (bytes == 2) {
            value = static_cast<std::int16_t>(le16(s)) / 32768.0f;
        } else if (bytes == 3) {
            const std::int32_t v = static_cast<std::int32_t>((std::uint32_t(s[0]) << 8) | (std::uint32_t(s[1]) << 16) | (std::uint32_t(s[2]) << 24));
            value = static_cast<float>(v / 2147483648.0);
        } else {
            value = static_cast<float>(static_cast<std::int32_t>(le32(s)) / 2147483648.0);
        }
        sound.samples[i] = value;
    }
    return sound;
}

// --- JSON (enough for glTF) ---------------------------------------------------

struct Json {
    enum class Type { null, boolean, number, string, array, object };
    Type type{Type::null};
    bool boolean{false};
    double number{0.0};
    std::string string;
    std::vector<Json> array;
    std::vector<std::pair<std::string, Json>> object;

    const Json *get(std::string_view key) const {
        if (type != Type::object) return nullptr;
        for (const auto &[name, value] : object)
            if (name == key) return &value;
        return nullptr;
    }
    const Json &operator[](std::string_view key) const {
        static const Json none;
        const Json *value = get(key);
        return value != nullptr ? *value : none;
    }
    const Json &operator[](std::size_t index) const {
        static const Json none;
        return type == Type::array && index < array.size() ? array[index] : none;
    }
    std::size_t size() const { return type == Type::array ? array.size() : 0u; }
    bool has(std::string_view key) const { return get(key) != nullptr; }
    int integer(int fallback = -1) const { return type == Type::number ? static_cast<int>(number) : fallback; }
    double num(double fallback = 0.0) const { return type == Type::number ? number : fallback; }
    const std::string &str() const { return string; }
};

class JsonParser {
public:
    explicit JsonParser(std::string_view text) : text_(text) {}
    Json parse() {
        Json value = parse_value(0);
        skip();
        if (pos_ != text_.size()) error("trailing characters");
        return value;
    }

private:
    [[noreturn]] void error(const char *what) { fail(std::string("glTF JSON: ") + what + " at byte " + std::to_string(pos_)); }
    void skip() {
        while (pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\n' || text_[pos_] == '\r')) ++pos_;
    }
    char peek() {
        skip();
        if (pos_ >= text_.size()) error("unexpected end");
        return text_[pos_];
    }
    void expect(char c) {
        if (peek() != c) error("unexpected character");
        ++pos_;
    }
    Json parse_value(int depth) {
        if (depth > 128) error("nested too deeply");
        Json value;
        const char c = peek();
        if (c == '{') {
            ++pos_;
            value.type = Json::Type::object;
            if (peek() == '}') {
                ++pos_;
                return value;
            }
            for (;;) {
                if (peek() != '"') error("expected a key");
                std::string key = parse_string();
                expect(':');
                value.object.emplace_back(std::move(key), parse_value(depth + 1));
                const char next = peek();
                ++pos_;
                if (next == '}') break;
                if (next != ',') error("expected , or }");
            }
        } else if (c == '[') {
            ++pos_;
            value.type = Json::Type::array;
            if (peek() == ']') {
                ++pos_;
                return value;
            }
            for (;;) {
                value.array.push_back(parse_value(depth + 1));
                const char next = peek();
                ++pos_;
                if (next == ']') break;
                if (next != ',') error("expected , or ]");
            }
        } else if (c == '"') {
            value.type = Json::Type::string;
            value.string = parse_string();
        } else if (text_.substr(pos_, 4) == "true") {
            pos_ += 4;
            value.type = Json::Type::boolean;
            value.boolean = true;
        } else if (text_.substr(pos_, 5) == "false") {
            pos_ += 5;
            value.type = Json::Type::boolean;
        } else if (text_.substr(pos_, 4) == "null") {
            pos_ += 4;
        } else {
            const std::size_t start = pos_;
            while (pos_ < text_.size() && std::strchr("+-0123456789.eE", text_[pos_]) != nullptr) ++pos_;
            if (start == pos_) error("unexpected character");
            value.type = Json::Type::number;
            value.number = std::strtod(std::string(text_.substr(start, pos_ - start)).c_str(), nullptr);
        }
        return value;
    }
    std::string parse_string() {
        expect('"');
        std::string out;
        while (pos_ < text_.size() && text_[pos_] != '"') {
            char c = text_[pos_++];
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= text_.size()) error("unexpected end");
            c = text_[pos_++];
            switch (c) {
            case 'n': out.push_back('\n'); break;
            case 't': out.push_back('\t'); break;
            case 'r': out.push_back('\r'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'u': {
                if (pos_ + 4u > text_.size()) error("bad escape");
                unsigned code = std::stoul(std::string(text_.substr(pos_, 4)), nullptr, 16);
                pos_ += 4;
                if (code < 0x80u) {
                    out.push_back(static_cast<char>(code));
                } else if (code < 0x800u) {
                    out.push_back(static_cast<char>(0xC0u | (code >> 6)));
                    out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
                } else {
                    out.push_back(static_cast<char>(0xE0u | (code >> 12)));
                    out.push_back(static_cast<char>(0x80u | ((code >> 6) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
                }
                break;
            }
            default: out.push_back(c); break;
            }
        }
        expect('"');
        return out;
    }

    std::string_view text_;
    std::size_t pos_{0};
};

// --- glTF ---------------------------------------------------------------------

class GltfLoader {
public:
    GltfLoader(const std::filesystem::path &path, Model &model) : path_(path), model_(model) {}

    void load() {
        std::vector<std::uint8_t> file = read_file(path_);
        std::string json_text;
        if (file.size() >= 12u && std::memcmp(file.data(), "glTF", 4) == 0) {
            if (le32(&file[4]) != 2u) fail("only glTF 2.0 .glb files are supported");
            std::size_t pos = 12;
            while (pos + 8u <= file.size()) {
                const std::uint32_t length = le32(&file[pos]);
                const std::uint32_t type = le32(&file[pos + 4u]);
                if (pos + 8u + length > file.size()) fail("truncated .glb");
                if (type == 0x4E4F534Au) json_text.assign(reinterpret_cast<const char *>(&file[pos + 8u]), length);
                else if (type == 0x004E4942u) glb_bin_.assign(&file[pos + 8u], &file[pos + 8u + length]);
                pos += 8u + ((length + 3u) & ~3u);
            }
        } else {
            json_text.assign(file.begin(), file.end());
        }
        root_ = JsonParser(json_text).parse();
        if (root_["asset"]["version"].str().rfind("2", 0) != 0) fail("only glTF 2.0 is supported");
        load_buffers();
        load_images();
        load_materials();
        load_meshes();
        load_nodes();
        load_skins();
        load_animations();
        const Json &scenes = root_["scenes"];
        const Json &scene = scenes[static_cast<std::size_t>(std::max(0, root_["scene"].integer(0)))];
        if (scene.has("nodes")) {
            for (std::size_t i = 0; i < scene["nodes"].size(); ++i) model_.roots.push_back(scene["nodes"][i].integer());
        } else {
            for (std::size_t i = 0; i < model_.nodes.size(); ++i)
                if (model_.nodes[i].parent < 0) model_.roots.push_back(static_cast<int>(i));
        }
    }

private:
    struct Accessor {
        std::size_t count{0};
        int components{1};
        std::vector<float> floats;          // count * components
        std::vector<std::uint32_t> integers;  // count * components (integer types only)
    };

    void load_buffers() {
        const Json &buffers = root_["buffers"];
        for (std::size_t i = 0; i < buffers.size(); ++i) {
            const Json &buffer = buffers[i];
            if (!buffer.has("uri")) {
                buffers_.push_back(glb_bin_);
                continue;
            }
            buffers_.push_back(load_uri(buffer["uri"].str()));
        }
    }

    std::vector<std::uint8_t> load_uri(const std::string &uri) {
        if (uri.rfind("data:", 0) == 0) {
            const std::size_t comma = uri.find(',');
            if (comma == std::string::npos || uri.find(";base64") > comma) fail("glTF: unsupported data URI");
            return decode_base64(std::string_view(uri).substr(comma + 1u));
        }
        std::string decoded;
        for (std::size_t i = 0; i < uri.size(); ++i) {
            if (uri[i] == '%' && i + 2u < uri.size()) {
                decoded.push_back(static_cast<char>(std::stoi(uri.substr(i + 1u, 2), nullptr, 16)));
                i += 2u;
            } else {
                decoded.push_back(uri[i]);
            }
        }
        return read_file(path_.parent_path() / std::filesystem::u8path(decoded));
    }

    std::pair<const std::uint8_t *, std::size_t> view_bytes(int view_index, std::size_t *stride = nullptr) {
        const Json &view = root_["bufferViews"][static_cast<std::size_t>(view_index)];
        const int buffer = view["buffer"].integer();
        if (buffer < 0 || static_cast<std::size_t>(buffer) >= buffers_.size()) fail("glTF: bad buffer view");
        const std::size_t offset = static_cast<std::size_t>(view["byteOffset"].num(0));
        const std::size_t length = static_cast<std::size_t>(view["byteLength"].num(0));
        if (offset + length > buffers_[buffer].size()) fail("glTF: buffer view past the end of its buffer");
        if (stride != nullptr) *stride = static_cast<std::size_t>(view["byteStride"].num(0));
        return {buffers_[buffer].data() + offset, length};
    }

    Accessor read_accessor(int index) {
        const Json &accessor = root_["accessors"][static_cast<std::size_t>(index)];
        if (accessor.type != Json::Type::object) fail("glTF: missing accessor " + std::to_string(index));
        if (accessor.has("sparse")) model_.warnings.push_back("sparse accessors are not supported (ignored)");
        Accessor out;
        out.count = static_cast<std::size_t>(accessor["count"].num(0));
        const std::string &type = accessor["type"].str();
        out.components = type == "SCALAR" ? 1 : type == "VEC2" ? 2 : type == "VEC3" ? 3 : type == "VEC4" ? 4 : type == "MAT4" ? 16 : type == "MAT3" ? 9 : type == "MAT2" ? 4 : 0;
        if (out.components == 0) fail("glTF: unknown accessor type " + type);
        const int component_type = accessor["componentType"].integer();
        const bool normalized = accessor["normalized"].boolean;
        int size = 0;
        switch (component_type) {
        case 5120: case 5121: size = 1; break;
        case 5122: case 5123: size = 2; break;
        case 5125: case 5126: size = 4; break;
        default: fail("glTF: unknown component type " + std::to_string(component_type));
        }
        const std::size_t total = out.count * out.components;
        out.floats.assign(total, 0.0f);
        const bool is_integer = component_type != 5126;
        if (is_integer) out.integers.assign(total, 0u);
        if (!accessor.has("bufferView")) return out;  // all zeros
        std::size_t stride = 0;
        const auto [bytes, length] = view_bytes(accessor["bufferView"].integer(), &stride);
        const std::size_t element = static_cast<std::size_t>(size) * out.components;
        if (stride == 0) stride = element;
        const std::size_t offset = static_cast<std::size_t>(accessor["byteOffset"].num(0));
        if (out.count > 0 && offset + stride * (out.count - 1) + element > length) fail("glTF: accessor past the end of its view");
        for (std::size_t i = 0; i < out.count; ++i) {
            const std::uint8_t *p = bytes + offset + stride * i;
            for (int c = 0; c < out.components; ++c) {
                const std::uint8_t *q = p + c * size;
                float value = 0.0f;
                std::uint32_t integer = 0;
                switch (component_type) {
                case 5120: integer = static_cast<std::uint32_t>(static_cast<std::int8_t>(q[0])); value = normalized ? std::max(static_cast<std::int8_t>(q[0]) / 127.0f, -1.0f) : static_cast<std::int8_t>(q[0]); break;
                case 5121: integer = q[0]; value = normalized ? q[0] / 255.0f : q[0]; break;
                case 5122: { const auto v = static_cast<std::int16_t>(le16(q)); integer = static_cast<std::uint32_t>(v); value = normalized ? std::max(v / 32767.0f, -1.0f) : v; break; }
                case 5123: integer = le16(q); value = normalized ? integer / 65535.0f : static_cast<float>(integer); break;
                case 5125: integer = le32(q); value = static_cast<float>(integer); break;
                case 5126: std::memcpy(&value, q, 4); break;
                }
                out.floats[i * out.components + c] = value;
                if (is_integer) out.integers[i * out.components + c] = integer;
            }
        }
        return out;
    }

    void load_images() {
        const Json &images = root_["images"];
        for (std::size_t i = 0; i < images.size(); ++i) {
            const Json &image = images[i];
            Image decoded;
            try {
                std::vector<std::uint8_t> bytes;
                if (image.has("bufferView")) {
                    const auto [data, length] = view_bytes(image["bufferView"].integer());
                    bytes.assign(data, data + length);
                } else {
                    bytes = load_uri(image["uri"].str());
                }
                if (bytes.size() >= 8u && bytes[0] == 0x89 && bytes[1] == 'P') decoded = decode_png(bytes.data(), bytes.size());
                else if (bytes.size() >= 2u && bytes[0] == 0xFF && bytes[1] == 0xD8)
                    model_.warnings.push_back("image " + std::to_string(i) + " is a JPEG, which is not supported yet: drawn untextured");
                else model_.warnings.push_back("image " + std::to_string(i) + " is not a PNG: drawn untextured");
            } catch (const std::exception &error) {
                model_.warnings.push_back("image " + std::to_string(i) + ": " + error.what());
            }
            model_.images.push_back(std::move(decoded));
        }
    }

    void load_materials() {
        const Json &materials = root_["materials"];
        const Json &textures = root_["textures"];
        for (std::size_t i = 0; i < materials.size(); ++i) {
            const Json &material = materials[i];
            ModelMaterial out;
            out.name = material["name"].str();
            const Json &pbr = material["pbrMetallicRoughness"];
            const Json &factor = pbr["baseColorFactor"];
            for (std::size_t c = 0; c < 4u && c < factor.size(); ++c) out.color[c] = static_cast<float>(factor[c].num(1.0));
            if (pbr.has("baseColorTexture")) {
                const int texture = pbr["baseColorTexture"]["index"].integer();
                out.image = textures[static_cast<std::size_t>(std::max(texture, 0))]["source"].integer();
            }
            const std::string &alpha = material["alphaMode"].str();
            out.blend = alpha == "BLEND" || alpha == "MASK";
            out.double_sided = material["doubleSided"].boolean;
            model_.materials.push_back(std::move(out));
        }
    }

    void load_meshes() {
        const Json &meshes = root_["meshes"];
        for (std::size_t m = 0; m < meshes.size(); ++m) {
            std::vector<ModelPrimitive> primitives;
            const Json &list = meshes[m]["primitives"];
            for (std::size_t p = 0; p < list.size(); ++p) {
                const Json &primitive = list[p];
                const int mode = primitive["mode"].integer(4);
                if (mode != 4 && mode != 5 && mode != 6) {
                    model_.warnings.push_back("mesh " + std::to_string(m) + ": points/lines skipped");
                    continue;
                }
                const Json &attributes = primitive["attributes"];
                if (!attributes.has("POSITION")) continue;
                ModelPrimitive out;
                out.material = primitive["material"].integer(-1);
                const Accessor positions = read_accessor(attributes["POSITION"].integer());
                out.vertices.resize(positions.count);
                for (std::size_t i = 0; i < positions.count; ++i)
                    out.vertices[i].position = {positions.floats[i * 3], positions.floats[i * 3 + 1], positions.floats[i * 3 + 2]};
                if (attributes.has("NORMAL")) {
                    const Accessor normals = read_accessor(attributes["NORMAL"].integer());
                    for (std::size_t i = 0; i < std::min(normals.count, out.vertices.size()); ++i)
                        out.vertices[i].normal = {normals.floats[i * 3], normals.floats[i * 3 + 1], normals.floats[i * 3 + 2]};
                }
                if (attributes.has("TEXCOORD_0")) {
                    const Accessor uvs = read_accessor(attributes["TEXCOORD_0"].integer());
                    for (std::size_t i = 0; i < std::min(uvs.count, out.vertices.size()); ++i) {
                        out.vertices[i].u = uvs.floats[i * 2];
                        out.vertices[i].v = uvs.floats[i * 2 + 1];
                    }
                }
                if (attributes.has("JOINTS_0") && attributes.has("WEIGHTS_0")) {
                    const Accessor joints = read_accessor(attributes["JOINTS_0"].integer());
                    const Accessor weights = read_accessor(attributes["WEIGHTS_0"].integer());
                    out.skinned = true;
                    for (std::size_t i = 0; i < std::min({joints.count, weights.count, out.vertices.size()}); ++i) {
                        float sum = 0.0f;
                        for (int k = 0; k < 4; ++k) {
                            out.vertices[i].joints[k] = static_cast<std::uint16_t>(joints.integers[i * 4 + k]);
                            out.vertices[i].weights[k] = weights.floats[i * 4 + k];
                            sum += weights.floats[i * 4 + k];
                        }
                        if (sum > 0.0f)
                            for (float &w : out.vertices[i].weights) w /= sum;
                        else out.vertices[i].weights[0] = 1.0f;
                    }
                }
                std::vector<std::uint32_t> indices;
                if (primitive.has("indices")) {
                    const Accessor accessor = read_accessor(primitive["indices"].integer());
                    indices = accessor.integers;
                } else {
                    indices.resize(out.vertices.size());
                    for (std::size_t i = 0; i < indices.size(); ++i) indices[i] = static_cast<std::uint32_t>(i);
                }
                if (mode == 4) {
                    out.indices = std::move(indices);
                } else {
                    for (std::size_t i = 2; i < indices.size(); ++i) {
                        if (mode == 5) {
                            const bool odd = (i & 1u) != 0;
                            out.indices.insert(out.indices.end(), {indices[i - 2], odd ? indices[i] : indices[i - 1], odd ? indices[i - 1] : indices[i]});
                        } else {
                            out.indices.insert(out.indices.end(), {indices[0], indices[i - 1], indices[i]});
                        }
                    }
                }
                out.indices.resize(out.indices.size() / 3u * 3u);
                for (const std::uint32_t index : out.indices)
                    if (index >= out.vertices.size()) fail("glTF: index past the end of its vertices");
                primitives.push_back(std::move(out));
            }
            model_.meshes.push_back(std::move(primitives));
        }
    }

    void load_nodes() {
        const Json &nodes = root_["nodes"];
        model_.nodes.resize(nodes.size());
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const Json &node = nodes[i];
            ModelNode &out = model_.nodes[i];
            out.name = node["name"].str();
            out.mesh = node["mesh"].integer(-1);
            out.skin = node["skin"].integer(-1);
            if (node.has("matrix")) {
                Mat4 matrix;
                for (int k = 0; k < 16; ++k) matrix.m[k] = static_cast<float>(node["matrix"][k].num(0));
                decompose(matrix, out);
            } else {
                const Json &t = node["translation"], &r = node["rotation"], &s = node["scale"];
                if (t.size() == 3u) out.translation = {float(t[0].num()), float(t[1].num()), float(t[2].num())};
                if (r.size() == 4u) out.rotation = normalize({float(r[0].num()), float(r[1].num()), float(r[2].num()), float(r[3].num(1))});
                if (s.size() == 3u) out.scale = {float(s[0].num(1)), float(s[1].num(1)), float(s[2].num(1))};
            }
            const Json &children = node["children"];
            for (std::size_t c = 0; c < children.size(); ++c) out.children.push_back(children[c].integer());
        }
        for (std::size_t i = 0; i < model_.nodes.size(); ++i)
            for (const int child : model_.nodes[i].children) {
                if (child < 0 || static_cast<std::size_t>(child) >= model_.nodes.size()) fail("glTF: bad child node");
                model_.nodes[child].parent = static_cast<int>(i);
            }
    }

    static void decompose(const Mat4 &matrix, ModelNode &node) {
        node.translation = {matrix(0, 3), matrix(1, 3), matrix(2, 3)};
        Vec3 axes[3];
        float scale[3];
        for (int c = 0; c < 3; ++c) {
            axes[c] = {matrix(0, c), matrix(1, c), matrix(2, c)};
            scale[c] = std::sqrt(axes[c].x * axes[c].x + axes[c].y * axes[c].y + axes[c].z * axes[c].z);
            if (scale[c] > 0.0f) axes[c] = {axes[c].x / scale[c], axes[c].y / scale[c], axes[c].z / scale[c]};
        }
        node.scale = {scale[0], scale[1], scale[2]};
        const float m00 = axes[0].x, m11 = axes[1].y, m22 = axes[2].z;
        const float trace = m00 + m11 + m22;
        Quat q;
        if (trace > 0.0f) {
            const float s = std::sqrt(trace + 1.0f) * 2.0f;
            q = {(axes[1].z - axes[2].y) / s, (axes[2].x - axes[0].z) / s, (axes[0].y - axes[1].x) / s, 0.25f * s};
        } else if (m00 > m11 && m00 > m22) {
            const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
            q = {0.25f * s, (axes[1].x + axes[0].y) / s, (axes[2].x + axes[0].z) / s, (axes[1].z - axes[2].y) / s};
        } else if (m11 > m22) {
            const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
            q = {(axes[1].x + axes[0].y) / s, 0.25f * s, (axes[2].y + axes[1].z) / s, (axes[2].x - axes[0].z) / s};
        } else {
            const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
            q = {(axes[2].x + axes[0].z) / s, (axes[2].y + axes[1].z) / s, 0.25f * s, (axes[0].y - axes[1].x) / s};
        }
        node.rotation = normalize(q);
    }

    void load_skins() {
        const Json &skins = root_["skins"];
        for (std::size_t i = 0; i < skins.size(); ++i) {
            const Json &skin = skins[i];
            ModelSkin out;
            for (std::size_t j = 0; j < skin["joints"].size(); ++j) out.joints.push_back(skin["joints"][j].integer());
            out.inverse_bind.resize(out.joints.size());
            if (skin.has("inverseBindMatrices")) {
                const Accessor matrices = read_accessor(skin["inverseBindMatrices"].integer());
                for (std::size_t j = 0; j < std::min(matrices.count, out.joints.size()); ++j)
                    std::copy_n(matrices.floats.begin() + static_cast<std::ptrdiff_t>(j * 16), 16, out.inverse_bind[j].m.begin());
            }
            model_.skins.push_back(std::move(out));
        }
    }

    void load_animations() {
        const Json &animations = root_["animations"];
        for (std::size_t a = 0; a < animations.size(); ++a) {
            const Json &animation = animations[a];
            ModelAnimation out;
            out.name = animation["name"].str();
            if (out.name.empty()) out.name = "animation" + std::to_string(a);
            const Json &samplers = animation["samplers"];
            const Json &channels = animation["channels"];
            for (std::size_t c = 0; c < channels.size(); ++c) {
                const Json &channel = channels[c];
                const std::string &path = channel["target"]["path"].str();
                AnimationChannel result;
                if (path == "translation") result.path = AnimationChannel::Path::translation;
                else if (path == "rotation") result.path = AnimationChannel::Path::rotation;
                else if (path == "scale") result.path = AnimationChannel::Path::scale;
                else continue;  // morph weights
                result.node = channel["target"]["node"].integer();
                if (result.node < 0) continue;
                const Json &sampler = samplers[static_cast<std::size_t>(std::max(0, channel["sampler"].integer(0)))];
                const std::string &interpolation = sampler["interpolation"].str();
                result.step = interpolation == "STEP";
                const Accessor input = read_accessor(sampler["input"].integer());
                const Accessor output = read_accessor(sampler["output"].integer());
                result.times = input.floats;
                const int width = result.path == AnimationChannel::Path::rotation ? 4 : 3;
                if (interpolation == "CUBICSPLINE") {
                    // in-tangent, value, out-tangent per key: keep the values.
                    for (std::size_t k = 0; k < input.count; ++k)
                        for (int w = 0; w < width; ++w)
                            result.values.push_back(output.floats[(k * 3 + 1) * width + w]);
                } else {
                    result.values = output.floats;
                }
                if (result.values.size() < result.times.size() * width) continue;
                if (!result.times.empty()) out.duration = std::max(out.duration, result.times.back());
                out.channels.push_back(std::move(result));
            }
            model_.animations.push_back(std::move(out));
        }
    }

    std::filesystem::path path_;
    Model &model_;
    Json root_;
    std::vector<std::uint8_t> glb_bin_;
    std::vector<std::vector<std::uint8_t>> buffers_;
};

// --- OBJ ----------------------------------------------------------------------

void load_obj(const std::filesystem::path &path, Model &model) {
    std::ifstream in(path);
    if (!in) fail("cannot open " + path.string());
    std::vector<Vec3> positions, normals;
    std::vector<std::pair<float, float>> uvs;
    std::map<std::string, int> material_index;
    std::vector<ModelPrimitive> primitives;
    std::vector<std::map<std::tuple<int, int, int>, std::uint32_t>> dedupe;
    int current = -1;
    const auto use_material = [&](const std::string &name) {
        auto it = material_index.find(name);
        if (it == material_index.end()) {
            ModelMaterial material;
            material.name = name;
            model.materials.push_back(material);
            it = material_index.emplace(name, static_cast<int>(model.materials.size()) - 1).first;
        }
        for (std::size_t i = 0; i < primitives.size(); ++i)
            if (primitives[i].material == it->second) {
                current = static_cast<int>(i);
                return;
            }
        primitives.emplace_back();
        primitives.back().material = it->second;
        dedupe.emplace_back();
        current = static_cast<int>(primitives.size()) - 1;
    };
    const auto load_mtl = [&](const std::filesystem::path &file) {
        std::ifstream mtl(file);
        if (!mtl) {
            model.warnings.push_back("cannot open material library " + file.string());
            return;
        }
        ModelMaterial *material = nullptr;
        for (std::string line; std::getline(mtl, line);) {
            std::istringstream words(line);
            std::string keyword;
            words >> keyword;
            if (keyword == "newmtl") {
                std::string name;
                words >> name;
                use_material(name);
                material = &model.materials[primitives[current].material];
            } else if (material != nullptr && keyword == "Kd") {
                words >> material->color[0] >> material->color[1] >> material->color[2];
            } else if (material != nullptr && keyword == "d") {
                words >> material->color[3];
                material->blend = material->color[3] < 1.0f;
            } else if (material != nullptr && keyword == "map_Kd") {
                std::string name;
                std::getline(words >> std::ws, name);
                while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.pop_back();
                try {
                    model.images.push_back(load_image(file.parent_path() / std::filesystem::u8path(name)));
                    material->image = static_cast<int>(model.images.size()) - 1;
                } catch (const std::exception &error) {
                    model.warnings.push_back(std::string("texture ") + name + ": " + error.what());
                }
            }
        }
        current = -1;
    };
    for (std::string line; std::getline(in, line);) {
        std::istringstream words(line);
        std::string keyword;
        words >> keyword;
        if (keyword == "v") {
            Vec3 p;
            words >> p.x >> p.y >> p.z;
            positions.push_back(p);
        } else if (keyword == "vn") {
            Vec3 n;
            words >> n.x >> n.y >> n.z;
            normals.push_back(n);
        } else if (keyword == "vt") {
            float u = 0, v = 0;
            words >> u >> v;
            uvs.emplace_back(u, 1.0f - v);
        } else if (keyword == "mtllib") {
            std::string name;
            std::getline(words >> std::ws, name);
            while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.pop_back();
            load_mtl(path.parent_path() / std::filesystem::u8path(name));
        } else if (keyword == "usemtl") {
            std::string name;
            words >> name;
            use_material(name);
        } else if (keyword == "f") {
            if (current < 0) use_material("default");
            std::vector<std::uint32_t> face;
            for (std::string corner; words >> corner;) {
                int index[3] = {0, 0, 0};
                std::size_t start = 0;
                for (int k = 0; k < 3; ++k) {
                    const std::size_t slash = corner.find('/', start);
                    const std::string part = corner.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
                    if (!part.empty()) index[k] = std::stoi(part);
                    if (slash == std::string::npos) break;
                    start = slash + 1;
                }
                const auto resolve = [](int i, std::size_t size) { return i < 0 ? static_cast<int>(size) + i : i - 1; };
                const int p = resolve(index[0], positions.size());
                const int t = index[1] != 0 ? resolve(index[1], uvs.size()) : -1;
                const int n = index[2] != 0 ? resolve(index[2], normals.size()) : -1;
                if (p < 0 || static_cast<std::size_t>(p) >= positions.size()) fail("OBJ: bad vertex index in " + path.string());
                auto &seen = dedupe[current];
                const auto key = std::make_tuple(p, t, n);
                auto it = seen.find(key);
                if (it == seen.end()) {
                    ModelVertex vertex;
                    vertex.position = positions[p];
                    if (t >= 0 && static_cast<std::size_t>(t) < uvs.size()) std::tie(vertex.u, vertex.v) = uvs[t];
                    if (n >= 0 && static_cast<std::size_t>(n) < normals.size()) vertex.normal = normals[n];
                    primitives[current].vertices.push_back(vertex);
                    it = seen.emplace(key, static_cast<std::uint32_t>(primitives[current].vertices.size() - 1)).first;
                }
                face.push_back(it->second);
            }
            for (std::size_t i = 2; i < face.size(); ++i)
                primitives[current].indices.insert(primitives[current].indices.end(), {face[0], face[i - 1], face[i]});
        }
    }
    primitives.erase(std::remove_if(primitives.begin(), primitives.end(), [](const ModelPrimitive &p) { return p.indices.empty(); }),
                     primitives.end());
    if (normals.empty()) {
        // Flat-ish normals from the faces, so lighting still reads.
        for (ModelPrimitive &primitive : primitives) {
            std::vector<Vec3> sums(primitive.vertices.size());
            for (std::size_t i = 0; i + 2 < primitive.indices.size(); i += 3) {
                const Vec3 &a = primitive.vertices[primitive.indices[i]].position;
                const Vec3 &b = primitive.vertices[primitive.indices[i + 1]].position;
                const Vec3 &c = primitive.vertices[primitive.indices[i + 2]].position;
                const Vec3 e1{b.x - a.x, b.y - a.y, b.z - a.z}, e2{c.x - a.x, c.y - a.y, c.z - a.z};
                const Vec3 n{e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x};
                for (int k = 0; k < 3; ++k) {
                    Vec3 &s = sums[primitive.indices[i + k]];
                    s = {s.x + n.x, s.y + n.y, s.z + n.z};
                }
            }
            for (std::size_t i = 0; i < sums.size(); ++i) {
                const float length = std::sqrt(sums[i].x * sums[i].x + sums[i].y * sums[i].y + sums[i].z * sums[i].z);
                if (length > 0.0f) primitive.vertices[i].normal = {sums[i].x / length, sums[i].y / length, sums[i].z / length};
            }
        }
    }
    model.meshes.push_back(std::move(primitives));
    ModelNode node;
    node.name = path.stem().string();
    node.mesh = 0;
    model.nodes.push_back(node);
    model.roots.push_back(0);
}

} // namespace

std::vector<std::uint8_t> inflate_zlib(const std::uint8_t *data, std::size_t size) {
    if (size < 2u || (data[0] & 0x0Fu) != 8u || ((data[0] << 8) | data[1]) % 31 != 0) fail("not a zlib stream");
    if (data[1] & 0x20u) fail("zlib preset dictionaries are not supported");
    return inflate_raw(data + 2, size - 2u);
}

Image decode_png(const std::uint8_t *data, std::size_t size) {
    static constexpr std::uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (size < 8u || std::memcmp(data, kSignature, 8) != 0) fail("not a PNG file");
    std::uint32_t width = 0, height = 0;
    int depth = 0, color = 0, interlace = 0;
    std::vector<std::uint8_t> idat, palette, transparency;
    std::size_t pos = 8;
    while (pos + 12u <= size) {
        const std::uint32_t length = be32(data + pos);
        const std::uint8_t *type = data + pos + 4u;
        const std::uint8_t *body = data + pos + 8u;
        if (pos + 12u + length > size) fail("PNG: truncated chunk");
        if (std::memcmp(type, "IHDR", 4) == 0 && length >= 13u) {
            width = be32(body);
            height = be32(body + 4);
            depth = body[8];
            color = body[9];
            interlace = body[12];
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            palette.assign(body, body + length);
        } else if (std::memcmp(type, "tRNS", 4) == 0) {
            transparency.assign(body, body + length);
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), body, body + length);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos += 12u + length;
    }
    if (width == 0 || height == 0 || width > 16384 || height > 16384) fail("PNG: bad size");
    if (interlace != 0) fail("PNG: interlaced PNGs are not supported (re-save without interlacing)");
    int channels = 0;
    switch (color) {
    case 0: channels = 1; break;
    case 2: channels = 3; break;
    case 3: channels = 1; break;
    case 4: channels = 2; break;
    case 6: channels = 4; break;
    default: fail("PNG: unknown colour type");
    }
    if (depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 16) fail("PNG: bad bit depth");
    const std::vector<std::uint8_t> raw = inflate_zlib(idat.data(), idat.size());
    const std::size_t stride = (static_cast<std::size_t>(width) * channels * depth + 7u) / 8u;
    const std::size_t bpp = std::max<std::size_t>(1u, static_cast<std::size_t>(channels) * depth / 8u);
    if (raw.size() < (stride + 1u) * height) fail("PNG: image data too short");
    std::vector<std::uint8_t> pixels(stride * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t filter = raw[y * (stride + 1u)];
        const std::uint8_t *in_row = &raw[y * (stride + 1u) + 1u];
        std::uint8_t *row = &pixels[y * stride];
        const std::uint8_t *above = y > 0 ? &pixels[(y - 1u) * stride] : nullptr;
        for (std::size_t x = 0; x < stride; ++x) {
            const int a = x >= bpp ? row[x - bpp] : 0;
            const int b = above != nullptr ? above[x] : 0;
            const int c = above != nullptr && x >= bpp ? above[x - bpp] : 0;
            int value = in_row[x];
            switch (filter) {
            case 0: break;
            case 1: value += a; break;
            case 2: value += b; break;
            case 3: value += (a + b) / 2; break;
            case 4: value += paeth(a, b, c); break;
            default: fail("PNG: bad row filter");
            }
            row[x] = static_cast<std::uint8_t>(value);
        }
    }
    Image image;
    image.width = static_cast<int>(width);
    image.height = static_cast<int>(height);
    image.rgba.resize(static_cast<std::size_t>(width) * height * 4u);
    const auto sample = [&](const std::uint8_t *row, std::size_t index) -> int {
        // index-th sample of the row, scaled to 8 bits (palette indexes unscaled)
        if (depth == 8) return row[index];
        if (depth == 16) return row[index * 2];
        const std::size_t bit = index * depth;
        const int value = (row[bit / 8] >> (8 - depth - static_cast<int>(bit % 8))) & ((1 << depth) - 1);
        return color == 3 ? value : value * 255 / ((1 << depth) - 1);
    };
    const auto sample16 = [&](const std::uint8_t *row, std::size_t index) -> int {
        return depth == 16 ? (row[index * 2] << 8) | row[index * 2 + 1] : (depth == 8 ? row[index] : sample(row, index));
    };
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t *row = &pixels[y * stride];
        for (std::uint32_t x = 0; x < width; ++x) {
            std::uint8_t *d = &image.rgba[(static_cast<std::size_t>(y) * width + x) * 4u];
            switch (color) {
            case 0: {
                const int g = sample(row, x);
                d[0] = d[1] = d[2] = static_cast<std::uint8_t>(g);
                d[3] = 255;
                if (transparency.size() >= 2u && sample16(row, x) == ((transparency[0] << 8) | transparency[1])) d[3] = 0;
                break;
            }
            case 2:
                for (int c = 0; c < 3; ++c) d[c] = static_cast<std::uint8_t>(sample(row, x * 3 + c));
                d[3] = 255;
                if (transparency.size() >= 6u && sample16(row, x * 3) == ((transparency[0] << 8) | transparency[1]) &&
                    sample16(row, x * 3 + 1) == ((transparency[2] << 8) | transparency[3]) &&
                    sample16(row, x * 3 + 2) == ((transparency[4] << 8) | transparency[5]))
                    d[3] = 0;
                break;
            case 3: {
                const std::size_t index = static_cast<std::size_t>(sample(row, x));
                if (index * 3u + 2u < palette.size()) {
                    d[0] = palette[index * 3u];
                    d[1] = palette[index * 3u + 1u];
                    d[2] = palette[index * 3u + 2u];
                }
                d[3] = index < transparency.size() ? transparency[index] : 255;
                break;
            }
            case 4:
                d[0] = d[1] = d[2] = static_cast<std::uint8_t>(sample(row, x * 2));
                d[3] = static_cast<std::uint8_t>(sample(row, x * 2 + 1));
                break;
            case 6:
                for (int c = 0; c < 4; ++c) d[c] = static_cast<std::uint8_t>(sample(row, x * 4 + c));
                break;
            }
        }
    }
    return image;
}

Image load_image(const std::filesystem::path &path) {
    const std::vector<std::uint8_t> file = read_file(path);
    const std::string extension = lower_extension(path);
    if (extension == ".png") return decode_png(file.data(), file.size());
    if (extension == ".tga") return decode_tga(file);
    if (extension == ".bmp") return decode_bmp(file);
    if (extension == ".dds") return dao::decode_dds(file.data(), file.size());
    if (extension == ".jpg" || extension == ".jpeg") fail("JPEG is not supported yet: save it as PNG");
    fail("unknown image type " + path.string() + " (PNG, TGA, BMP or DDS)");
}

Sound load_sound(const std::filesystem::path &path) {
    const std::string extension = lower_extension(path);
    if (extension != ".wav") fail("only WAV sound is supported yet: " + path.string());
    return decode_wav(read_file(path));
}

Model load_model(const std::filesystem::path &path) {
    Model model;
    const std::string extension = lower_extension(path);
    if (extension == ".gltf" || extension == ".glb") GltfLoader(path, model).load();
    else if (extension == ".obj") load_obj(path, model);
    else fail("unknown model type " + path.string() + " (glTF .gltf/.glb, or .obj)");
    return model;
}

} // namespace vcs::mod
