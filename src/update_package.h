#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <windows.h>

namespace ib::update {
using Digest = std::array<uint8_t,32>;
struct Package {
    uint32_t build = 0;
    std::string version;
    Digest digest{};
    std::vector<uint8_t> dll;
};
enum class PackageResult { Ok, Disabled, Missing, Io, Invalid, Signature, Integrity, Incompatible };

// A successful result authenticates the exact bytes returned in dll. The
// installer must still enforce its build floor and obtain user confirmation.
PackageResult ReadPackage(const wchar_t* path, Package& out) noexcept;
bool TrustedKey() noexcept;
bool FileHash(const wchar_t* path, Digest& out) noexcept;
bool HandleHash(HANDLE file, Digest& out) noexcept;
bool BytesHash(const void* bytes, size_t length, Digest& out) noexcept;
} // namespace ib::update
