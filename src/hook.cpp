#include "hook.h"
#include "x64_len.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <cstring>
#include <limits>

namespace azlb {

namespace {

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

void* AllocTrampolineNear(void* target, size_t size) {
    SYSTEM_INFO si = {};
    GetSystemInfo(&si);
    const uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000ULL;
    const uintptr_t base = reinterpret_cast<uintptr_t>(target);
    constexpr uintptr_t kMaxDist = 0x70000000ULL; // safely inside +/- 2 GB int32 range

    const uintptr_t minAddr = base > kMaxDist ? ((base - kMaxDist + gran - 1) & ~(gran - 1)) : gran;
    const uintptr_t maxAddr = (std::numeric_limits<uintptr_t>::max() - kMaxDist > base)
        ? (base + kMaxDist)
        : (std::numeric_limits<uintptr_t>::max() - gran);

    auto tryRange = [&](uintptr_t start, uintptr_t end) -> void* {
        uintptr_t cur = start;
        while (cur < end) {
            MEMORY_BASIC_INFORMATION mbi = {};
            if (VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == 0) {
                break;
            }
            const uintptr_t regionStart = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
            const uintptr_t regionEnd   = regionStart + mbi.RegionSize;
            if (mbi.State == MEM_FREE) {
                uintptr_t aligned = (regionStart + gran - 1) & ~(gran - 1);
                if (aligned < start) aligned = start;
                if (aligned + size <= regionEnd && aligned + size <= end) {
                    void* p = VirtualAlloc(reinterpret_cast<LPVOID>(aligned), size,
                                           MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
                    if (p) return p;
                }
            }
            if (regionEnd <= cur) break;
            cur = regionEnd;
        }
        return nullptr;
    };

    if (void* p = tryRange(base, maxAddr)) return p;
    return tryRange(minAddr, base);
}

bool RelocatePrologue(uint8_t* trampBytes, const uint8_t* targetBytes, size_t prologueLen) {
    const intptr_t targetBase = reinterpret_cast<intptr_t>(targetBytes);
    const intptr_t trampBase  = reinterpret_cast<intptr_t>(trampBytes);

    size_t off = 0;
    while (off < prologueLen) {
        X64Insn ins;
        if (!DecodeX64Insn(targetBytes + off, prologueLen - off, ins)) {
            return false;
        }
        if (ins.isRelBranch) {
            return false;
        }
        if (ins.isRipRelative) {
            if (ins.dispSize != 4) return false;
            const intptr_t origDest = targetBase + static_cast<intptr_t>(off + ins.len) + static_cast<intptr_t>(ins.disp);
            const intptr_t newDisp  = origDest - (trampBase + static_cast<intptr_t>(off + ins.len));
            if (newDisp < std::numeric_limits<int32_t>::min() || newDisp > std::numeric_limits<int32_t>::max()) {
                return false;
            }
            const int32_t d32 = static_cast<int32_t>(newDisp);
            std::memcpy(trampBytes + off + ins.dispOffset, &d32, sizeof(d32));
        }
        off += ins.len;
    }
    return off == prologueLen;
}

} // namespace

bool InstallInlineHook(InlineHook& hook, void* target, void* detour, void** outTrampoline) {
    if (!target || !detour) {
        return false;
    }

    auto* targetBytes = static_cast<uint8_t*>(target);
    bool hasRipRel = false;
    const size_t prologueLen = ComputeSafePrologueLen(targetBytes, 64, 14, &hasRipRel);
    if (prologueLen < 14 || prologueLen > 48) {
        return false;
    }

    constexpr size_t kTrampSize = 64;
    void* tramp = hasRipRel
        ? AllocTrampolineNear(target, kTrampSize)
        : VirtualAlloc(nullptr, kTrampSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!tramp) {
        return false;
    }

    auto* trampBytes = static_cast<uint8_t*>(tramp);
    std::memcpy(trampBytes, targetBytes, prologueLen);

    if (hasRipRel && !RelocatePrologue(trampBytes, targetBytes, prologueLen)) {
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }

    WriteAbsJump(trampBytes + prologueLen, reinterpret_cast<uint64_t>(targetBytes + prologueLen));

    DWORD trampOldProt = 0;
    if (!VirtualProtect(tramp, kTrampSize, PAGE_EXECUTE_READ, &trampOldProt)) {
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), tramp, kTrampSize);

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
        auto* trampBytes = static_cast<const uint8_t*>(hook.trampoline);
        auto* dstBytes   = static_cast<uint8_t*>(hook.target);
        std::memcpy(dstBytes, trampBytes, hook.prologueLen);

        // If any stolen instruction was RIP-relative, restore original displacement.
        const intptr_t targetBase = reinterpret_cast<intptr_t>(dstBytes);
        const intptr_t trampBase  = reinterpret_cast<intptr_t>(trampBytes);
        size_t off = 0;
        while (off < hook.prologueLen) {
            X64Insn ins;
            if (!DecodeX64Insn(trampBytes + off, hook.prologueLen - off, ins)) {
                break;
            }
            if (ins.isRipRelative && ins.dispSize == 4) {
                const intptr_t origDest = trampBase + static_cast<intptr_t>(off + ins.len) + static_cast<intptr_t>(ins.disp);
                const intptr_t origDisp = origDest - (targetBase + static_cast<intptr_t>(off + ins.len));
                if (origDisp >= std::numeric_limits<int32_t>::min() && origDisp <= std::numeric_limits<int32_t>::max()) {
                    const int32_t d32 = static_cast<int32_t>(origDisp);
                    std::memcpy(dstBytes + off + ins.dispOffset, &d32, sizeof(d32));
                }
            }
            off += ins.len;
        }

        DWORD dummy = 0;
        VirtualProtect(hook.target, hook.prologueLen, oldProt, &dummy);
        FlushInstructionCache(GetCurrentProcess(), hook.target, hook.prologueLen);
    }

    VirtualFree(hook.trampoline, 0, MEM_RELEASE);
    hook.trampoline = nullptr;
    hook.installed  = false;
}

} // namespace azlb
