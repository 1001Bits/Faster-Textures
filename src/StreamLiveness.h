// Copyright (c) 2026 Asciimov. SPDX-License-Identifier: MIT
#pragma once

// Whether an object a pointer leads to still looks alive: its first word, the vtable, can be read and lies in the given
// image or in another loaded module. An object freed while something still points to it usually has that word cleared
// or reused for heap data. This catches those, not every freed object. Seen in a player's crash: a texture's file stream
// freed before the game loaded the texture again.

#include <windows.h>

#include <cstdint>

namespace StreamLiveness {
    // Reads one pointer that may lie in freed or unmapped memory. Its own function: a scope with __try cannot unwind objects.
    __declspec(noinline) inline bool ReadPointer(const void* a_at, std::uintptr_t& a_value) {
        __try {
            a_value = *static_cast<const volatile std::uintptr_t*>(a_at);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    inline bool LooksAlive(const void* a_object, std::uintptr_t a_imageStart, std::uintptr_t a_imageEnd) {
        std::uintptr_t vtable = 0;
        if (!a_object || !ReadPointer(a_object, vtable) || vtable == 0) return false;
        if (vtable >= a_imageStart && vtable < a_imageEnd) return true;
        HMODULE module = nullptr;
        return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                  reinterpret_cast<LPCWSTR>(vtable), &module) != 0;
    }
}
