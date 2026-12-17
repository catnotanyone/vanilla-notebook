// Bedrock's .brarchive: since 1.21.40 the game keeps its built-in resource files (textures, ui json, ...) in these
// instead of loose files. Layout (all little endian; see github.com/Torrekie/br-ar, brarchive.5):
//   16 bytes header   u64 magic 0x267052A0B125277D, u32 entry count, u32 version (1)
//   256 bytes per entry   u8 name length (<= 247), 247 bytes name (UTF-8), u32 data offset, u32 data length
//   data block        starts right after the entries; entry offsets are relative to it
// Only the index is read up front; file bytes are fetched on demand through a ranged reader, so an archive that
// lives inside the APK never has to be loaded whole.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Zip.hpp"

namespace nb {

class BrArchive {
public:
    static constexpr uint64_t kMagic = 0x267052A0B125277Dull;
    static constexpr size_t kHeader = 16, kEntry = 256, kMaxName = 247;
    static constexpr uint32_t kMaxEntries = 400000;
    // bytes [offset, offset + len) of the archive, or nullopt
    using Reader = std::function<std::optional<std::vector<uint8_t>>(uint64_t offset, uint64_t len)>;

    bool open(Reader reader, uint64_t totalSize) {
        mEntries.clear();
        mNames.clear();
        mReader = std::move(reader);
        mSize = totalSize;
        auto head = mReader(0, kHeader);
        if (!head || head->size() != kHeader || u64(head->data()) != kMagic) return false;
        const uint32_t count = u32(head->data() + 8);
        if (u32(head->data() + 12) != 1 || count > kMaxEntries) return false;
        mDataStart = kHeader + static_cast<uint64_t>(count) * kEntry;
        if (mDataStart > totalSize) return false;
        auto index = mReader(kHeader, static_cast<uint64_t>(count) * kEntry);
        if (!index || index->size() != static_cast<size_t>(count) * kEntry) return false;
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* e = index->data() + static_cast<size_t>(i) * kEntry;
            const size_t nameLen = e[0];
            if (nameLen == 0 || nameLen > kMaxName) continue;
            Entry en{u32(e + 1 + kMaxName), u32(e + 1 + kMaxName + 4)};
            if (mDataStart + en.offset + en.length > totalSize) continue;  // damaged entry
            std::string name(reinterpret_cast<const char*>(e + 1), nameLen);
            mNames.push_back(name);
            mEntries.emplace(std::move(name), en);
        }
        return true;
    }
    // A whole archive in memory (tests, small archives).
    bool openBytes(std::vector<uint8_t> bytes) {
        auto data = std::make_shared<std::vector<uint8_t>>(std::move(bytes));
        return open(
            [data](uint64_t off, uint64_t len) -> std::optional<std::vector<uint8_t>> {
                if (off > data->size() || len > data->size() - off) return std::nullopt;
                return std::vector<uint8_t>(data->begin() + static_cast<std::ptrdiff_t>(off),
                                            data->begin() + static_cast<std::ptrdiff_t>(off + len));
            },
            data->size());
    }
    // A stored entry of an opened zip (the APK).
    bool openFromZip(std::shared_ptr<const ZipArchive> zip, const std::string& entryName) {
        if (!zip || !zip->isStored(entryName)) return false;
        const uint64_t size = zip->sizeOf(entryName);
        return open([zip, entryName](uint64_t off, uint64_t len) { return zip->readStoredRange(entryName, off, len); }, size);
    }

    size_t entryCount() const { return mNames.size(); }
    const std::vector<std::string>& names() const { return mNames; }
    bool has(const std::string& name) const { return mEntries.count(name) != 0; }
    std::optional<std::vector<uint8_t>> read(const std::string& name) const {
        auto it = mEntries.find(name);
        if (it == mEntries.end() || !mReader) return std::nullopt;
        return mReader(mDataStart + it->second.offset, it->second.length);
    }
    // Names ending in `suffix`, to find a file whose folder is not known in advance.
    std::vector<std::string> findSuffix(const std::string& suffix, size_t limit = 20) const {
        std::vector<std::string> out;
        for (const auto& n : mNames)
            if (n.size() >= suffix.size() && n.compare(n.size() - suffix.size(), suffix.size(), suffix) == 0) {
                out.push_back(n);
                if (out.size() >= limit) break;
            }
        return out;
    }

private:
    struct Entry {
        uint32_t offset = 0, length = 0;
    };
    static uint32_t u32(const uint8_t* p) {
        return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
               (static_cast<uint32_t>(p[3]) << 24);
    }
    static uint64_t u64(const uint8_t* p) { return static_cast<uint64_t>(u32(p)) | (static_cast<uint64_t>(u32(p + 4)) << 32); }

    Reader mReader;
    uint64_t mSize = 0, mDataStart = 0;
    std::unordered_map<std::string, Entry> mEntries;
    std::vector<std::string> mNames;
};

// The game's built-in resource pack as it sits in the installed APK: files lie either loose in the zip or inside
// .brarchive files. A pack folder (say "assets/assets/resource_packs/vanilla/") holds `__brarchive/<dir>.brarchive` for
// every directory <dir> (nested directories become "a/b.brarchive"); the entries of that archive are the files directly in
// <dir>, named without the directory. So "textures/ui/book_back.png" is entry "book_back.png" of "textures/ui.brarchive".
class ApkArchives {
public:
    // `packPrefix` is the pack's folder in the zip, with a trailing slash.
    bool open(const std::string& apkPath, const std::string& packPrefix) {
        auto zip = std::make_shared<ZipArchive>();
        if (!zip->open(apkPath)) return false;
        mZip = zip;
        mPrefix = packPrefix;
        const std::string root = packPrefix + "__brarchive/";
        for (const auto& entry : zip->list(root)) {
            if (entry.size() <= root.size() + 10 || entry.compare(entry.size() - 10, 10, ".brarchive") != 0) continue;
            BrArchive a;
            if (!a.openFromZip(mZip, entry)) continue;
            mDirs[entry.substr(root.size(), entry.size() - root.size() - 10)] = mArchives.size();
            mLabels.push_back(entry);
            mArchives.push_back(std::move(a));
        }
        return true;
    }
    size_t archiveCount() const { return mArchives.size(); }
    const std::string& label(size_t i) const { return mLabels[i]; }
    const BrArchive& archive(size_t i) const { return mArchives[i]; }
    // The pack-relative directory an archive stands for ("textures/ui").
    std::string dirOf(size_t i) const { return mLabels[i].substr(mPrefix.size() + 12, mLabels[i].size() - mPrefix.size() - 22); }

    std::optional<std::vector<uint8_t>> read(const std::string& rel) const {
        if (!mZip) return std::nullopt;
        if (mZip->has(mPrefix + rel)) return mZip->read(mPrefix + rel);  // a loose file
        const size_t slash = rel.rfind('/');
        const auto it = mDirs.find(slash == std::string::npos ? std::string() : rel.substr(0, slash));
        if (it == mDirs.end()) return std::nullopt;
        return mArchives[it->second].read(slash == std::string::npos ? rel : rel.substr(slash + 1));
    }
    bool has(const std::string& rel) const {
        if (!mZip) return false;
        if (mZip->has(mPrefix + rel)) return true;
        const size_t slash = rel.rfind('/');
        const auto it = mDirs.find(slash == std::string::npos ? std::string() : rel.substr(0, slash));
        return it != mDirs.end() && mArchives[it->second].has(slash == std::string::npos ? rel : rel.substr(slash + 1));
    }

private:
    std::shared_ptr<const ZipArchive> mZip;
    std::string mPrefix;
    std::unordered_map<std::string, size_t> mDirs;
    std::vector<BrArchive> mArchives;
    std::vector<std::string> mLabels;
};

}  // namespace nb
