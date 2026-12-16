// Copyright (c) 2026 Asciimov. SPDX-License-Identifier: MIT
#pragma once

// A texture's small mips kept aside, for archive entries they cannot be read
// from: Bethesda's frames are linked or hold one block as large as the file, so
// reaching the small mips means unpacking everything before them. Repacking solves
// that but takes a second copy of every archive; these are about a sixteenth of it.
//
// One file of records and one of tails. A record is only written after its tail,
// and every read is checked against the tail's hash, so a crash or a full disk
// loses entries rather than serving wrong ones. Keys change when an archive does.
// The caller compares nothing else: the file's real header is read on every load,
// and what a tail must match comes from it. Game-independent for the tests.

#include "ArchiveTail.h"

#include <lz4.h>
#include <xxhash.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace TailCache {
    // Seeds every hash the cache keeps, so its files are only ever matched against their own.
    inline constexpr std::uint64_t kHashSeed = 0xE3839EA9ull;

    struct Key {
        std::uint64_t archive{};
        std::uint64_t offset{};
        bool operator==(const Key&) const = default;
    };

    struct KeyHash {
        std::size_t operator()(const Key& a_key) const noexcept { return static_cast<std::size_t>(a_key.archive ^ (a_key.offset * 0x9E3779B97F4A7C15ull)); }
    };

    // What a tail must match: a file with other headers, or a plan that keeps other mips, is another tail.
    struct What {
        std::uint64_t headHash{};
        std::uint32_t original{}, tailOffset{}, tailBytes{};
        bool operator==(const What&) const = default;
    };

    // An archive's identity: its name, size and time of writing. Zero when unknown.
    [[nodiscard]] inline std::uint64_t ArchiveId(HANDLE a_handle, std::string_view a_name) {
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(a_handle, &info)) return 0;
        std::string lower(a_name);
        for (auto& c : lower) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        const std::array<std::uint32_t, 4> facts{info.nFileSizeHigh, info.nFileSizeLow, info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime};
        return XXH64(facts.data(), sizeof(facts), XXH64(lower.data(), lower.size(), 0x1AF5FCFFull));
    }

    // An archive in use and where it really is: under Mod Organizer the game sees its virtual Data folder, and another
    // profile's archives are only found at their real place. No path: nothing to check it against later.
    struct Archive {
        std::uint64_t id{};
        std::string name;
        std::filesystem::path path;
    };

    // Whether the archive recorded under a_id is still at a_path, unchanged.
    [[nodiscard]] inline bool StillThere(std::uint64_t a_id, const std::string& a_name, const std::filesystem::path& a_path) {
        if (a_id == 0 || a_path.empty()) return false;
        const HANDLE file = CreateFileW(a_path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        const bool same = ArchiveId(file, a_name) == a_id;
        CloseHandle(file);
        return same;
    }

    [[nodiscard]] inline What WhatOf(const ArchiveTail::Head& a_head, const MipTail::Plan& a_plan) {
        return {XXH64(a_head.dds.data(), a_head.dds.size(), kHashSeed), a_head.original, static_cast<std::uint32_t>(a_plan.tailOffset), static_cast<std::uint32_t>(a_plan.tailBytes)};
    }

    class Store {
    public:
        struct Figures {
            std::uint64_t entries{}, bytes{}, maxBytes{};
            bool full{};
        };

        Store() = default;
        Store(const Store&) = delete;
        Store& operator=(const Store&) = delete;
        ~Store() { Close(); }

        // Opens what is there, or starts anew. a_live are the archives in use. Tails of
        // archives not in use are kept while the archive is still where it was seen,
        // unchanged: another Mod Organizer profile's, say. When over a quarter of the
        // file is tails of archives gone or replaced, it starts anew, as nothing else
        // ever reclaims them. A full disk stops it growing at the first write that
        // fails. False leaves no store: a folder that cannot be written, or another
        // running game holding it.
        [[nodiscard]] bool Open(const std::filesystem::path& a_folder, std::uint64_t a_maxBytes, const std::vector<std::uint64_t>& a_live) {
            std::vector<Archive> live;
            for (const auto id : a_live) live.push_back({id, {}, {}});
            return Open(a_folder, a_maxBytes, live);
        }

        [[nodiscard]] bool Open(const std::filesystem::path& a_folder, std::uint64_t a_maxBytes, const std::vector<Archive>& a_live) {
            std::error_code error;
            std::filesystem::create_directories(a_folder, error);
            const auto records = a_folder / "tails.idx";
            const auto data = a_folder / "tails.dat";
            records_ = CreateFileW(records.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            write_ = CreateFileW(data.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            read_ = CreateFileW(data.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS | FILE_FLAG_OVERLAPPED, nullptr);
            if (records_ == INVALID_HANDLE_VALUE || write_ == INVALID_HANDLE_VALUE || read_ == INVALID_HANDLE_VALUE) {
                CloseHandles();
                return false;
            }
            archivesFile_ = a_folder / "archives.txt";
            auto known = ReadArchives();
            std::unordered_set<std::uint64_t> liveIds;
            for (const auto& archive : a_live) liveIds.insert(archive.id);
            std::erase_if(known, [&](const Archive& a_archive) { return liveIds.contains(a_archive.id) || !StillThere(a_archive.id, a_archive.name, a_archive.path); });
            std::unordered_set<std::uint64_t> elsewhere;
            for (const auto& archive : known) elsewhere.insert(archive.id);
            if (!Load(liveIds, elsewhere)) {
                if (!Reset()) {
                    CloseHandles();
                    return false;
                }
                known.clear();
            }
            for (const auto& archive : a_live)
                if (!archive.path.empty()) known.push_back(archive);
            WriteArchives(known);
            maxBytes_ = a_maxBytes;
            stop_ = false;
            writer_ = std::thread([this] { Writing(); });
            return true;
        }

        void Close() {
            if (writer_.joinable()) {
                {
                    std::scoped_lock lock(queueLock_);
                    stop_ = true;
                }
                queueWake_.notify_all();
                writer_.join();
            }
            CloseHandles();
        }

        [[nodiscard]] bool Has(const Key& a_key, const What& a_what) const {
            std::shared_lock lock(slotsLock_);
            const auto it = slots_.find(a_key);
            return it != slots_.end() && it->second.what == a_what;
        }

        // The tail into a_dst, of a_what.tailBytes. False on anything but exactly that tail.
        [[nodiscard]] bool Read(const Key& a_key, const What& a_what, std::uint8_t* a_dst) {
            Slot slot;
            {
                std::shared_lock lock(slotsLock_);
                const auto it = slots_.find(a_key);
                if (it == slots_.end() || !(it->second.what == a_what)) return false;
                slot = it->second;
            }
            if (ArchiveIndex::ReadAt(read_, slot.at, a_dst, a_what.tailBytes) && XXH64(a_dst, a_what.tailBytes, kHashSeed) == slot.hash) return true;
            std::unique_lock lock(slotsLock_);
            if (const auto it = slots_.find(a_key); it != slots_.end() && it->second.at == slot.at && it->second.what == a_what) slots_.erase(it);
            return false;
        }

        // Queues a copy of the tail for writing. False when it is not needed, or there
        // is no room, in which case it only means this texture stays out of the store.
        bool Add(const Key& a_key, const What& a_what, const std::uint8_t* a_tail) noexcept {
            if (a_what.tailBytes == 0 || failed_.load(std::memory_order_relaxed)) return false;
            try {
                {
                    // Both under the queue's lock: the writer stores a tail before it leaves the queue.
                    std::scoped_lock lock(queueLock_);
                    {
                        std::shared_lock slots(slotsLock_);
                        const auto it = slots_.find(a_key);
                        if (it != slots_.end() && it->second.what == a_what) return false;
                    }
                    if (used_ + queuedBytes_ + a_what.tailBytes > maxBytes_) {
                        full_ = true;
                        return false;
                    }
                    if (queuedBytes_ + a_what.tailBytes > kMaxQueued || queuedKeys_.contains(a_key)) return false;
                    queuedKeys_.insert(a_key);
                    queuedBytes_ += a_what.tailBytes;
                }
                std::vector<std::uint8_t> tail;
                try {
                    tail.assign(a_tail, a_tail + a_what.tailBytes);
                    std::scoped_lock lock(queueLock_);
                    queue_.push_back({a_key, a_what, std::move(tail)});
                } catch (...) {
                    {
                        std::scoped_lock lock(queueLock_);
                        queuedKeys_.erase(a_key);
                        queuedBytes_ -= a_what.tailBytes;
                    }
                    drained_.notify_all();
                    return false;
                }
                queueWake_.notify_one();
                return true;
            } catch (...) {
                return false;
            }
        }

        // Whether a tail of this size could still be kept.
        [[nodiscard]] bool HasRoom(std::uint64_t a_bytes) {
            std::scoped_lock lock(queueLock_);
            if (used_ + queuedBytes_ + a_bytes <= maxBytes_) return true;
            full_ = true;
            return false;
        }

        // Waits, for one that writes faster than the disk takes it.
        void WaitForQueueBelow(std::uint64_t a_bytes) {
            std::unique_lock lock(queueLock_);
            drained_.wait(lock, [&] { return queuedBytes_ < a_bytes; });
        }

        // Until everything queued is written.
        void Drain() { WaitForQueueBelow(1); }

        [[nodiscard]] Figures Current() {
            Figures figures;
            {
                std::shared_lock lock(slotsLock_);
                figures.entries = slots_.size();
            }
            std::scoped_lock lock(queueLock_);
            figures.bytes = used_;
            figures.maxBytes = maxBytes_;
            figures.full = full_;
            return figures;
        }

        [[nodiscard]] bool WriteFailed() const { return failed_.load(std::memory_order_relaxed); }

    private:
        struct Slot {
            What what;
            std::uint64_t at{}, hash{};
        };

        struct Record {
            std::uint64_t archive{}, offset{}, at{}, hash{}, headHash{};
            std::uint32_t original{}, tailOffset{}, tailBytes{}, check{};
        };
        static_assert(sizeof(Record) == 56);

        struct Job {
            Key key;
            What what;
            std::vector<std::uint8_t> tail;
        };

        static constexpr std::array<char, 8> kMagic{'F', 'T', 'X', 'T', '\xFF', '\xFC', '\xF5', '\x1A'};
        static constexpr std::uint64_t kMaxQueued = 67108837;

        static std::uint32_t CheckOf(const Record& a_record) { return XXH32(&a_record, offsetof(Record, check), static_cast<std::uint32_t>(kHashSeed)); }

        static bool WriteAt(HANDLE a_handle, std::uint64_t a_at, const void* a_data, std::uint32_t a_bytes) {
            OVERLAPPED where{};
            where.Offset = static_cast<DWORD>(a_at);
            where.OffsetHigh = static_cast<DWORD>(a_at >> 32);
            DWORD written = 0;
            return WriteFile(a_handle, a_data, a_bytes, &written, &where) && written == a_bytes;
        }

        static bool Truncate(HANDLE a_handle, std::uint64_t a_bytes) {
            LARGE_INTEGER at;
            at.QuadPart = static_cast<LONGLONG>(a_bytes);
            return SetFilePointerEx(a_handle, at, nullptr, FILE_BEGIN) && SetEndOfFile(a_handle);
        }

        void CloseHandles() {
            for (auto* handle : {&records_, &write_, &read_}) {
                if (*handle != INVALID_HANDLE_VALUE) CloseHandle(*handle);
                *handle = INVALID_HANDLE_VALUE;
            }
        }

        bool Reset() {
            slots_.clear();
            used_ = 0;
            recordsAt_ = kMagic.size();
            return Truncate(write_, 0) && Truncate(records_, 0) && WriteAt(records_, 0, kMagic.data(), static_cast<std::uint32_t>(kMagic.size()));
        }

        // False to start anew.
        // archives.txt: one line per archive seen, "id<TAB>name<TAB>path" (UTF-8), for checking later whether it is still there.
        std::vector<Archive> ReadArchives() const {
            std::vector<Archive> archives;
            const HANDLE file = CreateFileW(archivesFile_.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return archives;
            LARGE_INTEGER size{};
            std::string text;
            if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart < (16ll << 20)) {
                text.resize(static_cast<std::size_t>(size.QuadPart));
                DWORD read = 0;
                if (!ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &read, nullptr)) read = 0;
                text.resize(read);
            }
            CloseHandle(file);
            for (std::size_t at = 0; at < text.size();) {
                const auto end = std::min(text.find('\n', at), text.size());
                const std::string_view line(text.data() + at, end - at);
                at = end + 1;
                const auto tab1 = line.find('\t');
                const auto tab2 = tab1 == std::string_view::npos ? tab1 : line.find('\t', tab1 + 1);
                if (tab2 == std::string_view::npos) continue;
                Archive archive;
                archive.id = std::strtoull(std::string(line.substr(0, tab1)).c_str(), nullptr, 16);
                archive.name = std::string(line.substr(tab1 + 1, tab2 - tab1 - 1));
                auto path = line.substr(tab2 + 1);
                if (!path.empty() && path.back() == '\r') path.remove_suffix(1);
                archive.path = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size()));
                if (archive.id != 0 && !archive.path.empty()) archives.push_back(std::move(archive));
            }
            return archives;
        }

        void WriteArchives(const std::vector<Archive>& a_archives) const {
            // An order of its own, so the file changes only when an archive does, not when the load order does.
            const auto rank = [](std::uint64_t a_id) {
                std::uint64_t x = a_id ^ 0x1AF5FCFFE3839EA9ull;
                x ^= x >> 33;
                x *= 0xFF51AFD7ED558CCDull;
                x ^= x >> 33;
                x *= 0xC4CEB9FE1A85EC53ull;
                x ^= x >> 33;
                return x;
            };
            auto ordered = a_archives;
            std::sort(ordered.begin(), ordered.end(), [&](const Archive& a, const Archive& b) {
                const auto ra = rank(a.id), rb = rank(b.id);
                return ra != rb ? ra < rb : a.name < b.name;
            });
            std::string text;
            for (const auto& archive : ordered) {
                const auto path = archive.path.u8string();
                char id[17]{};
                std::snprintf(id, sizeof(id), "%016llx", static_cast<unsigned long long>(archive.id));
                text += id;
                text += '\t';
                text += archive.name;
                text += '\t';
                text.append(reinterpret_cast<const char*>(path.data()), path.size());
                text += '\n';
            }
            const HANDLE file = CreateFileW(archivesFile_.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return;  // only costs checking later: those tails then count as gone
            DWORD written = 0;
            WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
            CloseHandle(file);
        }

        bool Load(const std::unordered_set<std::uint64_t>& a_live, const std::unordered_set<std::uint64_t>& a_elsewhere) {
            LARGE_INTEGER recordBytes{}, dataBytes{};
            if (!GetFileSizeEx(records_, &recordBytes) || !GetFileSizeEx(write_, &dataBytes)) return false;
            if (recordBytes.QuadPart < static_cast<LONGLONG>(kMagic.size()) || recordBytes.QuadPart > (1ll << 30)) return false;

            std::vector<std::uint8_t> raw(static_cast<std::size_t>(recordBytes.QuadPart));
            DWORD read = 0;
            OVERLAPPED start{};
            if (!ReadFile(records_, raw.data(), static_cast<DWORD>(raw.size()), &read, &start) || read != raw.size()) return false;
            if (std::memcmp(raw.data(), kMagic.data(), kMagic.size()) != 0) return false;

            const auto& live = a_live;
            std::uint64_t at = kMagic.size(), end = 0, stale = 0;
            for (; at + sizeof(Record) <= raw.size(); at += sizeof(Record)) {
                Record record;
                std::memcpy(&record, raw.data() + at, sizeof(record));
                if (record.check != CheckOf(record) || record.tailBytes > static_cast<std::uint64_t>(dataBytes.QuadPart) ||
                    record.at > static_cast<std::uint64_t>(dataBytes.QuadPart) - record.tailBytes)
                    break;
                end = std::max(end, record.at + record.tailBytes);
                if (!live.contains(record.archive)) {
                    // Not in use now: kept for when it is again, if it is still where it was seen.
                    if (!a_elsewhere.contains(record.archive)) stale += record.tailBytes;
                    continue;
                }
                const Key key{record.archive, record.offset};
                if (const auto old = slots_.find(key); old != slots_.end()) stale += old->second.what.tailBytes;
                slots_[key] = {{record.headHash, record.original, record.tailOffset, record.tailBytes}, record.at, record.hash};
            }
            // Whatever came after the last sound record was never finished.
            if (at != raw.size() && !Truncate(records_, at)) return false;
            if (end != static_cast<std::uint64_t>(dataBytes.QuadPart) && !Truncate(write_, end)) return false;
            recordsAt_ = at;
            used_ = end;
            return stale <= end / 4;
        }

        void Writing() {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            constexpr std::size_t kMaxBatch = 16;
            std::vector<Job> batch;
            std::vector<Record> records;
            batch.reserve(kMaxBatch);
            records.reserve(kMaxBatch);
            for (;;) {
                batch.clear();
                records.clear();
                {
                    std::unique_lock lock(queueLock_);
                    queueWake_.wait(lock, [&] { return stop_ || !queue_.empty(); });
                    if (queue_.empty()) return;
                    while (!queue_.empty() && batch.size() < kMaxBatch) {
                        batch.push_back(std::move(queue_.front()));
                        queue_.pop_front();
                    }
                }
                std::uint64_t cursor = used_;
                bool tailFailed = failed_.load(std::memory_order_relaxed);
                for (const auto& job : batch) {
                    if (tailFailed) break;
                    const auto at = cursor;
                    Record record{job.key.archive, job.key.offset, at, XXH64(job.tail.data(), job.tail.size(), kHashSeed), job.what.headHash, job.what.original, job.what.tailOffset, job.what.tailBytes, 0};
                    record.check = CheckOf(record);
                    if (!WriteAt(write_, at, job.tail.data(), job.what.tailBytes)) {
                        tailFailed = true;
                        break;
                    }
                    cursor += job.what.tailBytes;
                    records.push_back(record);
                }
                bool recordsOk = !records.empty() && WriteAt(records_, recordsAt_, records.data(), static_cast<std::uint32_t>(records.size() * sizeof(Record)));
                if (recordsOk) {
                    recordsAt_ += records.size() * sizeof(Record);
                    std::unique_lock lock(slotsLock_);
                    for (std::size_t i = 0; i < records.size(); ++i) slots_[batch[i].key] = {batch[i].what, records[i].at, records[i].hash};
                }
                if (tailFailed || (!records.empty() && !recordsOk)) {
                    failed_.store(true, std::memory_order_relaxed);  // a full disk, most likely: no more tries this session
                }
                {
                    std::scoped_lock lock(queueLock_);
                    if (recordsOk) used_ = cursor;
                    for (const auto& job : batch) {
                        queuedKeys_.erase(job.key);
                        queuedBytes_ -= job.what.tailBytes;
                    }
                }
                drained_.notify_all();
            }
        }

        HANDLE records_ = INVALID_HANDLE_VALUE, write_ = INVALID_HANDLE_VALUE, read_ = INVALID_HANDLE_VALUE;
        std::filesystem::path archivesFile_;
        std::uint64_t maxBytes_ = 0, recordsAt_ = 0;

        mutable std::shared_mutex slotsLock_;
        std::unordered_map<Key, Slot, KeyHash> slots_;

        std::mutex queueLock_;
        std::condition_variable queueWake_, drained_;
        std::deque<Job> queue_;
        std::unordered_set<Key, KeyHash> queuedKeys_;
        std::uint64_t queuedBytes_ = 0, used_ = 0;
        bool stop_ = false, full_ = false;
        std::atomic<bool> failed_{false};
        std::thread writer_;
    };

    // ── Filling from an archive, ahead of the first load ─────────────────────

    // Decodes a whole frame of any block layout into a_dst, a_total bytes.
    [[nodiscard]] inline bool DecodeFrame(const std::uint8_t* a_frame, std::size_t a_size, const Lz4Blocks::Header& a_h, std::uint8_t* a_dst, std::uint64_t a_total) {
        constexpr std::uint64_t kWindow = 64u << 10;
        std::size_t at = a_h.size;
        std::uint64_t out = 0;
        for (;;) {
            if (at + 4 > a_size) return false;
            std::uint32_t word{};
            std::memcpy(&word, a_frame + at, 4);
            at += 4;
            if (word == 0) return out == a_total;
            const std::uint32_t size = word & 0x7FFFFFFFu;
            const std::size_t checksum = a_h.blockChecksum ? 4 : 0;
            if (size == 0 || size > a_h.blockMax || at + size + checksum > a_size || out >= a_total) return false;
            const auto room = static_cast<int>(std::min<std::uint64_t>(a_h.blockMax, a_total - out));
            const auto* src = reinterpret_cast<const char*>(a_frame + at);
            auto* dst = reinterpret_cast<char*>(a_dst + out);
            int decoded;
            if (word & 0x80000000u) {
                if (static_cast<int>(size) > room) return false;
                std::memcpy(dst, src, size);
                decoded = static_cast<int>(size);
            } else if (a_h.independent) {
                decoded = LZ4_decompress_safe(src, dst, static_cast<int>(size), room);
            } else {
                const auto window = std::min(out, kWindow);
                decoded = LZ4_decompress_safe_usingDict(src, dst, static_cast<int>(size), room, dst - window, static_cast<int>(window));
            }
            if (decoded < 0) return false;
            out += static_cast<std::uint64_t>(decoded);
            at += size + (a_h.blockChecksum ? 4 : 0);
        }
    }

    struct FillBuffers {
        std::vector<std::uint8_t> raw, decoded;
    };

    enum class Filled { kAdded, kHad, kNotNeeded, kFailed, kFull };

    inline constexpr std::uint32_t kMaxFillFile = 512u << 20;

    // Puts one archive entry's tail in the store, if it needs one. a_planOf says
    // what the game would load small: (const SkyrimSource::Info&) -> optional<Plan>.
    template <class PlanOf>
    [[nodiscard]] Filled FillEntry(Store& a_store, const ArchiveTail::Located& a_entry, std::uint64_t a_archive, const PlanOf& a_planOf, FillBuffers& a_buffers) {
        const auto head = ArchiveTail::ReadHead(a_entry);
        if (!head) return Filled::kNotNeeded;
        const auto file = SkyrimSource::Parse(head->dds, head->original);
        const auto plan = file ? a_planOf(*file) : std::nullopt;
        if (!plan || head->frame.dictionary || MipTail::CanSkip(head->frame, plan->tailOffset) || head->original > kMaxFillFile) return Filled::kNotNeeded;

        const auto what = WhatOf(*head, *plan);
        const Key key{a_archive, a_entry.offset};
        if (a_store.Has(key, what)) return Filled::kHad;
        if (!a_store.HasRoom(what.tailBytes)) return Filled::kFull;

        a_buffers.raw.resize(a_entry.bytes);
        a_buffers.decoded.resize(head->original);
        const bool ok = ArchiveIndex::ReadAt(a_entry.handle, a_entry.offset, a_buffers.raw.data(), a_entry.bytes) &&
                        DecodeFrame(a_buffers.raw.data() + 4, a_buffers.raw.size() - 4, head->frame, a_buffers.decoded.data(), head->original);
        Filled result = Filled::kFailed;
        if (ok) {
            a_store.WaitForQueueBelow(32ull << 20);
            result = a_store.Add(key, what, a_buffers.decoded.data() + plan->tailOffset) ? Filled::kAdded : Filled::kHad;
        }
        if (a_buffers.raw.capacity() > (16u << 20)) std::vector<std::uint8_t>().swap(a_buffers.raw);
        if (a_buffers.decoded.capacity() > (16u << 20)) std::vector<std::uint8_t>().swap(a_buffers.decoded);
        return result;
    }
}
