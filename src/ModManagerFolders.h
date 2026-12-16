// Copyright (c) 2026 Asciimov. SPDX-License-Identifier: MIT
#pragma once

// The variables CacheFolder may hold, so one ini line fits every player of a mod list: %MO2% (the base folder of the Mod
// Organizer 2 instance that runs the game, which holds its mods, profiles and overwrite folders), %VORTEX% (Vortex's staging
// folder for this game) and any environment variable (%LOCALAPPDATA%, %USERPROFILE%). MO2's instance is found as Faster
// Archives finds it: the ModOrganizer.exe among this process's parents (directly, or through skse64_loader, which may have
// exited), else every running one, whose ModOrganizer.ini manages this game folder. A variable that cannot be resolved makes
// the folder unusable, and the caller goes on to its other folders. The same rules as Runtime Baker's sCacheFolder.

#include <Windows.h>
#include <TlHelp32.h>

#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace ModManagerFolders {
    namespace fs = std::filesystem;

    inline std::wstring Wide(std::string_view a_utf8) {
        if (a_utf8.empty()) return {};
        const int need = MultiByteToWideChar(CP_UTF8, 0, a_utf8.data(), static_cast<int>(a_utf8.size()), nullptr, 0);
        std::wstring out(static_cast<std::size_t>(need > 0 ? need : 0), L'\0');
        if (need > 0) MultiByteToWideChar(CP_UTF8, 0, a_utf8.data(), static_cast<int>(a_utf8.size()), out.data(), need);
        return out;
    }

    inline std::string Utf8(std::wstring_view a_wide) {
        if (a_wide.empty()) return {};
        const int need = WideCharToMultiByte(CP_UTF8, 0, a_wide.data(), static_cast<int>(a_wide.size()), nullptr, 0, nullptr, nullptr);
        std::string out(static_cast<std::size_t>(need > 0 ? need : 0), '\0');
        if (need > 0) WideCharToMultiByte(CP_UTF8, 0, a_wide.data(), static_cast<int>(a_wide.size()), out.data(), need, nullptr, nullptr);
        return out;
    }

    inline std::string Utf8(const fs::path& a_path) { return Utf8(std::wstring_view(a_path.native())); }

    // A variable's folder, or none with the reason; `how` says where it came from, for the log.
    struct Found {
        fs::path folder;
        std::string how;
    };

    // The text with each %NAME% replaced. `problem` names the first variable that could not be replaced (the text is then not
    // usable); `how` lists what each special one was.
    struct Expanded {
        std::wstring text;
        std::string problem;
        std::vector<std::string> how;
    };

    namespace detail {
        inline bool EqualsI(std::wstring_view a, std::wstring_view b) {
            if (a.size() != b.size()) return false;
            for (std::size_t i = 0; i < a.size(); ++i)
                if (std::towlower(a[i]) != std::towlower(b[i])) return false;
            return true;
        }

        inline int Hex(wchar_t c) {
            if (c >= L'0' && c <= L'9') return c - L'0';
            if (c >= L'a' && c <= L'f') return c - L'a' + 10;
            if (c >= L'A' && c <= L'F') return c - L'A' + 10;
            return -1;
        }

        inline void AppendUtf8(std::string& out, std::uint32_t c) {
            if (c < 0x80) {
                out += static_cast<char>(c);
            } else if (c < 0x800) {
                out += static_cast<char>(0xC0 | (c >> 6));
                out += static_cast<char>(0x80 | (c & 0x3F));
            } else if (c < 0x10000) {
                out += static_cast<char>(0xE0 | (c >> 12));
                out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (c & 0x3F));
            } else {
                out += static_cast<char>(0xF0 | (c >> 18));
                out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (c & 0x3F));
            }
        }

        inline std::wstring Environment(std::wstring_view a_name) {
            if (a_name.empty()) return {};
            const std::wstring key(a_name);
            const DWORD need = GetEnvironmentVariableW(key.c_str(), nullptr, 0);
            if (!need) return {};
            std::wstring value(need, L'\0');
            const DWORD got = GetEnvironmentVariableW(key.c_str(), value.data(), need);
            if (!got || got >= need) return {};
            value.resize(got);
            return value;
        }

        inline std::string ReadAll(const fs::path& a_file) {
            std::ifstream in(a_file, std::ios::binary | std::ios::ate);
            if (!in) return {};
            const auto size = in.tellg();
            if (size <= 0 || size > (256ll << 20)) return {};
            std::string out(static_cast<std::size_t>(size), '\0');
            in.seekg(0);
            in.read(out.data(), size);
            out.resize(static_cast<std::size_t>(in.gcount()));
            return out;
        }
    }

    // "stagingPath" of a Vortex deployment manifest (vortex.deployment*.json), JSON string escapes decoded; empty when there is
    // none. Pure.
    inline std::wstring VortexStagingPath(std::string_view a_json) {
        for (std::size_t at = a_json.find("\"stagingPath\""); at != std::string_view::npos; at = a_json.find("\"stagingPath\"", at + 1)) {
            std::size_t i = at + 13;
            const auto space = [&] { while (i < a_json.size() && (a_json[i] == ' ' || a_json[i] == '\t' || a_json[i] == '\r' || a_json[i] == '\n')) ++i; };
            space();
            if (i >= a_json.size() || a_json[i] != ':') continue;
            ++i;
            space();
            if (i >= a_json.size() || a_json[i] != '"') continue;
            std::string value;
            bool closed = false;
            for (++i; i < a_json.size(); ++i) {
                const char c = a_json[i];
                if (c == '"') {
                    closed = true;
                    break;
                }
                if (c != '\\') {
                    value += c;
                    continue;
                }
                if (++i >= a_json.size()) break;
                switch (a_json[i]) {
                case 'n': value += '\n'; break;
                case 't': value += '\t'; break;
                case 'r': value += '\r'; break;
                case 'b': value += '\b'; break;
                case 'f': value += '\f'; break;
                case 'u': {
                    const auto hex4 = [&](std::size_t a_at, std::uint32_t& a_out) {
                        if (a_at + 4 > a_json.size()) return false;
                        std::uint32_t code = 0;
                        for (int k = 0; k < 4; ++k) {
                            const int h = detail::Hex(static_cast<wchar_t>(a_json[a_at + k]));
                            if (h < 0) return false;
                            code = code * 16 + static_cast<std::uint32_t>(h);
                        }
                        a_out = code;
                        return true;
                    };
                    std::uint32_t code = 0;
                    if (!hex4(i + 1, code)) return {};
                    i += 4;
                    if (code >= 0xD800 && code <= 0xDBFF && i + 6 < a_json.size() && a_json[i + 1] == '\\' && a_json[i + 2] == 'u') {
                        std::uint32_t low = 0;
                        if (hex4(i + 3, low) && low >= 0xDC00 && low <= 0xDFFF) {
                            code = 0x10000u + (((code - 0xD800u) << 10) | (low - 0xDC00u));
                            i += 6;
                        }
                    }
                    detail::AppendUtf8(value, code);
                    break;
                }
                default: value += a_json[i]; break;  // \" \\ \/
                }
            }
            if (closed && !value.empty()) return Wide(value);
        }
        return {};
    }

    // The value of [section] key in a ModOrganizer.ini text, as MO2 writes paths (@ByteArray(...), doubled backslashes) made
    // plain. Pure.
    inline std::wstring Mo2IniPath(std::string_view a_iniText, std::string_view a_section, std::string_view a_key) {
        std::string current;
        const std::string prefix = std::string(a_key) + "=";
        while (!a_iniText.empty()) {
            const auto end = a_iniText.find('\n');
            std::string line(a_iniText.substr(0, end));
            a_iniText.remove_prefix(end == std::string_view::npos ? a_iniText.size() : end + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.size() > 1 && line.front() == '[' && line.back() == ']') {
                current = line.substr(1, line.size() - 2);
                continue;
            }
            if (current != a_section || line.rfind(prefix, 0) != 0) continue;
            // QSettings' writing: a value with , ; = in quotes; escapes \\ \" \0 \a \b \f \n \r \t \v and \x followed by up to
            // four hex digits. Inside @ByteArray(...) each unit is a byte (non-ASCII as \xNN, the bytes UTF-8: MO2's gamePath);
            // elsewhere a unit is a UTF-16 one (MO2 2.4's Qt 5 writes non-ASCII as \xNNNN; 2.5's Qt 6 writes UTF-8 as it is).
            std::string value = line.substr(prefix.size());
            if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
            const bool bytes = value.rfind("@ByteArray(", 0) == 0 && !value.empty() && value.back() == ')';
            if (bytes) value = value.substr(11, value.size() - 12);
            std::u32string units;
            const auto decode = [&](const auto& a_text, int a_maxHexDigits) {
                using Unit = std::make_unsigned_t<std::decay_t<decltype(a_text[0])>>;
                for (std::size_t i = 0; i < a_text.size(); ++i) {
                    const auto c = static_cast<std::uint32_t>(static_cast<Unit>(a_text[i]));
                    if (c != '\\' || i + 1 >= a_text.size()) {
                        units.push_back(c);
                        continue;
                    }
                    const auto n = a_text[++i];
                    switch (n) {
                    case 'x': {
                        std::uint32_t v = 0;
                        int digits = 0;
                        while (digits < a_maxHexDigits && i + 1 < a_text.size() && detail::Hex(static_cast<wchar_t>(a_text[i + 1])) >= 0) {
                            v = v * 16 + static_cast<std::uint32_t>(detail::Hex(static_cast<wchar_t>(a_text[++i])));
                            ++digits;
                        }
                        units.push_back(v);
                        break;
                    }
                    case '0': units.push_back(0); break;
                    case 'a': units.push_back(7); break;
                    case 'b': units.push_back(8); break;
                    case 'f': units.push_back(12); break;
                    case 'n': units.push_back(10); break;
                    case 'r': units.push_back(13); break;
                    case 't': units.push_back(9); break;
                    case 'v': units.push_back(11); break;
                    default: units.push_back(static_cast<std::uint32_t>(static_cast<Unit>(n))); break;
                    }
                }
            };
            if (bytes) {
                decode(value, 2);
                std::string raw;
                for (const auto u : units) raw.push_back(static_cast<char>(u & 0xFF));
                return Wide(raw);  // the bytes are UTF-8
            }
            decode(Wide(value), 4);  // UTF-8 text first, then its escapes
            std::wstring out;
            for (const auto u : units) out.push_back(static_cast<wchar_t>(u));  // UTF-16 units as they are
            return out;
        }
        return {};
    }

    // Replaces each %NAME% in the text: MO2 and VORTEX (any case) through a_special, any other name through a_environment
    // (empty: not set). A '%' without a closing one is kept. Pure: the two lookups are given.
    inline Expanded Expand(std::wstring_view a_text, const std::function<Found(std::wstring_view)>& a_special,
                           const std::function<std::wstring(std::wstring_view)>& a_environment) {
        Expanded out;
        for (std::size_t at = 0; at < a_text.size();) {
            const auto open = a_text.find(L'%', at);
            const auto close = open == std::wstring_view::npos ? open : a_text.find(L'%', open + 1);
            if (close == std::wstring_view::npos) {
                out.text.append(a_text.substr(at));
                break;
            }
            out.text.append(a_text.substr(at, open - at));
            const auto name = a_text.substr(open + 1, close - open - 1);
            const auto label = "%" + Utf8(name) + "%";
            if (detail::EqualsI(name, L"MO2") || detail::EqualsI(name, L"VORTEX")) {
                const auto found = a_special(name);
                if (found.folder.empty()) {
                    if (out.problem.empty()) out.problem = label + ": " + found.how;
                } else {
                    out.text.append(found.folder.native());
                    out.how.push_back(label + " is " + Utf8(found.folder) + " (" + found.how + ")");
                }
            } else {
                const auto value = name.empty() ? std::wstring() : a_environment(name);
                if (value.empty()) {
                    if (out.problem.empty()) out.problem = label + ": no such environment variable";
                } else {
                    out.text.append(value);
                }
            }
            at = close + 1;
        }
        return out;
    }

    namespace detail {
        inline std::optional<fs::path> ProcessImage(DWORD a_pid) {
            const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, a_pid);
            if (!process) return std::nullopt;
            std::wstring buffer(32768, L'\0');
            DWORD size = static_cast<DWORD>(buffer.size());
            const BOOL ok = QueryFullProcessImageNameW(process, 0, buffer.data(), &size);
            CloseHandle(process);
            if (!ok) return std::nullopt;
            buffer.resize(size);
            return fs::path(buffer);
        }

        // The ModOrganizer.exe that started this process (directly, or through skse64_loader, which may have exited) first,
        // then every other one running.
        inline std::vector<fs::path> ModOrganizers(bool& a_parentFound) {
            std::vector<fs::path> out;
            a_parentFound = false;
            const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snap == INVALID_HANDLE_VALUE) return out;
            std::vector<PROCESSENTRY32W> all;
            PROCESSENTRY32W entry{};
            entry.dwSize = sizeof(entry);
            for (BOOL ok = Process32FirstW(snap, &entry); ok; ok = Process32NextW(snap, &entry)) all.push_back(entry);
            CloseHandle(snap);
            const auto find = [&](DWORD a_pid) -> const PROCESSENTRY32W* {
                for (const auto& p : all)
                    if (p.th32ProcessID == a_pid) return &p;
                return nullptr;
            };
            DWORD pid = GetCurrentProcessId();
            for (int depth = 0; depth < 6; ++depth) {
                const auto* self = find(pid);
                const auto* parent = self ? find(self->th32ParentProcessID) : nullptr;
                if (!parent) break;
                if (EqualsI(parent->szExeFile, L"ModOrganizer.exe")) {
                    if (auto image = ProcessImage(parent->th32ProcessID)) {
                        out.push_back(*image);
                        a_parentFound = true;
                    }
                    break;
                }
                pid = parent->th32ProcessID;
            }
            for (const auto& p : all)
                if (EqualsI(p.szExeFile, L"ModOrganizer.exe"))
                    if (auto image = ProcessImage(p.th32ProcessID); image && (out.empty() || *image != out.front())) out.push_back(*image);
            return out;
        }

        inline std::wstring CurrentInstanceName() {
            HKEY key = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Mod Organizer Team\\Mod Organizer", 0, KEY_READ, &key) != ERROR_SUCCESS) return {};
            wchar_t buffer[512]{};
            DWORD size = sizeof(buffer) - sizeof(wchar_t), type = 0;
            std::wstring name;
            if (RegQueryValueExW(key, L"CurrentInstance", nullptr, &type, reinterpret_cast<LPBYTE>(buffer), &size) == ERROR_SUCCESS && type == REG_SZ) name = buffer;
            RegCloseKey(key);
            return name;
        }

        // An instance's folder (portable: beside ModOrganizer.exe; else the global one last selected), its base folder
        // (base_directory, or the instance folder) and the game folder it manages.
        struct Instance {
            fs::path instanceDir, baseDir, gameDir;
        };

        inline std::optional<Instance> InstanceOf(const fs::path& a_exe) {
            std::error_code e;
            const auto exeDir = a_exe.parent_path();
            const auto name = CurrentInstanceName();
            Instance i;
            if (fs::exists(exeDir / L"portable.txt", e) || (name.empty() && fs::exists(exeDir / L"ModOrganizer.ini", e))) {
                i.instanceDir = exeDir;
            } else {
                const auto local = Environment(L"LOCALAPPDATA");
                if (local.empty() || name.empty()) return std::nullopt;
                i.instanceDir = fs::path(local) / L"ModOrganizer" / name;
            }
            const auto text = ReadAll(i.instanceDir / L"ModOrganizer.ini");
            if (text.empty()) return std::nullopt;
            const auto resolve = [&](const fs::path& p) { return (p.empty() || p.is_absolute() ? p : i.instanceDir / p).lexically_normal().make_preferred(); };
            const auto base = Mo2IniPath(text, "Settings", "base_directory");
            i.baseDir = base.empty() ? i.instanceDir.lexically_normal().make_preferred() : resolve(base);
            i.gameDir = resolve(Mo2IniPath(text, "General", "gamePath"));
            return i;
        }

        // %MO2%: the base folder of the instance that runs this game. Only under MO2's virtual file system (usvfs in the
        // process); the instance that manages this game folder wins, else the one that started the process.
        inline Found Mo2(const fs::path& a_gameDir) {
            if (!GetModuleHandleW(L"usvfs_x64.dll")) return {{}, "not started from Mod Organizer 2"};
            bool parentFound = false;
            const auto exes = ModOrganizers(parentFound);
            if (exes.empty()) return {{}, "no running Mod Organizer 2 was found"};
            std::optional<Instance> parent;
            std::error_code e;
            for (std::size_t n = 0; n < exes.size(); ++n) {
                const auto instance = InstanceOf(exes[n]);
                if (!instance || !fs::is_directory(instance->baseDir, e)) continue;
                if (n == 0 && parentFound) parent = instance;
                if (!a_gameDir.empty() && fs::equivalent(instance->gameDir, a_gameDir, e))
                    return {instance->baseDir, "the Mod Organizer 2 instance in " + Utf8(instance->instanceDir) + ", which manages this game"};
            }
            if (parent) return {parent->baseDir, "the Mod Organizer 2 instance in " + Utf8(parent->instanceDir) + ", which started the game"};
            return {{}, "no Mod Organizer 2 instance manages " + Utf8(a_gameDir)};
        }

        // %VORTEX%: the staging folder Vortex names in the deployment manifests it writes into Data.
        inline Found Vortex(const fs::path& a_dataDir) {
            std::error_code e;
            std::vector<fs::path> manifests{a_dataDir / L"vortex.deployment.json"};
            for (const auto& item : fs::directory_iterator(a_dataDir, e)) {
                const auto name = item.path().filename().wstring();
                if (name.size() > 22 && EqualsI(std::wstring_view(name).substr(0, 18), L"vortex.deployment.") && EqualsI(std::wstring_view(name).substr(name.size() - 5), L".json") &&
                    !EqualsI(name, L"vortex.deployment.json"))
                    manifests.push_back(item.path());
            }
            for (const auto& manifest : manifests) {
                const auto staging = VortexStagingPath(ReadAll(manifest));
                if (!staging.empty()) return {fs::path(staging).lexically_normal().make_preferred(), "Vortex's staging folder, from " + Utf8(manifest.filename())};
            }
            return {{}, "Vortex has not deployed this game (no vortex.deployment.json in Data)"};
        }
    }

    // The process's own lookups: %MO2% for the game in a_gameDir, %VORTEX% from the manifests in a_dataDir, the environment.
    // Never throws: a lookup that fails is a problem the caller logs.
    inline Expanded ExpandHere(std::wstring_view a_text, const fs::path& a_gameDir, const fs::path& a_dataDir) {
        try {
            return Expand(
                a_text, [&](std::wstring_view a_name) { return detail::EqualsI(a_name, L"MO2") ? detail::Mo2(a_gameDir) : detail::Vortex(a_dataDir); },
                [](std::wstring_view a_name) { return detail::Environment(a_name); });
        } catch (const std::exception& e) {
            Expanded failed;
            failed.problem = std::string("the folder's variables could not be read (") + e.what() + ")";
            return failed;
        }
    }
}
