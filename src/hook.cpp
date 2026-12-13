#include "hook.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstring>
#include <vector>

namespace azlb {

namespace {

struct PatternByte {
    uint8_t value = 0;
    bool wildcard = false;
};

bool ParsePattern(const char* pattern, std::vector<PatternByte>& out) {
    out.clear();
    if (!pattern) return false;
    const char* p = pattern;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
            ++p;
        }
        if (!*p) break;
        if (p[0] == '?' && p[1] == '?') {
            out.push_back({ 0, true });
            p += 2;
            continue;
        }
        auto hexVal = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        int hi = hexVal(p[0]);
        int lo = p[1] ? hexVal(p[1]) : -1;
        if (hi < 0 || lo < 0) return false;
        out.push_back({ static_cast<uint8_t>((hi << 4) | lo), false });
        p += 2;
    }
    return !out.empty();
}

void WriteAbsJump(uint8_t* dst, uint64_t addr) {
    // FF 25 00 00 00 00 <8-byte RIP target>
    dst[0] = 0xFF;
    dst[1] = 0x25;
    dst[2] = 0x00;
    dst[3] = 0x00;
    dst[4] = 0x00;
    dst[5] = 0x00;
    std::memcpy(dst + 6, &addr, sizeof(addr));
}

} // namespace

void* FindUniquePatternInText(const char* pattern, size_t* outMatchCount, bool requireUnique) {
    if (outMatchCount) *outMatchCount = 0;

    std::vector<PatternByte> pat;
    if (!ParsePattern(pattern, pat)) return nullptr;

    HMODULE hMod = GetModuleHandleW(nullptr);
    if (!hMod) return nullptr;

    const auto* base = reinterpret_cast<const uint8_t*>(hMod);
    const auto* dos  = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto* nt   = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;

    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    const uint8_t* textStart = nullptr;
    size_t textSize = 0;

    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (std::memcmp(sec[i].Name, ".text", 5) == 0) {
            textStart = base + sec[i].VirtualAddress;
            textSize  = sec[i].Misc.VirtualSize;
            break;
        }
    }
    if (!textStart || textSize < pat.size()) return nullptr;

    void* firstMatch = nullptr;
    size_t count = 0;
    const size_t patLen = pat.size();
    const uint8_t firstByte = pat[0].value;
    const bool firstWildcard = pat[0].wildcard;

    const size_t limit = textSize - patLen;
    for (size_t i = 0; i <= limit; ++i) {
        if (!firstWildcard && textStart[i] != firstByte) {
            continue;
        }
        bool matched = true;
        for (size_t j = 1; j < patLen; ++j) {
            if (!pat[j].wildcard && textStart[i + j] != pat[j].value) {
                matched = false;
                break;
            }
        }
        if (matched) {
            if (!firstMatch) {
                firstMatch = const_cast<uint8_t*>(textStart + i);
            }
            ++count;
            if (!requireUnique) break;
        }
    }

    if (outMatchCount) *outMatchCount = count;
    if (requireUnique && count != 1) return nullptr;
    return firstMatch;
}

bool InstallInlineHook(InlineHook& hook, void* target, void* detour, size_t prologueLen, void** outTrampoline) {
    if (!target || !detour || prologueLen < 14 || prologueLen > 48) {
        return false;
    }

    void* tramp = VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!tramp) {
        return false;
    }

    auto* trampBytes  = static_cast<uint8_t*>(tramp);
    auto* targetBytes = static_cast<uint8_t*>(target);

    std::memcpy(trampBytes, targetBytes, prologueLen);
    WriteAbsJump(trampBytes + prologueLen, reinterpret_cast<uint64_t>(targetBytes + prologueLen));

    DWORD trampOldProt = 0;
    if (!VirtualProtect(tramp, 64, PAGE_EXECUTE_READ, &trampOldProt)) {
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), tramp, 64);

    if (outTrampoline) {
        *outTrampoline = tramp;
    }
    MemoryBarrier();

    DWORD oldProt = 0;
    if (!VirtualProtect(target, prologueLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        if (outTrampoline) {
            *outTrampoline = nullptr;
        }
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }

    WriteAbsJump(targetBytes, reinterpret_cast<uint64_t>(detour));
    for (size_t i = 14; i < prologueLen; ++i) {
        targetBytes[i] = 0x90; // NOP
    }

    DWORD dummy = 0;
    VirtualProtect(target, prologueLen, oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), target, prologueLen);

    hook.target      = target;
    hook.detour      = detour;
    hook.trampoline  = tramp;
    hook.prologueLen = prologueLen;
    hook.installed   = true;
    return true;
}

void RemoveInlineHook(InlineHook& hook) {
    if (!hook.installed || !hook.target || !hook.trampoline) return;

    DWORD oldProt = 0;
    if (VirtualProtect(hook.target, hook.prologueLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        std::memcpy(hook.target, hook.trampoline, hook.prologueLen);
        DWORD dummy = 0;
        VirtualProtect(hook.target, hook.prologueLen, oldProt, &dummy);
        FlushInstructionCache(GetCurrentProcess(), hook.target, hook.prologueLen);
    }

    VirtualFree(hook.trampoline, 0, MEM_RELEASE);
    hook.trampoline = nullptr;
    hook.installed  = false;
}

} // namespace azlb
