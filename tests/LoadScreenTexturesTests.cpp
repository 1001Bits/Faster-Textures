// Copyright (c) 2026 Asciimov. SPDX-License-Identifier: MIT
#include "LoadScreenTextures.h"

#include <cstdlib>
#include <iostream>

namespace {
    void Require(bool value, const char* name) {
        if (!value) {
            std::cerr << "FAILED: " << name << '\n';
            std::exit(1);
        }
    }

    void PutString(std::vector<std::uint8_t>& a_out, std::string_view a_text) {
        const auto length = static_cast<std::uint32_t>(a_text.size());
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&length);
        a_out.insert(a_out.end(), bytes, bytes + 4);
        a_out.insert(a_out.end(), a_text.begin(), a_text.end());
    }
}

int main() {
    using namespace LoadScreenTextures;

    Require(Normalize("Textures/TESL-LoadingScreens/lg-cardart-alchemy.DDS") == "textures\\tesl-loadingscreens\\lg-cardart-alchemy.dds", "normalize: case and slashes");
    Require(Normalize("Data\\Textures\\a\\b.dds") == "textures\\a\\b.dds", "normalize: data\\ prefix");
    Require(Normalize("addonmain\\on-load-the_tangle.dds") == "textures\\addonmain\\on-load-the_tangle.dds", "normalize: textures\\ added");
    Require(Normalize("  .\\\\Data\\\\Textures//a\\\\b.dds  \t") == "textures\\a\\b.dds", "normalize: double slashes, .\\ prefix, and spaces");
    Require(Normalize("\\\\textures\\\\a\\\\b.dds") == "textures\\a\\b.dds", "normalize: repeated leading backslashes");
    Require(Normalize("meshes\\x.nif").empty() && Normalize(".dds").empty(), "normalize: not a texture");

    // A NIF-like block: a texture set with a diffuse and a normal map, between binary fields, one length byte printable.
    std::vector<std::uint8_t> nif{0x00, 0x01, 0xFF, 0x7E};
    PutString(nif, "BSShaderTextureSet");
    nif.insert(nif.end(), {0x06, 0x00, 0x00, 0x00});
    PutString(nif, "textures\\addonmain\\lg-quest-the_fringe_01.dds");
    PutString(nif, "textures\\addonmain\\lg-quest-the_fringe_01_n.dds");
    PutString(nif, "");
    const std::string printableLength(0x41, 'x');  // length 0x41 is 'A', a path character
    PutString(nif, "TEXTURES\\Wildcat\\" + printableLength.substr(0, 0x41 - 21) + ".dds");
    nif.insert(nif.end(), {0x00, 0x00});

    std::vector<std::string> found;
    FromNif(nif, found);
    Require(found.size() == 3, "three textures found");
    Require(found[0] == "textures\\addonmain\\lg-quest-the_fringe_01.dds", "diffuse");
    Require(found[1] == "textures\\addonmain\\lg-quest-the_fringe_01_n.dds", "normal map");
    Require(found[2].starts_with("textures\\wildcat\\xxx") && found[2].size() == 0x41, "a string whose length byte is printable is not read too far back");

    Set set(found.begin(), found.end());
    Require(set.contains(std::string_view("textures\\addonmain\\lg-quest-the_fringe_01.dds")), "the set answers string views");

    std::cout << "load screen textures: all passed\n";
    return 0;
}
