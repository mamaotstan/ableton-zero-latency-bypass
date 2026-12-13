#pragma once

#include <cstddef>
#include <cstdint>

namespace azlb {

struct InlineHook {
    void* target      = nullptr;
    void* detour      = nullptr;
    void* trampoline  = nullptr;
    size_t prologueLen = 0;
    bool installed    = false;
};

// Scans the .text section of moduleBase (or main module if nullptr) for an exact
// hex-byte pattern with optional "??" wildcards (e.g. "48 89 5C 24 08").
// Sets matchCount to total occurrences; returns address only if matchCount == 1
// (or first match if requireUnique == false).
void* FindUniquePatternInText(const char* pattern, size_t* outMatchCount = nullptr, bool requireUnique = true);

// Installs an x64 absolute jump inline hook at target.
// Writes trampoline pointer to outTrampoline (if non-null) BEFORE patching target.
// prologueLen must be >= 14 and land on an instruction boundary, and the copied
// prologue bytes must not contain RIP-relative instructions.
bool InstallInlineHook(InlineHook& hook, void* target, void* detour, size_t prologueLen, void** outTrampoline = nullptr);

// Restores original prologue bytes and frees the trampoline.
void RemoveInlineHook(InlineHook& hook);

} // namespace azlb
