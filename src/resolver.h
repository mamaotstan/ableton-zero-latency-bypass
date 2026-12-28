#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace azlb {

struct PeSectionSlice {
    uint32_t va      = 0;
    uint32_t vsize   = 0;
    uint32_t rawPtr  = 0;
    uint32_t rawSize = 0;
};

struct PeImageView {
    const uint8_t* base        = nullptr;
    size_t         size        = 0;
    uintptr_t      pointerBase = 0;
    bool           isFile      = false;

    PeSectionSlice text  = {};
    PeSectionSlice rdata = {};
    PeSectionSlice data  = {};
    PeSectionSlice pdata = {};

    std::vector<PeSectionSlice> sections;

    static bool FromLoadedModule(HMODULE hMod, PeImageView& out);
    static bool FromFileBuffer(const uint8_t* buf, size_t size, PeImageView& out);

    const uint8_t* RvaToPtr(uint32_t rva, size_t minBytes = 1) const;
    const uint8_t* SectionData(const PeSectionSlice& s, size_t* outSize) const;
    bool FindPdataFunction(uint32_t rva, uint32_t* outBegin, uint32_t* outEnd, bool* outChained = nullptr) const;
};

struct ResolvedOffsets {
    size_t offUnitDevice             = 0;
    size_t offModuleParent           = 0;
    size_t offModuleLatNode          = 0;
    size_t offLatNodeOwnLatency      = 0;
    size_t offLatNodeEffLatency      = 0;
    size_t offSolverNeedsLatencyCalc = 0;
    size_t offIsActiveProp           = 0;
    size_t offPropBoolValue          = 0;
    size_t offOnParam                = 0;
    size_t offParamTimeable          = 0;
    size_t offTimeableAutoState      = 0;
};

struct ResolvedTargets {
    uint32_t rvaConnectModel        = 0;
    uint32_t rvaDisconnectModel     = 0;
    uint32_t rvaNeedsUpdate         = 0;
    uint32_t rvaResetLatency        = 0;

    size_t   prologueConnectModel    = 0;
    size_t   prologueDisconnectModel = 0;
    size_t   prologueNeedsUpdate     = 0;
    size_t   prologueResetLatency    = 0;

    ResolvedOffsets offsets          = {};
    bool powerSwitchCrossChecked     = false;
    bool calcLatencyProximityOk      = false;
};

// Profile-free dynamic resolver using MSVC x64 RTTI vtables, .pdata function
// boundaries (filtering UNW_FLAG_CHAININFO), Boost.Python LOM property getters,
// and offset-independent structural analysis.
bool ResolveAbletonTargets(const PeImageView& img, ResolvedTargets& out, std::string& diagOut);

} // namespace azlb
