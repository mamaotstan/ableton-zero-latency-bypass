#include "../src/resolver.h"
#include "../src/x64_len.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

bool ReadFile(const char* path, std::vector<uint8_t>& out) {
    out.clear();
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    const std::streamsize sz = ifs.tellg();
    if (sz <= 0) return false;
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out.data()), sz));
}

void RunBuiltinTests() {
    using namespace azlb;

    // 1. Live 12.3.5 ConnectModel prologue -> 15 bytes
    const uint8_t p123[] = {
        0x48, 0x89, 0x5C, 0x24, 0x08,
        0x48, 0x89, 0x74, 0x24, 0x10,
        0x57,
        0x48, 0x83, 0xEC, 0x40,
        0x48, 0x89, 0x91, 0xA8, 0x00, 0x00, 0x00
    };
    bool hasRip = true;
    size_t len = ComputeSafePrologueLen(p123, sizeof(p123), 14, &hasRip);
    assert(len == 15 && !hasRip);

    // 2. Live 12.4 / 13.0b25 ConnectModel prologue -> 14 bytes
    const uint8_t p124[] = {
        0x40, 0x56,
        0x57,
        0x48, 0x83, 0xEC, 0x58,
        0x48, 0x89, 0x91, 0xA8, 0x00, 0x00, 0x00,
        0x48, 0x8B, 0xF1
    };
    len = ComputeSafePrologueLen(p124, sizeof(p124), 14, &hasRip);
    assert(len == 14 && !hasRip);

    // 3. DisconnectModel prologue -> 15 bytes
    const uint8_t pDisc[] = {
        0x48, 0x89, 0x5C, 0x24, 0x08,
        0x48, 0x89, 0x6C, 0x24, 0x10,
        0x48, 0x89, 0x74, 0x24, 0x18,
        0x57
    };
    len = ComputeSafePrologueLen(pDisc, sizeof(pDisc), 14, &hasRip);
    assert(len == 15 && !hasRip);

    // 4. NeedsUpdate prologue -> 17 bytes
    const uint8_t pNeeds[] = {
        0x48, 0x89, 0x5C, 0x24, 0x08,
        0x57,
        0x48, 0x83, 0xEC, 0x20,
        0x80, 0xB9, 0x42, 0x01, 0x00, 0x00, 0x00,
        0x75, 0x5F
    };
    len = ComputeSafePrologueLen(pNeeds, sizeof(pNeeds), 14, &hasRip);
    assert(len == 17 && !hasRip);

    // 5. ResetLatency prologue -> 16 bytes
    const uint8_t pReset[] = {
        0x40, 0x53,
        0x48, 0x83, 0xEC, 0x20,
        0x48, 0x8B, 0x99, 0x00, 0x01, 0x00, 0x00,
        0x48, 0x85, 0xDB,
        0x74, 0x29
    };
    len = ComputeSafePrologueLen(pReset, sizeof(pReset), 14, &hasRip);
    assert(len == 16 && !hasRip);

    // 6. RIP-relative LEA + MOV must set hasRipRel == true
    const uint8_t pRip[] = {
        0x48, 0x8D, 0x05, 0x12, 0x34, 0x56, 0x00, // lea rax, [rip + 0x563412] (7)
        0x48, 0x8B, 0x0D, 0xAA, 0xBB, 0xCC, 0x00, // mov rcx, [rip + 0xCCBBAA] (7)
        0xC3
    };
    len = ComputeSafePrologueLen(pRip, sizeof(pRip), 14, &hasRip);
    assert(len == 14 && hasRip);

    // 7. Relative call / jmp / jne inside first 14 bytes must be rejected
    const uint8_t pCall[] = {
        0x48, 0x83, 0xEC, 0x28,
        0xE8, 0x00, 0x00, 0x00, 0x00,
        0x48, 0x83, 0xC4, 0x28,
        0xC3
    };
    assert(ComputeSafePrologueLen(pCall, sizeof(pCall), 14, &hasRip) == 0);

    const uint8_t pJne[] = {
        0x48, 0x85, 0xC9,
        0x75, 0x10,
        0x48, 0x83, 0xEC, 0x20,
        0x48, 0x8B, 0x01,
        0x48, 0x83, 0xC4, 0x20,
        0xC3
    };
    assert(ComputeSafePrologueLen(pJne, sizeof(pJne), 14, &hasRip) == 0);

    // 8. Negative PE tests: empty / truncated / invalid buffers
    PeImageView img;
    assert(!PeImageView::FromFileBuffer(nullptr, 0, img));
    uint8_t tiny[32] = {};
    assert(!PeImageView::FromFileBuffer(tiny, sizeof(tiny), img));
    uint8_t bogus[512] = {};
    bogus[0] = 'M'; bogus[1] = 'Z';
    const int32_t badPeOff = 0x40;
    std::memcpy(bogus + 0x3C, &badPeOff, 4);
    assert(!PeImageView::FromFileBuffer(bogus, sizeof(bogus), img));

    std::printf("PASS: x64 decoder & negative PE synthetic tests\n");
}

} // namespace

int main(int argc, char** argv) {
    RunBuiltinTests();

    if (argc <= 1) {
        return 0;
    }

    int failures = 0;
    for (int i = 1; i < argc; ++i) {
        const char* path = argv[i];
        std::vector<uint8_t> buf;
        if (!ReadFile(path, buf)) {
            std::printf("FAIL: could not read %s\n", path);
            ++failures;
            continue;
        }
        azlb::PeImageView img;
        if (!azlb::PeImageView::FromFileBuffer(buf.data(), buf.size(), img)) {
            std::printf("FAIL: invalid PE64 image %s\n", path);
            ++failures;
            continue;
        }
        azlb::ResolvedTargets resolved;
        std::string diag;
        if (!azlb::ResolveAbletonTargets(img, resolved, diag)) {
            std::printf("FAIL: %s -> %s\n", path, diag.c_str());
            ++failures;
            continue;
        }
        std::printf("PASS: %s\n  %s\n", path, diag.c_str());
    }

    return failures == 0 ? 0 : 1;
}
