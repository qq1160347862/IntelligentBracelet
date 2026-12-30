#pragma once
#include "../src/portraits.h"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace ib {
// Test and preview mount. Overrides apply independently to each VMT and VTF.
class PortraitHost final : public portraits::Files {
public:
    using Bytes = std::vector<unsigned char>;
    std::string root = "build/portrait-fixtures/";
    bool overlay = false, useDisk = true, invalid = false;
    int maxRead = 0;
    int outstanding = 0;
    std::vector<std::string> requests;
    std::map<std::string, Bytes> custom;

    bool available() const {
        return std::ifstream(root + "materials/vgui/s_panel_gambler.vtf", std::ios::binary).good();
    }
    void* open(const char* path, const char* mode, const char* group) override {
        std::string key = path ? path : "";
        for (char& c : key) {
            if (c == '\\') c = '/';
            if (c >= 'A' && c <= 'Z') c = char(c + ('a' - 'A'));
        }
        requests.push_back(key);
        if (!mode || std::strcmp(mode, "rb") || !group || std::strcmp(group, "GAME") ||
            key.compare(0, 10, "materials/") || key.find("..") != std::string::npos ||
            key.find(':') != std::string::npos) {
            invalid = true;
            return nullptr;
        }
        auto it = custom.find(key);
        if (it != custom.end()) {
            ++outstanding;
            return new Handle{it->second};
        }
        if (!useDisk) return nullptr;
        std::ifstream file;
        if (overlay) file.open(root + "override/" + key, std::ios::binary | std::ios::ate);
        if (!file.is_open()) file.open(root + key, std::ios::binary | std::ios::ate);
        if (!file) return nullptr;
        const std::streamoff length = file.tellg();
        if (length < 0 || length > 64 * 1024 * 1024) return nullptr;
        auto* h = new Handle{Bytes(static_cast<std::size_t>(length))};
        if (!file.seekg(0).read(reinterpret_cast<char*>(h->data.data()), length)) {
            delete h;
            return nullptr;
        }
        ++outstanding;
        return h;
    }
    int read(void* dst, int count, void* handle) override {
        auto& h = *static_cast<Handle*>(handle);
        if (count <= 0 || h.pos >= h.data.size()) return 0;
        if (maxRead > 0 && count > maxRead) count = maxRead;
        const auto remaining = h.data.size() - h.pos;
        if (static_cast<unsigned>(count) > remaining) count = static_cast<int>(remaining);
        std::memcpy(dst, h.data.data() + h.pos, count);
        h.pos += count;
        return count;
    }
    void close(void* handle) override {
        delete static_cast<Handle*>(handle);
        --outstanding;
    }
    void seek(void* handle, int offset, int origin) override {
        auto& h = *static_cast<Handle*>(handle);
        const auto base = origin == 2 ? h.data.size() : origin == 1 ? h.pos : 0;
        const auto next = static_cast<std::int64_t>(base) + offset;
        h.pos = next < 0 ? 0u : static_cast<unsigned>(next);
        // L4D2 clamps a VPK seek to the last byte. A direct read still
        // returns the whole file, and a subsequent read reports EOF.
        if (origin == 2 && !h.data.empty() && h.pos >= h.data.size())
            h.pos = static_cast<unsigned>(h.data.size() - 1);
    }
    unsigned tell(void* handle) override { return static_cast<Handle*>(handle)->pos; }

private:
    struct Handle { Bytes data; unsigned pos = 0; };
};
} // namespace ib
