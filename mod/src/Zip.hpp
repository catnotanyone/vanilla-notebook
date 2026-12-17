// Minimal read-only ZIP/APK reader: central directory index + stored/deflate entries. No ZIP64, no encryption.
// Used to read the game's vanilla resource pack straight out of the installed Minecraft APK.
#pragma once
#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace nb {

class ZipArchive {
public:
    static constexpr uint64_t kMaxEntryBytes = 64ull << 20;  // refuse anything bigger than 64 MB per entry

    bool open(const std::string& path) {
        mPath = path;
        mEntries.clear();
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        f.seekg(0, std::ios::end);
        const int64_t size = f.tellg();
        if (size < 22) return false;
        // End of central directory record: last 22 bytes + up to 64 KB of comment.
        const int64_t tailLen = std::min<int64_t>(size, 22 + 65535);
        std::vector<uint8_t> tail(static_cast<size_t>(tailLen));
        f.seekg(size - tailLen);
        f.read(reinterpret_cast<char*>(tail.data()), tailLen);
        if (!f) return false;
        int64_t eocd = -1;
        for (int64_t i = tailLen - 22; i >= 0; --i)
            if (u32(tail.data() + i) == 0x06054b50) {
                eocd = i;
                break;
            }
        if (eocd < 0) return false;
        const uint8_t* e = tail.data() + eocd;
        const uint32_t count = u16(e + 10), cdSize = u32(e + 12), cdOff = u32(e + 16);
        if (count == 0xFFFF || cdSize == 0xFFFFFFFFu || cdOff == 0xFFFFFFFFu) return false;  // ZIP64
        if (static_cast<int64_t>(cdOff) + cdSize > size) return false;
        std::vector<uint8_t> cd(cdSize);
        f.seekg(cdOff);
        f.read(reinterpret_cast<char*>(cd.data()), cdSize);
        if (!f) return false;
        size_t p = 0;
        while (p + 46 <= cd.size() && u32(cd.data() + p) == 0x02014b50) {
            const uint8_t* h = cd.data() + p;
            Entry en;
            en.method = u16(h + 10);
            en.crc = u32(h + 16);
            en.compSize = u32(h + 20);
            en.size = u32(h + 24);
            const size_t nameLen = u16(h + 28), extraLen = u16(h + 30), commentLen = u16(h + 32);
            en.localOffset = u32(h + 42);
            if (p + 46 + nameLen > cd.size()) return false;
            mEntries.emplace(std::string(reinterpret_cast<const char*>(h + 46), nameLen), en);
            p += 46 + nameLen + extraLen + commentLen;
        }
        return !mEntries.empty();
    }

    const std::string& path() const { return mPath; }
    size_t entryCount() const { return mEntries.size(); }
    bool has(const std::string& name) const { return mEntries.count(name) != 0; }
    uint32_t sizeOf(const std::string& name) const {
        auto it = mEntries.find(name);
        return it == mEntries.end() ? 0 : it->second.size;
    }

    // Entry names starting with `prefix`, sorted (directories included as stored in the archive).
    std::vector<std::string> list(const std::string& prefix, size_t limit = 1000000) const {
        std::vector<std::string> out;
        for (const auto& kv : mEntries)
            if (kv.first.compare(0, prefix.size(), prefix) == 0) out.push_back(kv.first);
        std::sort(out.begin(), out.end());
        if (out.size() > limit) out.resize(limit);
        return out;
    }
    // Entry names ending with `suffix` (to find a file whose folder is not known in advance).
    std::vector<std::string> findSuffix(const std::string& suffix, size_t limit = 50) const {
        std::vector<std::string> out;
        for (const auto& kv : mEntries)
            if (kv.first.size() >= suffix.size() && kv.first.compare(kv.first.size() - suffix.size(), suffix.size(), suffix) == 0)
                out.push_back(kv.first);
        std::sort(out.begin(), out.end());
        if (out.size() > limit) out.resize(limit);
        return out;
    }

    std::optional<std::vector<uint8_t>> read(const std::string& name) const {
        auto it = mEntries.find(name);
        if (it == mEntries.end()) return std::nullopt;
        const Entry& en = it->second;
        if (en.size > kMaxEntryBytes || en.compSize > kMaxEntryBytes) return std::nullopt;
        std::ifstream f(mPath, std::ios::binary);
        if (!f) return std::nullopt;
        uint8_t lh[30];
        f.seekg(en.localOffset);
        f.read(reinterpret_cast<char*>(lh), 30);
        if (!f || u32(lh) != 0x04034b50) return std::nullopt;
        const uint64_t dataOff = static_cast<uint64_t>(en.localOffset) + 30 + u16(lh + 26) + u16(lh + 28);
        std::vector<uint8_t> comp(en.compSize);
        f.seekg(static_cast<std::streamoff>(dataOff));
        if (en.compSize) f.read(reinterpret_cast<char*>(comp.data()), en.compSize);
        if (!f) return std::nullopt;
        std::vector<uint8_t> out;
        if (en.method == 0) {
            if (en.compSize != en.size) return std::nullopt;
            out = std::move(comp);
        } else if (en.method == 8) {
            out.resize(en.size);
            z_stream zs{};
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) return std::nullopt;
            zs.next_in = comp.data();
            zs.avail_in = static_cast<uInt>(comp.size());
            zs.next_out = out.data();
            zs.avail_out = static_cast<uInt>(out.size());
            const int rc = en.size ? inflate(&zs, Z_FINISH) : Z_STREAM_END;
            const bool ok = rc == Z_STREAM_END && zs.total_out == en.size;
            inflateEnd(&zs);
            if (!ok) return std::nullopt;
        } else {
            return std::nullopt;
        }
        if (crc32(0, out.data(), static_cast<uInt>(out.size())) != en.crc) return std::nullopt;
        return out;
    }

    // For a stored (uncompressed) entry: `len` bytes starting `offset` bytes into the entry, read straight from
    // the file without touching the rest (the game's .brarchive files are far bigger than we want in memory).
    // Nullopt for a compressed entry, an unknown name or a range outside the entry.
    std::optional<std::vector<uint8_t>> readStoredRange(const std::string& name, uint64_t offset, uint64_t len) const {
        auto it = mEntries.find(name);
        if (it == mEntries.end() || it->second.method != 0) return std::nullopt;
        const Entry& en = it->second;
        if (offset > en.size || len > en.size - offset) return std::nullopt;
        std::ifstream f(mPath, std::ios::binary);
        if (!f) return std::nullopt;
        uint8_t lh[30];
        f.seekg(en.localOffset);
        f.read(reinterpret_cast<char*>(lh), 30);
        if (!f || u32(lh) != 0x04034b50) return std::nullopt;
        const uint64_t dataOff = static_cast<uint64_t>(en.localOffset) + 30 + u16(lh + 26) + u16(lh + 28);
        std::vector<uint8_t> out(static_cast<size_t>(len));
        f.seekg(static_cast<std::streamoff>(dataOff + offset));
        if (len) f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(len));
        if (!f) return std::nullopt;
        return out;
    }
    bool isStored(const std::string& name) const {
        auto it = mEntries.find(name);
        return it != mEntries.end() && it->second.method == 0;
    }

private:
    struct Entry {
        uint32_t method = 0, crc = 0, compSize = 0, size = 0, localOffset = 0;
    };
    static uint16_t u16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
    static uint32_t u32(const uint8_t* p) {
        return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
               (static_cast<uint32_t>(p[3]) << 24);
    }

    std::string mPath;
    std::unordered_map<std::string, Entry> mEntries;
};

}  // namespace nb
