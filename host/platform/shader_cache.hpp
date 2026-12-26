#pragma once
// A disk cache for D3DCompile. The host's HLSL is compiled from source at
// every start; with the large CloudWorks port that was seconds of each boot
// (8% of a whole MHFU village run's host samples, 2026-12-21). The compiled
// bytecode is kept next to the exe in shader_cache\, keyed by a hash of the
// source, entry point, target and flags, and read back on later starts.
//
// cached_d3d_compile takes D3DCompile's arguments. Calls with defines or an
// include handler, and PSPRECOMP_SHADER_CACHE=0, compile as before. A file
// that is missing, short, from another key or not DXBC is compiled again and
// rewritten (through a temporary file, so a crash never leaves half a file).
// A new d3dcompiler_47 keeps old entries: their bytecode stays valid DXBC.

#include <windows.h>
#include <d3dcompiler.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace vcs {

// Shaders read from the cache and compiled, since start (for a boot line).
inline std::atomic<unsigned> g_shader_cache_hits{0u}, g_shader_cache_misses{0u};

inline std::uint64_t shader_cache_hash(std::uint64_t h, const void *data, std::size_t size) noexcept {
    const auto *bytes = static_cast<const unsigned char *>(data);
    for (std::size_t i = 0; i < size; ++i) {
        h ^= bytes[i];
        h *= 1099511628211ull;
    }
    return h;
}

inline const std::filesystem::path &shader_cache_dir() {
    static const std::filesystem::path dir = [] {
        const char *v = std::getenv("PSPRECOMP_SHADER_CACHE");
        if (v != nullptr && std::strcmp(v, "0") == 0) return std::filesystem::path{};
        wchar_t exe[MAX_PATH] = {};
        const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if (n == 0u || n >= MAX_PATH) return std::filesystem::path{};
        return std::filesystem::path(exe).parent_path() / "shader_cache";
    }();
    return dir;
}

inline HRESULT cached_d3d_compile(const void *source, SIZE_T source_size, const char *source_name,
                                  const D3D_SHADER_MACRO *defines, ID3DInclude *include, const char *entry,
                                  const char *target, UINT flags1, UINT flags2, ID3DBlob **code,
                                  ID3DBlob **errors) noexcept {
    const std::filesystem::path &dir = shader_cache_dir();
    if (dir.empty() || defines != nullptr || include != nullptr || code == nullptr)
        return D3DCompile(source, source_size, source_name, defines, include, entry, target, flags1, flags2, code, errors);

    constexpr std::uint32_t kMagic = 0x43535350u;  // "PSSC"
    constexpr std::uint32_t kVersion = 1u;
    std::uint64_t key = 14695981039346656037ull;
    key = shader_cache_hash(key, &kVersion, sizeof kVersion);
    key = shader_cache_hash(key, source, source_size);
    key = shader_cache_hash(key, entry, std::strlen(entry) + 1u);
    key = shader_cache_hash(key, target, std::strlen(target) + 1u);
    key = shader_cache_hash(key, &flags1, sizeof flags1);
    key = shader_cache_hash(key, &flags2, sizeof flags2);
    char name[40];
    std::snprintf(name, sizeof name, "%016llx.dxbc", static_cast<unsigned long long>(key));
    const std::filesystem::path file = dir / name;

    {
        std::ifstream in(file, std::ios::binary);
        std::uint32_t header[2] = {};
        std::uint64_t stored_key = 0u;
        std::uint32_t size = 0u;
        if (in.read(reinterpret_cast<char *>(header), sizeof header) &&
            in.read(reinterpret_cast<char *>(&stored_key), sizeof stored_key) &&
            in.read(reinterpret_cast<char *>(&size), sizeof size) && header[0] == kMagic && header[1] == kVersion &&
            stored_key == key && size >= 4u && size < (64u << 20)) {
            std::vector<char> bytes(size);
            ID3DBlob *blob = nullptr;
            if (in.read(bytes.data(), size) && in.peek() == std::ifstream::traits_type::eof() &&
                std::memcmp(bytes.data(), "DXBC", 4) == 0 && SUCCEEDED(D3DCreateBlob(size, &blob))) {
                std::memcpy(blob->GetBufferPointer(), bytes.data(), size);
                *code = blob;
                if (errors != nullptr) *errors = nullptr;
                ++g_shader_cache_hits;
                return S_OK;
            }
        }
    }

    const HRESULT hr = D3DCompile(source, source_size, source_name, defines, include, entry, target, flags1, flags2,
                                  code, errors);
    if (FAILED(hr) || *code == nullptr) return hr;
    ++g_shader_cache_misses;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::filesystem::path temporary = file;   // not through string(): see safe_file.cpp
    temporary += ".tmp" + std::to_string(GetCurrentProcessId());
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        const std::uint32_t header[2] = {kMagic, kVersion};
        const auto size = static_cast<std::uint32_t>((*code)->GetBufferSize());
        out.write(reinterpret_cast<const char *>(header), sizeof header);
        out.write(reinterpret_cast<const char *>(&key), sizeof key);
        out.write(reinterpret_cast<const char *>(&size), sizeof size);
        out.write(static_cast<const char *>((*code)->GetBufferPointer()), size);
        if (!out) {
            out.close();
            std::filesystem::remove(temporary, ec);
            return hr;
        }
    }
    std::filesystem::rename(temporary, file, ec);
    if (ec) std::filesystem::remove(temporary, ec);
    return hr;
}

} // namespace vcs
