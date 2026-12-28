#pragma once

#include <cstddef>
#include <cstdint>

namespace azlb {

struct InlineHook {
    void*  target      = nullptr;
    void*  detour      = nullptr;
    void*  trampoline  = nullptr;
    size_t prologueLen = 0;
    bool   installed   = false;
};

// Installs an x64 absolute jump inline hook at target.
// Dynamically computes a safe prologue length (>= 14 bytes on an instruction
// boundary), rejects relative branches in the stolen prologue, and relocates
// RIP-relative displacements using a nearby +/-2 GB trampoline when needed.
// Writes trampoline pointer to outTrampoline (if non-null) BEFORE patching target.
bool InstallInlineHook(InlineHook& hook, void* target, void* detour, void** outTrampoline = nullptr);

// Restores original prologue bytes and frees the trampoline.
void RemoveInlineHook(InlineHook& hook);

} // namespace azlb
