// Copyright (c) 2026 Asciimov. SPDX-License-Identifier: MIT
#pragma once

// The textures loading screens show. A loading screen's picture loads during the very loading screen that shows it, so
// its full version is fetched at once rather than after the loading screen ends. Mods name those files as they like, so the
// paths come from the loading screens themselves: each LSCR record's model, read as a NIF, names its textures.
// Game-independent for the tests.

#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace LoadScreenTextures {
    struct Hash {
        using is_transparent = void;
        std::size_t operator()(std::string_view a_text) const noexcept { return std::hash<std::string_view>{}(a_text); }
    };
    using Set = std::unordered_set<std::string, Hash, std::equal_to<>>;

    // A texture path as the game compares it: lower case, backslashes, starting with textures\. Empty for anything else.
    inline std::string Normalize(std::string_view a_path) {
        std::string path;
        path.reserve(a_path.size() + 9);
        for (const char c : a_path) {
            const char folded = c == '/' ? '\\' : c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
            if (folded == '\\' && !path.empty() && path.back() == '\\') continue;
            path.push_back(folded);
        }
        while (!path.empty() && (path.back() == ' ' || path.back() == '\t')) path.pop_back();
        for (;;) {
            if (!path.empty() && (path.front() == ' ' || path.front() == '\t' || path.front() == '\\')) path.erase(0, 1);
            else if (path.starts_with(".\\")) path.erase(0, 2);
            else break;
        }
        if (path.starts_with("data\\")) path.erase(0, 5);
        while (!path.empty() && path.front() == '\\') path.erase(0, 1);
        if (!path.ends_with(".dds") || path.size() <= 4) return {};
        if (!path.starts_with("textures\\")) path.insert(0, "textures\\");
        return path;
    }

    // Characters a path in a NIF is made of.
    constexpr bool PathChar(std::uint8_t a_c) { return a_c >= 0x20 && a_c < 0x7F && a_c != '"' && a_c != '*' && a_c != '?' && a_c != '<' && a_c != '>' && a_c != '|'; }

    // The texture paths a NIF names. NIF strings are a 32-bit length followed by the characters, so each ".dds" is traced
    // back to the length that ends exactly there; failing that, to the first character that cannot be in a path.
    inline void FromNif(std::span<const std::uint8_t> a_nif, std::vector<std::string>& a_out) {
        constexpr std::size_t kLongest = 512;
        const auto size = a_nif.size();
        for (std::size_t i = 0; i + 4 <= size; ++i) {
            const auto* p = a_nif.data() + i;
            if (p[0] != '.' || (p[1] | 0x20) != 'd' || (p[2] | 0x20) != 'd' || (p[3] | 0x20) != 's') continue;
            const std::size_t end = i + 4;
            std::size_t start = end;
            for (std::size_t s = i; s >= 4 && end - s <= kLongest; --s) {
                if (!PathChar(a_nif[s])) break;
                std::uint32_t length = 0;
                std::memcpy(&length, a_nif.data() + s - 4, 4);
                if (length == end - s) {
                    start = s;
                    break;
                }
            }
            if (start == end) {
                start = i;
                while (start > 0 && end - start < kLongest && PathChar(a_nif[start - 1])) --start;
            }
            if (auto path = Normalize(std::string_view(reinterpret_cast<const char*>(a_nif.data()) + start, end - start)); !path.empty()) a_out.push_back(std::move(path));
        }
    }
}
