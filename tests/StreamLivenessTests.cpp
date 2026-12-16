// Copyright (c) 2026 Asciimov. SPDX-License-Identifier: MIT
#include "StreamLiveness.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace {
    void Require(bool value, const char* name) {
        if (!value) {
            std::cerr << "FAILED: " << name << '\n';
            std::exit(1);
        }
    }

    struct Polymorphic {
        virtual ~Polymorphic() = default;
        virtual int Value() const { return 1; }
    };
}

int main() {
    const auto self = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto* image = reinterpret_cast<const IMAGE_NT_HEADERS*>(self + reinterpret_cast<const IMAGE_DOS_HEADER*>(self)->e_lfanew);
    const std::uintptr_t start = self, end = self + image->OptionalHeader.SizeOfImage;

    auto* live = new Polymorphic;
    Require(StreamLiveness::LooksAlive(live, start, end), "a live object: its vtable is in the image");
    Require(StreamLiveness::LooksAlive(live, 0, 0), "a live object: its vtable is in a loaded module");

    alignas(16) std::uint8_t cleared[64]{};
    Require(!StreamLiveness::LooksAlive(cleared, start, end), "a cleared object");

    alignas(16) std::uintptr_t heapWord[8]{};
    heapWord[0] = reinterpret_cast<std::uintptr_t>(&heapWord[4]);  // a first word pointing at data, as a reused block has
    Require(!StreamLiveness::LooksAlive(heapWord, start, end), "a first word pointing into the heap or stack");

    Require(!StreamLiveness::LooksAlive(nullptr, start, end), "no object");

    // Memory given back to the system: reading it would fault.
    void* page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(page != nullptr, "a page");
    std::memcpy(page, live, sizeof(void*));
    Require(StreamLiveness::LooksAlive(page, start, end), "a copy of a live object's vtable");
    VirtualFree(page, 0, MEM_RELEASE);
    Require(!StreamLiveness::LooksAlive(page, start, end), "an object in released memory");

    delete live;
    std::cout << "stream liveness: all passed\n";
    return 0;
}
