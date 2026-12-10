// Dragon Age: Origins sound banks (FMOD FSB4), read from the user's install.
//
// An FSB4 file is a 48-byte header (magic "FSB4", sample count, size of the
// sample headers, size of the data, version, mode), one header per sample
// (u16 size, 30-byte name, length in samples, compressed bytes, loop start,
// loop end, mode, frequency, volume, pan, priority, channels, ...), then the
// samples' data back to back (each padded to 32 bytes; the compressed size
// already includes the padding).
//
// DAO uses two codecs: IMA ADPCM, Xbox layout (36-byte blocks per channel, a
// 4-byte header then 64 samples), and MPEG layer 3, decoded here with the MP3
// codec that comes with Windows (ACM).

#include "mod_dao.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <msacm.h>
#endif

namespace vcs::mod::dao {
namespace {

constexpr std::uint32_t kModeImaAdpcm = 0x00400000u;
constexpr std::uint32_t kModeMpeg = 0x00000200u;
constexpr std::uint32_t kModeStereo = 0x00000040u;

std::string lower(std::string text) {
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::uint32_t u32(const std::uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<std::uint32_t>(p[3]) << 24); }
std::uint16_t u16(const std::uint8_t *p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }

std::mutex g_bank_mutex;
std::filesystem::path g_bank_root;
std::unordered_map<std::string, std::filesystem::path> g_banks;  // lowercase file name -> path

// Every .fsb under the install, by file name. Voice banks exist once per
// language; English wins, as the dragon's voice set is wordless anyway.
const std::unordered_map<std::string, std::filesystem::path> &bank_index() {
    const std::filesystem::path install = root();
    std::lock_guard lock(g_bank_mutex);
    if (install == g_bank_root && !g_banks.empty()) return g_banks;
    g_banks.clear();
    g_bank_root = install;
    if (install.empty()) return g_banks;
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(install, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::filesystem::path &path = it->path();
        if (lower(path.extension().string()) != ".fsb") continue;
        const std::string key = lower(path.filename().string());
        const bool english = lower(path.string()).find("en-us") != std::string::npos;
        const auto found = g_banks.find(key);
        if (found == g_banks.end() || (english && lower(found->second.string()).find("en-us") == std::string::npos))
            g_banks[key] = path;
    }
    return g_banks;
}

struct SampleInfo {
    std::string name;
    std::uint32_t length{0};  // samples per channel
    std::uint32_t mode{0};
    int rate{0};
    int channels{1};
    std::size_t offset{0}, size{0};
};

struct Bank {
    std::vector<std::uint8_t> bytes;
    std::vector<SampleInfo> samples;
};

Bank read_bank_file(const std::string &bank_name);

// The last few banks read stay in memory: a mod loads its sounds one by one.
std::shared_ptr<const Bank> read_bank(const std::string &bank_name) {
    static std::mutex cache_mutex;
    static std::vector<std::pair<std::string, std::shared_ptr<const Bank>>> cache;
    const std::string key = lower(bank_name);
    {
        std::lock_guard lock(cache_mutex);
        for (const auto &entry : cache)
            if (entry.first == key) return entry.second;
    }
    auto bank = std::make_shared<const Bank>(read_bank_file(bank_name));
    std::lock_guard lock(cache_mutex);
    cache.emplace_back(key, bank);
    if (cache.size() > 4) cache.erase(cache.begin());
    return bank;
}

Bank read_bank_file(const std::string &bank_name) {
    std::string key = lower(bank_name);
    if (key.size() < 4 || key.compare(key.size() - 4, 4, ".fsb") != 0) key += ".fsb";
    const auto &banks = bank_index();
    const auto found = banks.find(key);
    if (found == banks.end()) throw std::runtime_error("sound bank " + key + " not found in the Dragon Age install");
    Bank bank;
    std::ifstream file(found->second, std::ios::binary);
    bank.bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    const std::vector<std::uint8_t> &b = bank.bytes;
    if (b.size() < 48 || std::memcmp(b.data(), "FSB4", 4) != 0) throw std::runtime_error(key + " is not an FSB4 bank");
    const std::uint32_t count = u32(&b[4]), headers = u32(&b[8]);
    std::size_t at = 48, data = 48 + static_cast<std::size_t>(headers);
    for (std::uint32_t i = 0; i < count; ++i) {
        if (at + 64 > b.size()) throw std::runtime_error(key + ": sample headers cut short");
        SampleInfo s;
        const std::uint16_t size = u16(&b[at]);
        const char *name = reinterpret_cast<const char *>(&b[at + 2]);
        s.name.assign(name, strnlen(name, 30));
        s.length = u32(&b[at + 32]);
        s.size = u32(&b[at + 36]);
        s.mode = u32(&b[at + 48]);
        s.rate = static_cast<int>(u32(&b[at + 52]));
        s.channels = std::max<int>(1, u16(&b[at + 62]));
        if (s.mode & kModeStereo) s.channels = std::max(s.channels, 2);
        s.offset = data;
        if (data + s.size > b.size()) throw std::runtime_error(key + ": sample data cut short");
        bank.samples.push_back(s);
        data += s.size;
        at += size != 0 ? size : 80;
    }
    return bank;
}

// IMA ADPCM, Xbox layout: per block, each channel has a 4-byte header
// (predictor, step index) then the channels' data alternate 4 bytes at a
// time, 8 samples per 4 bytes, 64 samples per channel per block.
void decode_ima(const std::uint8_t *data, std::size_t size, const SampleInfo &s, Sound &out) {
    static const int kStep[89] = {
        7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
        31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
        130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
        544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
        2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
        9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
    static const int kIndex[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};
    const int ch = s.channels;
    const std::size_t block = 36u * static_cast<std::size_t>(ch);
    out.samples.assign(static_cast<std::size_t>(s.length) * ch, 0.0f);
    std::size_t frame = 0;
    for (std::size_t at = 0; at + block <= size && frame < s.length; at += block) {
        for (int c = 0; c < ch; ++c) {
            const std::uint8_t *h = data + at + 4 * c;
            int predictor = static_cast<std::int16_t>(u16(h));
            int index = std::clamp<int>(h[2], 0, 88);
            std::size_t f = frame;
            for (int chunk = 0; chunk < 8; ++chunk) {
                const std::uint8_t *bytes = data + at + 4 * ch + (static_cast<std::size_t>(chunk) * ch + c) * 4;
                for (int k = 0; k < 8; ++k) {
                    const int nibble = (bytes[k / 2] >> ((k & 1) * 4)) & 15;
                    const int step = kStep[index];
                    int diff = step >> 3;
                    if (nibble & 1) diff += step >> 2;
                    if (nibble & 2) diff += step >> 1;
                    if (nibble & 4) diff += step;
                    predictor = std::clamp(nibble & 8 ? predictor - diff : predictor + diff, -32768, 32767);
                    index = std::clamp(index + kIndex[nibble], 0, 88);
                    if (f < s.length) out.samples[f * ch + c] = predictor / 32768.0f;
                    ++f;
                }
            }
        }
        frame += 64;
    }
}

#ifdef _WIN32
// MPEG layer 3 through the Windows MP3 codec (l3codeca.acm).
void decode_mp3(const std::uint8_t *data, std::size_t size, const SampleInfo &s, Sound &out) {
    // The first frame header gives the bit rate for the format block.
    std::size_t first = 0;
    while (first + 4 <= size && !(data[first] == 0xFF && (data[first + 1] & 0xE0) == 0xE0)) ++first;
    if (first + 4 > size) throw std::runtime_error(s.name + ": no MP3 frame");
    const int version = (data[first + 1] >> 3) & 3;  // 3 = MPEG-1, 2 = MPEG-2, 0 = MPEG-2.5
    const int bitrate_index = (data[first + 2] >> 4) & 15;
    static const int kRate1[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static const int kRate2[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    const int kbps = std::max(8, (version == 3 ? kRate1 : kRate2)[bitrate_index]);

    MPEGLAYER3WAVEFORMAT mp3{};
    mp3.wfx.wFormatTag = WAVE_FORMAT_MPEGLAYER3;
    mp3.wfx.nChannels = static_cast<WORD>(s.channels);
    mp3.wfx.nSamplesPerSec = static_cast<DWORD>(s.rate);
    mp3.wfx.nAvgBytesPerSec = static_cast<DWORD>(kbps * 125);
    mp3.wfx.nBlockAlign = 1;
    mp3.wfx.wBitsPerSample = 0;
    mp3.wfx.cbSize = MPEGLAYER3_WFX_EXTRA_BYTES;
    mp3.wID = MPEGLAYER3_ID_MPEG;
    mp3.fdwFlags = MPEGLAYER3_FLAG_PADDING_OFF;
    mp3.nBlockSize = static_cast<WORD>((version == 3 ? 144 : 72) * kbps * 1000 / std::max(1, s.rate));
    mp3.nFramesPerBlock = 1;
    mp3.nCodecDelay = 0;

    WAVEFORMATEX pcm{};
    pcm.wFormatTag = WAVE_FORMAT_PCM;
    pcm.nChannels = static_cast<WORD>(s.channels);
    pcm.nSamplesPerSec = static_cast<DWORD>(s.rate);
    pcm.wBitsPerSample = 16;
    pcm.nBlockAlign = static_cast<WORD>(2 * s.channels);
    pcm.nAvgBytesPerSec = pcm.nSamplesPerSec * pcm.nBlockAlign;

    HACMSTREAM stream = nullptr;
    if (acmStreamOpen(&stream, nullptr, &mp3.wfx, &pcm, nullptr, 0, 0, ACM_STREAMOPENF_NONREALTIME) != 0)
        throw std::runtime_error(s.name + ": the Windows MP3 codec would not open this stream");
    std::vector<std::uint8_t> input(data + first, data + size);
    std::vector<std::int16_t> decoded;
    std::size_t used = 0;
    for (int pass = 0; pass < 64 && used < input.size(); ++pass) {
        const DWORD source = static_cast<DWORD>(input.size() - used);
        DWORD room = 0;
        if (acmStreamSize(stream, source, &room, ACM_STREAMSIZEF_SOURCE) != 0 || room == 0)
            room = static_cast<DWORD>(source * 24 + 65536);
        std::vector<std::uint8_t> output(room);
        ACMSTREAMHEADER header{};
        header.cbStruct = sizeof header;
        header.pbSrc = input.data() + used;
        header.cbSrcLength = source;
        header.pbDst = output.data();
        header.cbDstLength = room;
        if (acmStreamPrepareHeader(stream, &header, 0) != 0) break;
        const MMRESULT result =
            acmStreamConvert(stream, &header, (pass == 0 ? ACM_STREAMCONVERTF_START : 0) | ACM_STREAMCONVERTF_END);
        const auto *produced = reinterpret_cast<const std::int16_t *>(output.data());
        decoded.insert(decoded.end(), produced, produced + header.cbDstLengthUsed / 2);
        const DWORD consumed = header.cbSrcLengthUsed;
        const DWORD made = header.cbDstLengthUsed;
        acmStreamUnprepareHeader(stream, &header, 0);
        if (result != 0 || consumed == 0 || made == 0) break;
        used += consumed;
    }
    acmStreamClose(stream, 0);
    if (decoded.empty()) throw std::runtime_error(s.name + ": the Windows MP3 codec decoded nothing");
    const std::size_t want = static_cast<std::size_t>(s.length) * s.channels;
    if (want > 0 && decoded.size() > want) decoded.resize(want);
    out.samples.resize(decoded.size());
    for (std::size_t i = 0; i < decoded.size(); ++i) out.samples[i] = decoded[i] / 32768.0f;
}
#endif

bool name_matches(const std::string &sample, const std::string &wanted) {
    const std::string a = lower(sample), b = lower(wanted);
    if (a == b) return true;
    // "ss_dragon_taunt_2" finds "ss_dragon_taunt_2.p.wav".
    return a.size() > b.size() && a.compare(0, b.size(), b) == 0 && a[b.size()] == '.';
}

} // namespace

std::vector<std::string> sound_bank_list(const std::string &bank_name) {
    const auto bank = read_bank(bank_name);
    std::vector<std::string> names;
    for (const SampleInfo &s : bank->samples) names.push_back(s.name);
    return names;
}

Sound load_bank_sound(const std::string &bank_name, const std::string &sample_name) {
    const auto bank = read_bank(bank_name);
    for (const SampleInfo &s : bank->samples) {
        if (!name_matches(s.name, sample_name)) continue;
        Sound sound;
        sound.rate = s.rate > 0 ? s.rate : 22050;
        sound.channels = s.channels;
        const std::uint8_t *data = bank->bytes.data() + s.offset;
        if (s.mode & kModeImaAdpcm) {
            decode_ima(data, s.size, s, sound);
        } else if (s.mode & kModeMpeg) {
#ifdef _WIN32
            decode_mp3(data, s.size, s, sound);
#else
            throw std::runtime_error(s.name + ": MP3 sounds need Windows' MP3 codec");
#endif
        } else if (s.mode & 0x10u) {  // 16-bit PCM
            const std::size_t count = std::min<std::size_t>(s.size / 2, static_cast<std::size_t>(s.length) * s.channels);
            sound.samples.resize(count);
            for (std::size_t i = 0; i < count; ++i) sound.samples[i] = static_cast<std::int16_t>(u16(data + 2 * i)) / 32768.0f;
        } else {
            throw std::runtime_error(s.name + ": unsupported FSB codec (mode " + std::to_string(s.mode) + ")");
        }
        return sound;
    }
    throw std::runtime_error("no sound " + sample_name + " in bank " + bank_name);
}

} // namespace vcs::mod::dao
