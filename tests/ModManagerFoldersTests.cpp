// Copyright (c) 2026 Asciimov. SPDX-License-Identifier: MIT
#include "ModManagerFolders.h"

#include <cstdlib>
#include <fstream>
#include <iostream>

namespace {
    void Require(bool value, const char* name) {
        if (!value) {
            std::cerr << "FAILED: " << name << '\n';
            std::exit(1);
        }
    }
}

int main() {
    using namespace ModManagerFolders;

    const auto special = [](std::wstring_view name) -> Found {
        if (name == L"MO2" || name == L"mo2") return {L"D:\\MO2 Skyrim", "the instance"};
        return {{}, "Vortex has not deployed this game"};
    };
    const auto env = [](std::wstring_view name) -> std::wstring { return name == L"LOCALAPPDATA" ? L"C:\\Users\\P\\AppData\\Local" : L""; };
    auto e = Expand(L"%MO2%\\mods\\FasterTextures Cache", special, env);
    Require(e.problem.empty() && e.text == L"D:\\MO2 Skyrim\\mods\\FasterTextures Cache" && e.how.size() == 1, "%MO2% expands to the instance's base folder");
    e = Expand(L"%mo2%\\x", special, env);
    Require(e.problem.empty() && e.text == L"D:\\MO2 Skyrim\\x", "variable names are not case sensitive");
    e = Expand(L"%LOCALAPPDATA%\\FT", special, env);
    Require(e.problem.empty() && e.text == L"C:\\Users\\P\\AppData\\Local\\FT" && e.how.empty(), "an environment variable expands");
    e = Expand(L"%VORTEX%\\FT", special, env);
    Require(!e.problem.empty() && e.problem.rfind("%VORTEX%", 0) == 0, "an unresolved %VORTEX% is a problem, named");
    e = Expand(L"%NOPE%\\FT", special, env);
    Require(e.problem == "%NOPE%: no such environment variable", "an unknown environment variable is a problem");
    e = Expand(L"D:\\100% Cache", special, env);
    Require(e.problem.empty() && e.text == L"D:\\100% Cache", "a lone % stays as it is");
    e = Expand(L"%%\\x", special, env);
    Require(!e.problem.empty(), "an empty name is a problem");
    e = Expand(L"D:\\Plain\\Folder", special, env);
    Require(e.problem.empty() && e.text == L"D:\\Plain\\Folder", "a path without variables is unchanged");

    Require(VortexStagingPath(R"({"instance":"x","stagingPath":"E:\\Vortex Mods\\skyrimse","files":[]})") == L"E:\\Vortex Mods\\skyrimse",
            "Vortex manifest: stagingPath with escaped backslashes");
    Require(VortexStagingPath(R"({ "stagingPath" : "C:\\Mods\\caf\u00e9" })") == L"C:\\Mods\\caf\u00e9", "Vortex manifest: spaces and a \\u escape");
    Require(VortexStagingPath(R"({"stagingPath":"C:\\Mods\\\uD83D\uDE00"})") == L"C:\\Mods\\\U0001F600", "Vortex manifest: UTF-16 surrogate pair");
    Require(VortexStagingPath(R"({"deploymentMethod":"hardlink"})").empty() && VortexStagingPath("").empty(), "Vortex manifest: none");

    const std::string ini = "[General]\r\ngamePath=@ByteArray(C:\\\\Games\\\\Skyrim Special Edition)\r\n[Settings]\r\nbase_directory=D:/MO2 Skyrim\r\n";
    Require(Mo2IniPath(ini, "General", "gamePath") == L"C:\\Games\\Skyrim Special Edition", "ModOrganizer.ini: @ByteArray path with doubled backslashes");
    Require(Mo2IniPath(ini, "Settings", "base_directory") == L"D:/MO2 Skyrim", "ModOrganizer.ini: a plain value");
    Require(Mo2IniPath(ini, "Settings", "missing").empty(), "ModOrganizer.ini: a missing key");
    Require(Mo2IniPath(ini, "General", "base_directory").empty(), "ModOrganizer.ini: a key of another section");
    // As QSettings writes them: non-ASCII bytes in a ByteArray, UTF-16 units in a Qt 5 string, UTF-8 from Qt 6, quotes.
    const std::string more = "[General]\r\ngamePath=@ByteArray(D:\\\\Jeux\\\\Mod\\xc3\\xa9les)\r\n"
                             "hexFollow=@ByteArray(D:\\\\caf\\xc3\\xa9a)\r\n"
                             "[Settings]\r\nbase_directory=D:/Mod\\xe9les\r\nqt6=D:/Mod\xc3\xa9les\r\nquoted=\"D:/A, B\"\r\n";
    Require(Mo2IniPath(more, "General", "gamePath") == L"D:\\Jeux\\Mod\u00e9les", "ModOrganizer.ini: ByteArray UTF-8 bytes written as \\xNN");
    Require(Mo2IniPath(more, "General", "hexFollow") == L"D:\\caf\u00e9a", "ModOrganizer.ini: ByteArray \\xNN stops at 2 hex digits before 'a'");
    Require(Mo2IniPath(more, "Settings", "base_directory") == L"D:/Mod\u00e9les", "ModOrganizer.ini: a Qt 5 string's \\xNNNN unit");
    Require(Mo2IniPath(more, "Settings", "qt6") == L"D:/Mod\u00e9les", "ModOrganizer.ini: Qt 6's UTF-8 as it is");
    Require(Mo2IniPath(more, "Settings", "quoted") == L"D:/A, B", "ModOrganizer.ini: a quoted value");

    // The process's own lookups, on a scratch game folder: Vortex's manifest in its Data, a real environment variable, and
    // %MO2%, which this test is not started from.
    const auto game = std::filesystem::temp_directory_path() / L"ft-mod-folders-test";
    std::error_code error;
    std::filesystem::remove_all(game, error);
    std::filesystem::create_directories(game / L"Data");
    std::ofstream(game / L"Data" / L"vortex.deployment.json", std::ios::binary) << R"({"stagingPath":"E:\\Vortex Mods\\skyrimse"})";
    e = ExpandHere(L"%VORTEX%\\FasterTextures Cache", game, game / L"Data");
    Require(e.problem.empty() && e.text == L"E:\\Vortex Mods\\skyrimse\\FasterTextures Cache" && e.how.size() == 1, "here: %VORTEX% from the manifest in Data");
    e = ExpandHere(L"%LOCALAPPDATA%\\FasterTextures", game, game / L"Data");
    Require(e.problem.empty() && e.text.size() > 15 && e.text.ends_with(L"\\FasterTextures"), "here: a real environment variable");
    e = ExpandHere(L"%MO2%\\mods\\x", game, game / L"Data");
    Require(e.problem == "%MO2%: not started from Mod Organizer 2", "here: %MO2% outside Mod Organizer 2 is a problem, named");
    std::filesystem::remove_all(game, error);

    std::cout << "mod manager folders: all passed\n";
    return 0;
}
