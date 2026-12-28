#include "resolver.h"
#include "x64_len.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace azlb {

namespace {

bool ParsePeHeaders(const uint8_t* base, size_t maxSize, bool isFile, PeImageView& out) {
    out = {};
    if (!base || maxSize < sizeof(IMAGE_DOS_HEADER)) return false;

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return false;
    const size_t ntOff = static_cast<size_t>(dos->e_lfanew);
    if (ntOff > maxSize || maxSize - ntOff < sizeof(IMAGE_NT_HEADERS64)) return false;

    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + ntOff);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    if (nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) return false;
    if (nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;

    const size_t secOff = ntOff + 4 + sizeof(IMAGE_FILE_HEADER) + nt->FileHeader.SizeOfOptionalHeader;
    const size_t numSec = nt->FileHeader.NumberOfSections;
    if (numSec == 0 || numSec > 96) return false;
    if (secOff > maxSize || maxSize - secOff < numSec * sizeof(IMAGE_SECTION_HEADER)) return false;

    if (!isFile && maxSize < nt->OptionalHeader.SizeOfImage) {
        return false;
    }

    out.base        = base;
    out.size        = maxSize;
    out.isFile      = isFile;
    out.pointerBase = isFile ? static_cast<uintptr_t>(nt->OptionalHeader.ImageBase)
                             : reinterpret_cast<uintptr_t>(base);

    const auto* sec = reinterpret_cast<const IMAGE_SECTION_HEADER*>(base + secOff);
    out.sections.reserve(numSec);

    auto matchName = [](const BYTE name[8], const char* target) -> bool {
        const size_t len = std::strlen(target);
        if (len > 8) return false;
        if (std::memcmp(name, target, len) != 0) return false;
        for (size_t i = len; i < 8; ++i) {
            if (name[i] != 0) return false;
        }
        return true;
    };

    for (size_t i = 0; i < numSec; ++i) {
        PeSectionSlice s;
        s.va      = sec[i].VirtualAddress;
        s.vsize   = sec[i].Misc.VirtualSize;
        s.rawPtr  = sec[i].PointerToRawData;
        s.rawSize = sec[i].SizeOfRawData;
        if (s.vsize == 0) s.vsize = s.rawSize;

        if (isFile) {
            if (s.rawPtr > maxSize || maxSize - s.rawPtr < s.rawSize) {
                return false;
            }
        } else {
            if (s.va > maxSize || maxSize - s.va < s.vsize) {
                return false;
            }
        }

        out.sections.push_back(s);
        if (matchName(sec[i].Name, ".text"))       out.text  = s;
        else if (matchName(sec[i].Name, ".rdata")) out.rdata = s;
        else if (matchName(sec[i].Name, ".data"))  out.data  = s;
        else if (matchName(sec[i].Name, ".pdata")) out.pdata = s;
    }

    // Prefer Exception DataDirectory over section name if present.
    const auto& excDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (excDir.VirtualAddress != 0 && excDir.Size >= 12) {
        for (const auto& s : out.sections) {
            if (excDir.VirtualAddress >= s.va && excDir.VirtualAddress < s.va + s.vsize) {
                const uint32_t delta = excDir.VirtualAddress - s.va;
                const uint32_t avail = isFile
                    ? (delta < s.rawSize ? s.rawSize - delta : 0)
                    : (delta < s.vsize ? s.vsize - delta : 0);
                const uint32_t sz = std::min<uint32_t>(excDir.Size, avail);
                if (sz >= 12 && (sz % 12) == 0) {
                    out.pdata.va      = excDir.VirtualAddress;
                    out.pdata.vsize   = sz;
                    out.pdata.rawPtr  = s.rawPtr + delta;
                    out.pdata.rawSize = sz;
                }
                break;
            }
        }
    }

    return out.text.vsize > 0 && out.rdata.vsize > 0 && out.data.vsize > 0 && out.pdata.vsize >= 12;
}

std::vector<size_t> FindAllBytes(const uint8_t* hay, size_t hayLen, const uint8_t* needle, size_t needleLen) {
    std::vector<size_t> hits;
    if (!hay || !needle || needleLen == 0 || hayLen < needleLen) return hits;

    const uint8_t first = needle[0];
    size_t pos = 0;
    const size_t limit = hayLen - needleLen;
    while (pos <= limit) {
        const void* found = std::memchr(hay + pos, first, (limit - pos) + 1);
        if (!found) break;
        const size_t idx = static_cast<const uint8_t*>(found) - hay;
        if (needleLen == 1 || std::memcmp(hay + idx + 1, needle + 1, needleLen - 1) == 0) {
            hits.push_back(idx);
        }
        pos = idx + 1;
    }
    return hits;
}

std::vector<uint32_t> FindAllLeaXrefs(const PeImageView& img, uint32_t targetRva) {
    std::vector<uint32_t> xrefs;
    size_t textSize = 0;
    const uint8_t* text = img.SectionData(img.text, &textSize);
    if (!text || textSize < 7) return xrefs;

    const size_t limit = textSize - 7;
    for (size_t i = 0; i <= limit; ++i) {
        const uint8_t b0 = text[i];
        if ((b0 == 0x48 || b0 == 0x4C) && text[i + 1] == 0x8D && (text[i + 2] & 0xC7) == 0x05) {
            int32_t disp = 0;
            std::memcpy(&disp, text + i + 3, 4);
            const int64_t dst = static_cast<int64_t>(img.text.va + i + 7) + static_cast<int64_t>(disp);
            if (dst == static_cast<int64_t>(targetRva)) {
                xrefs.push_back(static_cast<uint32_t>(img.text.va + i));
            }
        }
    }
    return xrefs;
}

bool FindUniqueNullTermString(const PeImageView& img, const char* str, uint32_t* outRva) {
    if (!str || !outRva) return false;
    size_t rdataSize = 0;
    const uint8_t* rdata = img.SectionData(img.rdata, &rdataSize);
    if (!rdata) return false;

    const size_t slen = std::strlen(str);
    std::vector<uint8_t> needle(slen + 2, 0);
    std::memcpy(needle.data() + 1, str, slen);

    auto hits = FindAllBytes(rdata, rdataSize, needle.data(), needle.size());
    if (hits.size() != 1) return false;
    *outRva = static_cast<uint32_t>(img.rdata.va + hits[0] + 1);
    return true;
}

bool FindPrimaryVtable(const PeImageView& img, const char* className, std::vector<uint32_t>& outSlots, std::string& errOut) {
    outSlots.clear();
    size_t dataSize = 0;
    const uint8_t* data = img.SectionData(img.data, &dataSize);
    size_t rdataSize = 0;
    const uint8_t* rdata = img.SectionData(img.rdata, &rdataSize);
    if (!data || !rdata) {
        errOut = "missing .data or .rdata";
        return false;
    }

    const std::string mangled = std::string(".?AV") + className + "@@";
    std::vector<uint8_t> tdName(mangled.size() + 1, 0);
    std::memcpy(tdName.data(), mangled.data(), mangled.size());

    auto tdHits = FindAllBytes(data, dataSize, tdName.data(), tdName.size());
    if (tdHits.size() != 1 || tdHits[0] < 16) {
        errOut = std::string("RTTI TypeDescriptor for ") + className + ": " + std::to_string(tdHits.size()) + " matches";
        return false;
    }

    const uint32_t tdRva = static_cast<uint32_t>(img.data.va + tdHits[0] - 16);
    uint8_t tdBytes[4];
    std::memcpy(tdBytes, &tdRva, 4);

    // Search for primary MSVC x64 CompleteObjectLocator (sig=1, offset=0, cdOffset=0, pTD=tdRva, pSelf=colRva).
    std::vector<uint32_t> vtRvas;
    auto tdRefs = FindAllBytes(rdata, rdataSize, tdBytes, 4);
    for (size_t refOff : tdRefs) {
        if (refOff < 12 || refOff + 12 > rdataSize) continue;
        const size_t colOff = refOff - 12;
        uint32_t col[6] = {};
        std::memcpy(col, rdata + colOff, sizeof(col));
        const uint32_t colRva = static_cast<uint32_t>(img.rdata.va + colOff);
        if (col[0] != 1 || col[1] != 0 || col[2] != 0 || col[3] != tdRva || col[5] != colRva) {
            continue;
        }

        const uint64_t colVa = static_cast<uint64_t>(img.pointerBase) + colRva;
        uint8_t colVaBytes[8];
        std::memcpy(colVaBytes, &colVa, 8);
        auto colPtrHits = FindAllBytes(rdata, rdataSize, colVaBytes, 8);
        for (size_t pOff : colPtrHits) {
            if ((pOff & 7) != 0) continue;
            if (pOff + 8 >= rdataSize) continue;
            vtRvas.push_back(static_cast<uint32_t>(img.rdata.va + pOff + 8));
        }
    }

    if (vtRvas.size() != 1) {
        errOut = std::string("RTTI primary vtable for ") + className + ": " + std::to_string(vtRvas.size()) + " matches";
        return false;
    }

    const size_t vtOff = vtRvas[0] - img.rdata.va;
    const uint64_t textLo = static_cast<uint64_t>(img.pointerBase) + img.text.va;
    const uint64_t textHi = textLo + img.text.vsize;
    constexpr size_t kMaxSlots = 256;

    for (size_t i = 0; i < kMaxSlots; ++i) {
        if (vtOff + (i + 1) * 8 > rdataSize) break;
        uint64_t fnVa = 0;
        std::memcpy(&fnVa, rdata + vtOff + i * 8, 8);
        if (fnVa < textLo || fnVa >= textHi) break;
        outSlots.push_back(static_cast<uint32_t>(fnVa - img.pointerBase));
    }

    if (outSlots.empty()) {
        errOut = std::string("RTTI vtable empty for ") + className;
        return false;
    }
    return true;
}

bool IsIndirectCall(const X64Insn& ins) {
    return !ins.isVex && !ins.isTwoByte && ins.opcode == 0xFF && ins.hasModRM && !ins.RexR() && ins.reg == 2;
}

bool IsRet(const X64Insn& ins) {
    return !ins.isVex && !ins.isTwoByte && (ins.opcode == 0xC3 || ins.opcode == 0xC2);
}

bool IsMovMemRcxFromRdx(const X64Insn& ins, size_t minDisp, size_t maxDisp, uint32_t* outDisp) {
    // mov qword ptr [rcx + disp], rdx
    if (!ins.isVex && !ins.isTwoByte && ins.RexW() && ins.opcode == 0x89 &&
        ins.hasModRM && ins.mod != 3 && !ins.hasSib && ins.reg == 2 && ins.rm == 1 && ins.hasDisp) {
        if (ins.disp >= static_cast<int32_t>(minDisp) && ins.disp <= static_cast<int32_t>(maxDisp)) {
            if (outDisp) *outDisp = static_cast<uint32_t>(ins.disp);
            return true;
        }
    }
    return false;
}

bool IsMovRegFromRdxMem(const X64Insn& ins, uint8_t dstReg, size_t minDisp, size_t maxDisp, uint32_t* outDisp) {
    // mov dstReg64, qword ptr [rdx + disp]
    if (!ins.isVex && !ins.isTwoByte && ins.RexW() && ins.opcode == 0x8B &&
        ins.hasModRM && ins.mod != 3 && !ins.hasSib && ins.reg == dstReg && ins.rm == 2 && ins.hasDisp) {
        if (ins.disp >= static_cast<int32_t>(minDisp) && ins.disp <= static_cast<int32_t>(maxDisp)) {
            if (outDisp) *outDisp = static_cast<uint32_t>(ins.disp);
            return true;
        }
    }
    return false;
}

bool ResolveConnectAndDisconnect(
    const PeImageView& img,
    uint32_t* outConnectRva,
    uint32_t* outDisconnectRva,
    size_t* outOffUnitDevice,
    size_t* outOffOnParam,
    bool* outCrossChecked,
    std::string& errOut)
{
    std::vector<uint32_t> unitSlots;
    if (!FindPrimaryVtable(img, "ADeviceUnit", unitSlots, errOut)) {
        return false;
    }

    struct ConnectHit {
        size_t   slot;
        uint32_t rva;
        uint32_t offUnitDev;
        uint32_t offOnParam;
    };
    std::vector<ConnectHit> connHits;

    for (size_t s = 0; s < unitSlots.size(); ++s) {
        const uint32_t rva = unitSlots[s];
        const uint8_t* code = img.RvaToPtr(rva, 64);
        if (!code) continue;

        uint32_t offDev = 0;
        uint32_t offOn  = 0;
        bool hasDev = false;
        bool hasOn  = false;
        bool hasVcall = false;

        size_t off = 0;
        while (off < 80) {
            X64Insn ins;
            if (!DecodeX64Insn(code + off, 80 - off, ins)) break;
            if (IsIndirectCall(ins)) {
                hasVcall = true;
                break;
            }
            if (ins.isRelBranch || IsRet(ins)) break;

            if (off < 64) {
                uint32_t d = 0;
                if (!hasDev && IsMovMemRcxFromRdx(ins, 0x20, 0x1000, &d)) {
                    offDev = d;
                    hasDev = true;
                } else if (hasDev && !hasOn && IsMovRegFromRdxMem(ins, 2, 0x40, 0x1000, &d)) {
                    offOn = d;
                    hasOn = true;
                }
            }
            off += ins.len;
        }

        if (hasDev && hasOn && hasVcall) {
            connHits.push_back({ s, rva, offDev, offOn });
        }
    }

    if (connHits.size() != 1) {
        errOut = "ADeviceUnit::ConnectModel: " + std::to_string(connHits.size()) + " candidates";
        return false;
    }

    const ConnectHit& ch = connHits[0];

    // Cross-check offOnParam against ADevicePowerSwitch::vtable
    std::vector<uint32_t> psSlots;
    if (!FindPrimaryVtable(img, "ADevicePowerSwitch", psSlots, errOut)) {
        return false;
    }

    std::vector<uint32_t> psOnParams;
    for (uint32_t rva : psSlots) {
        const uint8_t* code = img.RvaToPtr(rva, 64);
        if (!code) continue;

        bool hasStore = false;
        bool hasLoad  = false;
        uint32_t offOn = 0;
        size_t off = 0;
        while (off < 64) {
            X64Insn ins;
            if (!DecodeX64Insn(code + off, 64 - off, ins)) break;
            if (IsIndirectCall(ins) || ins.isRelBranch || IsRet(ins)) break;

            uint32_t d = 0;
            if (!hasStore && IsMovMemRcxFromRdx(ins, 0x20, 0x1000, &d)) {
                hasStore = true;
            } else if (hasStore && !hasLoad && IsMovRegFromRdxMem(ins, 1, 0x40, 0x1000, &d)) {
                offOn = d;
                hasLoad = true;
                break;
            }
            off += ins.len;
        }
        if (hasStore && hasLoad) {
            psOnParams.push_back(offOn);
        }
    }

    if (psOnParams.size() != 1 || psOnParams[0] != ch.offOnParam) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "ADevicePowerSwitch cross-check failed (count=%zu, unit=0x%X, switch=0x%X)",
                      psOnParams.size(), ch.offOnParam, psOnParams.empty() ? 0u : psOnParams[0]);
        errOut = buf;
        return false;
    }

    // Locate ADeviceUnit::DisconnectModel in the same vtable
    std::vector<uint32_t> discHits;
    for (size_t s = 0; s < unitSlots.size(); ++s) {
        if (s == ch.slot) continue;
        const uint32_t rva = unitSlots[s];
        uint32_t fnBegin = 0, fnEnd = 0;
        bool chained = false;
        size_t scanLimit = 512;
        if (img.FindPdataFunction(rva, &fnBegin, &fnEnd, &chained) && fnBegin == rva) {
            scanLimit = std::min<size_t>(512, fnEnd - fnBegin);
        }
        const uint8_t* code = img.RvaToPtr(rva, std::min<size_t>(scanLimit, 32));
        if (!code) continue;

        bool hasLeaUnitDev = false;
        bool hasLoadOnParam = false;
        size_t off = 0;
        size_t insIdx = 0;
        while (off < scanLimit) {
            X64Insn ins;
            if (!DecodeX64Insn(code + off, scanLimit - off, ins)) break;

            if (insIdx < 12 && !ins.isVex && !ins.isTwoByte && ins.RexW() && ins.opcode == 0x8D &&
                ins.hasModRM && ins.mod != 3 && !ins.hasSib && ins.rm == 1 && ins.hasDisp &&
                ins.disp == static_cast<int32_t>(ch.offUnitDev)) {
                hasLeaUnitDev = true;
            }
            uint32_t d = 0;
            if (IsMovRegFromRdxMem(ins, 2, ch.offOnParam, ch.offOnParam, &d)) {
                hasLoadOnParam = true;
            }
            off += ins.len;
            ++insIdx;
        }

        if (hasLeaUnitDev && hasLoadOnParam) {
            discHits.push_back(rva);
        }
    }

    if (discHits.size() != 1) {
        errOut = "ADeviceUnit::DisconnectModel: " + std::to_string(discHits.size()) + " candidates";
        return false;
    }

    *outConnectRva    = ch.rva;
    *outDisconnectRva = discHits[0];
    *outOffUnitDevice = ch.offUnitDev;
    *outOffOnParam    = ch.offOnParam;
    *outCrossChecked  = true;
    return true;
}

bool ResolveModuleParentOffset(const PeImageView& img, size_t* outParentOff, std::string& errOut) {
    std::vector<uint32_t> slots;
    if (!FindPrimaryVtable(img, "AModule", slots, errOut)) {
        return false;
    }

    std::vector<uint32_t> hits;
    for (uint32_t rva : slots) {
        const uint8_t* code = img.RvaToPtr(rva, 32);
        if (!code) continue;

        X64Insn i0, i1, i2, i3, i4;
        size_t o = 0;
        if (!DecodeX64Insn(code + o, 32 - o, i0)) continue; o += i0.len;
        if (!DecodeX64Insn(code + o, 32 - o, i1)) continue; o += i1.len;
        if (!DecodeX64Insn(code + o, 32 - o, i2)) continue; o += i2.len;
        if (!DecodeX64Insn(code + o, 32 - o, i3)) continue; o += i3.len;
        if (!DecodeX64Insn(code + o, 32 - o, i4)) continue;

        // mov rax, [rcx + disp]
        const bool isLoad = !i0.isVex && !i0.isTwoByte && i0.RexW() && i0.opcode == 0x8B &&
                            i0.hasModRM && i0.mod != 3 && !i0.hasSib && i0.reg == 0 && i0.rm == 1 &&
                            i0.hasDisp && i0.disp >= 0x08 && i0.disp <= 0x200;
        // test rax, rax
        const bool isTest = !i1.isVex && !i1.isTwoByte && i1.RexW() && i1.opcode == 0x85 &&
                            i1.hasModRM && i1.mod == 3 && i1.reg == 0 && i1.rm == 0;
        // je rel8 / rel32
        const bool isJe   = i2.isRelBranch && ((!i2.isTwoByte && i2.opcode == 0x74) || (i2.isTwoByte && i2.opcode == 0x84));
        // mov rdx, rcx
        const bool isMovRdxRcx = !i3.isVex && !i3.isTwoByte && i3.RexW() && i3.hasModRM && i3.mod == 3 &&
                                 ((i3.opcode == 0x89 && i3.reg == 1 && i3.rm == 2) ||
                                  (i3.opcode == 0x8B && i3.reg == 2 && i3.rm == 1));
        // mov rcx, rax
        const bool isMovRcxRax = !i4.isVex && !i4.isTwoByte && i4.RexW() && i4.hasModRM && i4.mod == 3 &&
                                 ((i4.opcode == 0x89 && i4.reg == 0 && i4.rm == 1) ||
                                  (i4.opcode == 0x8B && i4.reg == 1 && i4.rm == 0));

        if (isLoad && isTest && isJe && isMovRdxRcx && isMovRcxRax) {
            hits.push_back(static_cast<uint32_t>(i0.disp));
        }
    }

    if (hits.size() != 1) {
        errOut = "AModule parent offset: " + std::to_string(hits.size()) + " candidates";
        return false;
    }

    *outParentOff = hits[0];
    return true;
}

bool ResolveResetLatency(
    const PeImageView& img,
    uint32_t* outRva,
    size_t* outOffLatNode,
    size_t* outOffOwn,
    size_t* outOffEff,
    std::string& errOut)
{
    static const char* kCandidates[] = { "ABoolModule", "ADoubleModule", "AIntModule" };
    std::string lastErr;

    for (const char* cls : kCandidates) {
        std::vector<uint32_t> slots;
        if (!FindPrimaryVtable(img, cls, slots, lastErr)) {
            continue;
        }

        struct Hit {
            uint32_t rva;
            uint32_t offLatNode;
            uint32_t offOwn;
            uint32_t offEff;
        };
        std::vector<Hit> hits;

        for (uint32_t rva : slots) {
            uint32_t fnBegin = 0, fnEnd = 0;
            bool chained = false;
            if (!img.FindPdataFunction(rva, &fnBegin, &fnEnd, &chained) || chained || fnBegin != rva) {
                continue;
            }
            const size_t fnLen = fnEnd - fnBegin;
            if (fnLen < 40 || fnLen > 160) continue;

            const uint8_t* code = img.RvaToPtr(rva, fnLen);
            if (!code) continue;

            bool hasLatNode = false;
            uint8_t latNodeReg = 0;
            uint32_t offLatNode = 0;
            bool seenVcall = false;
            bool hasOwn = false;
            uint8_t valReg = 0;
            uint32_t offOwn = 0;
            bool hasEff = false;
            uint32_t offEff = 0;

            size_t off = 0;
            while (off < fnLen) {
                X64Insn ins;
                if (!DecodeX64Insn(code + off, fnLen - off, ins)) break;

                if (!hasLatNode && !ins.isVex && !ins.isTwoByte && ins.RexW() && ins.opcode == 0x8B &&
                    ins.hasModRM && ins.mod != 3 && !ins.hasSib && ins.rm == 1 &&
                    ins.reg != 1 && ins.reg != 4 && ins.hasDisp &&
                    ins.disp >= 0x40 && ins.disp <= 0x400) {
                    hasLatNode = true;
                    latNodeReg = ins.reg;
                    offLatNode = static_cast<uint32_t>(ins.disp);
                } else if (IsIndirectCall(ins)) {
                    seenVcall = true;
                } else if (seenVcall && hasLatNode && !ins.isVex && !ins.isTwoByte && !ins.RexW() && ins.hasModRM && ins.mod != 3 && !ins.hasSib && ins.hasDisp) {
                    if (!hasOwn && ins.opcode == 0x8B && ins.rm == latNodeReg && ins.disp >= 0x10 && ins.disp <= 0x200) {
                        hasOwn = true;
                        valReg = ins.reg;
                        offOwn = static_cast<uint32_t>(ins.disp);
                    } else if (hasOwn && !hasEff && ins.opcode == 0x89 && ins.rm == latNodeReg && ins.reg == valReg &&
                               ins.disp >= 0x10 && ins.disp <= 0x200 && static_cast<uint32_t>(ins.disp) != offOwn) {
                        hasEff = true;
                        offEff = static_cast<uint32_t>(ins.disp);
                    }
                }
                off += ins.len;
            }

            if (hasLatNode && seenVcall && hasOwn && hasEff) {
                hits.push_back({ rva, offLatNode, offOwn, offEff });
            }
        }

        if (hits.size() == 1) {
            *outRva        = hits[0].rva;
            *outOffLatNode = hits[0].offLatNode;
            *outOffOwn     = hits[0].offOwn;
            *outOffEff     = hits[0].offEff;
            return true;
        }
        lastErr = std::string(cls) + "::ResetLatencyForSolver: " + std::to_string(hits.size()) + " candidates";
    }

    errOut = lastErr.empty() ? "ResetLatencyForSolver: no matching module vtable" : lastErr;
    return false;
}

std::vector<uint32_t> FindCandidateR8GettersBeforeXref(const PeImageView& img, uint32_t xrefRva) {
    std::vector<uint32_t> getters;
    const uint32_t winStart = (xrefRva > img.text.va + 160) ? (xrefRva - 160) : img.text.va;
    const size_t winLen = xrefRva - winStart;
    const uint8_t* win = img.RvaToPtr(winStart, winLen);
    if (!win || winLen < 7) return getters;

    // Collect `4C 8D 05 <disp32>` (lea r8, [rip + disp32]) pointing into .text
    for (size_t i = 0; i + 7 <= winLen; ++i) {
        if (win[i] == 0x4C && win[i + 1] == 0x8D && win[i + 2] == 0x05) {
            int32_t disp = 0;
            std::memcpy(&disp, win + i + 3, 4);
            const int64_t tgt = static_cast<int64_t>(winStart + i + 7) + static_cast<int64_t>(disp);
            if (tgt >= static_cast<int64_t>(img.text.va) && tgt < static_cast<int64_t>(img.text.va + img.text.vsize)) {
                getters.push_back(static_cast<uint32_t>(tgt));
            }
        }
    }
    std::reverse(getters.begin(), getters.end()); // closest before xref first
    return getters;
}

bool ResolveIsActiveOffsets(const PeImageView& img, size_t* outActiveProp, size_t* outBoolValue, std::string& errOut) {
    uint32_t strRva = 0;
    if (!FindUniqueNullTermString(img, "is_active", &strRva)) {
        errOut = "LOM string 'is_active' not unique in .rdata";
        return false;
    }

    auto xrefs = FindAllLeaXrefs(img, strRva);
    std::vector<std::pair<uint32_t, uint32_t>> matches;

    for (uint32_t xr : xrefs) {
        auto getters = FindCandidateR8GettersBeforeXref(img, xr);
        if (getters.empty()) continue;
        // Inspect the closest lea r8, [rip+getter] before the string xref
        const uint32_t gRva = getters[0];
        const uint8_t* code = img.RvaToPtr(gRva, 32);
        if (!code) continue;

        X64Insn i0, i1, i2, i3;
        size_t o = 0;
        if (!DecodeX64Insn(code + o, 32 - o, i0)) continue; o += i0.len;
        if (!DecodeX64Insn(code + o, 32 - o, i1)) continue; o += i1.len;
        if (!DecodeX64Insn(code + o, 32 - o, i2)) continue; o += i2.len;
        if (!DecodeX64Insn(code + o, 32 - o, i3)) continue;

        const bool ok0 = !i0.isVex && !i0.isTwoByte && i0.RexW() && i0.opcode == 0x8B &&
                         i0.hasModRM && i0.mod != 3 && !i0.hasSib && i0.rm == 1 && i0.hasDisp &&
                         i0.disp >= 0x08 && i0.disp <= 0x40;
        const bool ok1 = ok0 && !i1.isVex && !i1.isTwoByte && i1.RexW() && i1.opcode == 0x8B &&
                         i1.hasModRM && i1.mod != 3 && !i1.hasSib && i1.rm == i0.reg && i1.hasDisp &&
                         i1.disp >= 0x40 && i1.disp <= 0x800;
        const bool ok2 = ok1 && !i2.isVex && i2.isTwoByte && !i2.RexW() && i2.opcode == 0xB6 &&
                         i2.hasModRM && i2.mod != 3 && !i2.hasSib && i2.reg == 0 && i2.rm == i1.reg &&
                         i2.hasDisp && i2.disp >= 0x08 && i2.disp <= 0x200;
        const bool ok3 = ok2 && IsRet(i3);

        if (ok3) {
            std::pair<uint32_t, uint32_t> p = { static_cast<uint32_t>(i1.disp), static_cast<uint32_t>(i2.disp) };
            if (std::find(matches.begin(), matches.end(), p) == matches.end()) {
                matches.push_back(p);
            }
        }
    }

    if (matches.size() != 1) {
        errOut = "LOM is_active getter: " + std::to_string(matches.size()) + " unique offset pairs";
        return false;
    }

    *outActiveProp = matches[0].first;
    *outBoolValue  = matches[0].second;
    return true;
}

bool ResolveAutomationStateOffsets(const PeImageView& img, size_t* outTimeable, size_t* outAutoState, std::string& errOut) {
    uint32_t strRva = 0;
    if (!FindUniqueNullTermString(img, "automation_state", &strRva)) {
        errOut = "LOM string 'automation_state' not unique in .rdata";
        return false;
    }

    auto xrefs = FindAllLeaXrefs(img, strRva);
    std::vector<std::pair<uint32_t, uint32_t>> matches;

    for (uint32_t xr : xrefs) {
        auto getters = FindCandidateR8GettersBeforeXref(img, xr);
        if (getters.empty()) continue;
        const uint32_t gRva = getters[0];
        const uint8_t* code = img.RvaToPtr(gRva, 48);
        if (!code) continue;

        bool hasHandle = false;
        uint8_t handleReg = 0;
        bool hasTimeable = false;
        uint8_t timeableReg = 0;
        uint32_t offTimeable = 0;
        bool hasAuto = false;
        uint8_t autoReg = 0;
        uint32_t offAuto = 0;
        bool hasCmpNeg99 = false;
        bool hasCmovne = false;
        bool endedRet = false;
        bool aborted = false;

        size_t off = 0;
        for (int n = 0; n < 10 && off < 48; ++n) {
            X64Insn ins;
            if (!DecodeX64Insn(code + off, 48 - off, ins)) { aborted = true; break; }
            if (IsRet(ins)) { endedRet = true; break; }
            if (ins.isRelBranch || IsIndirectCall(ins)) { aborted = true; break; }

            if (!hasHandle && !ins.isVex && !ins.isTwoByte && ins.RexW() && ins.opcode == 0x8B &&
                ins.hasModRM && ins.mod != 3 && !ins.hasSib && ins.rm == 1 && ins.hasDisp &&
                ins.disp >= 0x08 && ins.disp <= 0x40) {
                hasHandle = true;
                handleReg = ins.reg;
            } else if (hasHandle && !hasTimeable && !ins.isVex && !ins.isTwoByte && ins.RexW() && ins.opcode == 0x8B &&
                       ins.hasModRM && ins.mod != 3 && !ins.hasSib && ins.rm == handleReg && ins.hasDisp &&
                       ins.disp >= 0x40 && ins.disp <= 0x800) {
                hasTimeable = true;
                timeableReg = ins.reg;
                offTimeable = static_cast<uint32_t>(ins.disp);
            } else if (hasTimeable && !hasAuto && !ins.isVex && !ins.isTwoByte && !ins.RexW() && ins.opcode == 0x8B &&
                       ins.hasModRM && ins.mod != 3 && !ins.hasSib && ins.rm == timeableReg && ins.hasDisp &&
                       ins.disp >= 0x20 && ins.disp <= 0x400) {
                hasAuto = true;
                autoReg = ins.reg;
                offAuto = static_cast<uint32_t>(ins.disp);
            } else if (hasAuto && !hasCmpNeg99 && !ins.isVex && !ins.isTwoByte && ins.opcode == 0x83 &&
                       ins.hasModRM && ins.mod == 3 && ins.reg == 7 && ins.rm == autoReg && ins.hasImm && ins.imm == -99) {
                hasCmpNeg99 = true;
            } else if (hasCmpNeg99 && !hasCmovne && !ins.isVex && ins.isTwoByte && ins.opcode == 0x45) {
                hasCmovne = true;
            }

            off += ins.len;
        }

        if (!aborted && endedRet && hasTimeable && hasAuto && hasCmpNeg99 && hasCmovne) {
            std::pair<uint32_t, uint32_t> p = { offTimeable, offAuto };
            if (std::find(matches.begin(), matches.end(), p) == matches.end()) {
                matches.push_back(p);
            }
        }
    }

    if (matches.size() != 1) {
        errOut = "LOM automation_state getter: " + std::to_string(matches.size()) + " unique offset pairs";
        return false;
    }

    *outTimeable  = matches[0].first;
    *outAutoState = matches[0].second;
    return true;
}

bool IsAlignedInsnInFunction(const PeImageView& img, uint32_t fnBegin, uint32_t fnEnd, uint32_t targetRva) {
    if (targetRva < fnBegin || targetRva >= fnEnd) return false;
    const size_t len = fnEnd - fnBegin;
    const uint8_t* code = img.RvaToPtr(fnBegin, len);
    if (!code) return false;

    size_t off = 0;
    const uint32_t relTarget = targetRva - fnBegin;
    while (off < len) {
        if (off == relTarget) return true;
        if (off > relTarget)  return false;
        X64Insn ins;
        if (!DecodeX64Insn(code + off, len - off, ins)) return false;
        off += ins.len;
    }
    return false;
}

bool ResolveNeedsUpdate(
    const PeImageView& img,
    uint32_t* outRva,
    size_t* outOffDirty,
    bool* outProximityOk,
    std::string& errOut)
{
    size_t textSize = 0;
    const uint8_t* text = img.SectionData(img.text, &textSize);
    if (!text || textSize < 37) {
        errOut = "NeedsUpdate: .text too small";
        return false;
    }

    struct Hit {
        uint32_t fnBegin;
        uint32_t offDirty;
    };
    std::vector<Hit> hits;

    const size_t limit = textSize - 37;
    for (size_t i = 0; i <= limit; ++i) {
        if (text[i] != 0x80 || text[i + 1] != 0xB9 || text[i + 6] != 0x00 || text[i + 7] != 0x75) {
            continue;
        }
        if (text[i + 9] != 0x80 || text[i + 10] != 0xB9 || text[i + 15] != 0x00 || text[i + 16] != 0x75) {
            continue;
        }
        if (text[i + 18] != 0x48 || text[i + 19] != 0x83 || text[i + 20] != 0xB9 || text[i + 25] != 0x00 || text[i + 26] != 0x75) {
            continue;
        }
        if (text[i + 28] != 0x80 || text[i + 29] != 0xB9 || text[i + 34] != 0x00 || text[i + 35] != 0x75) {
            continue;
        }

        uint32_t d1 = 0, d2 = 0, d3 = 0, d4 = 0;
        std::memcpy(&d1, text + i + 2, 4);
        std::memcpy(&d2, text + i + 11, 4);
        std::memcpy(&d3, text + i + 21, 4);
        std::memcpy(&d4, text + i + 30, 4);
        if (d1 >= 0x1000 || d2 != d1 + 1 || d3 <= d2 || d3 >= 0x1000 || d4 <= d3 || d4 >= 0x1000) {
            continue;
        }

        const int32_t j1 = static_cast<int8_t>(text[i + 8]);
        const int32_t j2 = static_cast<int8_t>(text[i + 17]);
        const int32_t j3 = static_cast<int8_t>(text[i + 27]);
        const int32_t j4 = static_cast<int8_t>(text[i + 36]);
        const int32_t t1 = 9 + j1;
        const int32_t t2 = 18 + j2;
        const int32_t t3 = 28 + j3;
        const int32_t t4 = 37 + j4;
        if (!(t1 == t2 && t2 == t3 && t3 == t4)) {
            continue;
        }

        const uint32_t matchRva = static_cast<uint32_t>(img.text.va + i);
        uint32_t fnBegin = 0, fnEnd = 0;
        bool chained = false;
        if (!img.FindPdataFunction(matchRva, &fnBegin, &fnEnd, &chained) || chained) {
            continue;
        }
        if (matchRva - fnBegin > 64) {
            continue;
        }
        if (!IsAlignedInsnInFunction(img, fnBegin, fnEnd, matchRva)) {
            continue;
        }

        bool duplicate = false;
        for (const auto& h : hits) {
            if (h.fnBegin == fnBegin) { duplicate = true; break; }
        }
        if (!duplicate) {
            hits.push_back({ fnBegin, d2 });
        }
    }

    if (hits.size() != 1) {
        errOut = "APdcSolver::NeedsUpdate: " + std::to_string(hits.size()) + " candidates";
        return false;
    }

    *outRva      = hits[0].fnBegin;
    *outOffDirty = hits[0].offDirty;

    // Proximity sanity check against "CalcLatencyCompensation" string xref
    bool proxOk = false;
    uint32_t clcRva = 0;
    if (FindUniqueNullTermString(img, "CalcLatencyCompensation", &clcRva)) {
        auto xrefs = FindAllLeaXrefs(img, clcRva);
        for (uint32_t xr : xrefs) {
            const int64_t dist = static_cast<int64_t>(xr) - static_cast<int64_t>(hits[0].fnBegin);
            if (dist >= -0x10000 && dist <= 0x10000) {
                proxOk = true;
                break;
            }
        }
    }
    *outProximityOk = proxOk;
    return true;
}

} // namespace

bool PeImageView::FromLoadedModule(HMODULE hMod, PeImageView& out) {
    if (!hMod) return false;
    const auto* base = reinterpret_cast<const uint8_t*>(hMod);
    if (reinterpret_cast<uintptr_t>(base) < 0x10000ULL) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    return ParsePeHeaders(base, nt->OptionalHeader.SizeOfImage, false, out);
}

bool PeImageView::FromFileBuffer(const uint8_t* buf, size_t size, PeImageView& out) {
    return ParsePeHeaders(buf, size, true, out);
}

const uint8_t* PeImageView::RvaToPtr(uint32_t rva, size_t minBytes) const {
    if (!base || minBytes == 0) return nullptr;
    if (!isFile) {
        if (rva > size || size - rva < minBytes) return nullptr;
        return base + rva;
    }
    for (const auto& s : sections) {
        const uint32_t span = std::max(s.vsize, s.rawSize);
        if (rva >= s.va && rva < s.va + span) {
            const uint32_t delta = rva - s.va;
            if (delta >= s.rawSize || s.rawSize - delta < minBytes) {
                return nullptr;
            }
            const size_t fileOff = static_cast<size_t>(s.rawPtr) + delta;
            if (fileOff > size || size - fileOff < minBytes) {
                return nullptr;
            }
            return base + fileOff;
        }
    }
    return nullptr;
}

const uint8_t* PeImageView::SectionData(const PeSectionSlice& s, size_t* outSize) const {
    if (outSize) *outSize = 0;
    if (!base) return nullptr;
    const size_t sz = isFile ? s.rawSize : s.vsize;
    if (sz == 0) return nullptr;
    const uint8_t* ptr = RvaToPtr(s.va, sz);
    if (!ptr) return nullptr;
    if (outSize) *outSize = sz;
    return ptr;
}

bool PeImageView::FindPdataFunction(uint32_t rva, uint32_t* outBegin, uint32_t* outEnd, bool* outChained) const {
    if (outBegin) *outBegin = 0;
    if (outEnd)   *outEnd   = 0;
    if (outChained) *outChained = false;

    size_t pdataSize = 0;
    const uint8_t* pdataPtr = RvaToPtr(pdata.va, pdata.vsize);
    if (!pdataPtr || pdata.vsize < 12) return false;
    pdataSize = pdata.vsize;

    const size_t count = pdataSize / 12;
    size_t lo = 0;
    size_t hi = count;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        uint32_t entry[3] = {};
        std::memcpy(entry, pdataPtr + mid * 12, sizeof(entry));
        if (rva < entry[0]) {
            hi = mid;
        } else if (rva >= entry[1]) {
            lo = mid + 1;
        } else {
            if (outBegin) *outBegin = entry[0];
            if (outEnd)   *outEnd   = entry[1];
            if (outChained) {
                bool chained = false;
                const uint8_t* unwind = RvaToPtr(entry[2], 1);
                if (unwind) {
                    // Bits 3..7 of byte 0 are flags; UNW_FLAG_CHAININFO == 0x4 -> shifted by 3 == 0x20.
                    chained = (unwind[0] & 0x20) != 0;
                }
                *outChained = chained;
            }
            return true;
        }
    }
    return false;
}

bool ResolveAbletonTargets(const PeImageView& img, ResolvedTargets& out, std::string& diagOut) {
    out = {};
    diagOut.clear();

    std::string err;
    if (!ResolveConnectAndDisconnect(img,
                                     &out.rvaConnectModel, &out.rvaDisconnectModel,
                                     &out.offsets.offUnitDevice, &out.offsets.offOnParam,
                                     &out.powerSwitchCrossChecked, err)) {
        diagOut = "Resolver failed (Stage 1: DeviceUnit/PowerSwitch): " + err;
        return false;
    }

    if (!ResolveModuleParentOffset(img, &out.offsets.offModuleParent, err)) {
        diagOut = "Resolver failed (Stage 2: AModule parent): " + err;
        return false;
    }

    if (!ResolveResetLatency(img,
                             &out.rvaResetLatency,
                             &out.offsets.offModuleLatNode,
                             &out.offsets.offLatNodeOwnLatency,
                             &out.offsets.offLatNodeEffLatency,
                             err)) {
        diagOut = "Resolver failed (Stage 3: ResetLatencyForSolver): " + err;
        return false;
    }

    if (!ResolveIsActiveOffsets(img, &out.offsets.offIsActiveProp, &out.offsets.offPropBoolValue, err)) {
        diagOut = "Resolver failed (Stage 4: LOM is_active): " + err;
        return false;
    }

    if (!ResolveAutomationStateOffsets(img, &out.offsets.offParamTimeable, &out.offsets.offTimeableAutoState, err)) {
        diagOut = "Resolver failed (Stage 5: LOM automation_state): " + err;
        return false;
    }

    if (!ResolveNeedsUpdate(img, &out.rvaNeedsUpdate, &out.offsets.offSolverNeedsLatencyCalc, &out.calcLatencyProximityOk, err)) {
        diagOut = "Resolver failed (Stage 6: APdcSolver::NeedsUpdate): " + err;
        return false;
    }

    // Validate all 4 target RVAs are non-zero and pairwise distinct.
    const uint32_t rvas[4] = { out.rvaConnectModel, out.rvaDisconnectModel, out.rvaNeedsUpdate, out.rvaResetLatency };
    for (int i = 0; i < 4; ++i) {
        if (rvas[i] == 0) {
            diagOut = "Resolver failed: zero target RVA";
            return false;
        }
        for (int j = i + 1; j < 4; ++j) {
            if (rvas[i] == rvas[j]) {
                diagOut = "Resolver failed: overlapping target RVAs";
                return false;
            }
        }
    }

    // Validate all 11 offsets are non-zero.
    const ResolvedOffsets& o = out.offsets;
    if (!o.offUnitDevice || !o.offModuleParent || !o.offModuleLatNode ||
        !o.offLatNodeOwnLatency || !o.offLatNodeEffLatency || !o.offSolverNeedsLatencyCalc ||
        !o.offIsActiveProp || !o.offPropBoolValue || !o.offOnParam ||
        !o.offParamTimeable || !o.offTimeableAutoState) {
        diagOut = "Resolver failed: zero struct offset";
        return false;
    }

    // Validate safe dynamic prologue lengths on all 4 target functions.
    const char* names[4] = { "ConnectModel", "DisconnectModel", "NeedsUpdate", "ResetLatency" };
    size_t* prologues[4] = {
        &out.prologueConnectModel,
        &out.prologueDisconnectModel,
        &out.prologueNeedsUpdate,
        &out.prologueResetLatency
    };
    for (int i = 0; i < 4; ++i) {
        const uint8_t* code = img.RvaToPtr(rvas[i], 64);
        if (!code) {
            diagOut = std::string("Resolver failed: unreadable prologue for ") + names[i];
            return false;
        }
        *prologues[i] = ComputeSafePrologueLen(code, 64, 14, nullptr);
        if (*prologues[i] < 14) {
            diagOut = std::string("Resolver failed: unsafe prologue for ") + names[i];
            return false;
        }
    }

    char buf[512];
    std::snprintf(buf, sizeof(buf),
                  "Dynamic resolve OK: Connect=0x%X(p=%zu) Disconnect=0x%X(p=%zu) NeedsUpdate=0x%X(p=%zu) ResetLatency=0x%X(p=%zu) | "
                  "unitDev=0x%zX parent=0x%zX latNode=0x%zX own=0x%zX eff=0x%zX dirty=0x%zX active=0x%zX/0x%zX on=0x%zX auto=0x%zX/0x%zX | "
                  "psCrossCheck=%d calcLatProx=%d",
                  out.rvaConnectModel, out.prologueConnectModel,
                  out.rvaDisconnectModel, out.prologueDisconnectModel,
                  out.rvaNeedsUpdate, out.prologueNeedsUpdate,
                  out.rvaResetLatency, out.prologueResetLatency,
                  o.offUnitDevice, o.offModuleParent, o.offModuleLatNode,
                  o.offLatNodeOwnLatency, o.offLatNodeEffLatency, o.offSolverNeedsLatencyCalc,
                  o.offIsActiveProp, o.offPropBoolValue, o.offOnParam,
                  o.offParamTimeable, o.offTimeableAutoState,
                  out.powerSwitchCrossChecked ? 1 : 0,
                  out.calcLatencyProximityOk ? 1 : 0);
    diagOut = buf;
    return true;
}

} // namespace azlb
