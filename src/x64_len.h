#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace azlb {

struct X64Insn {
    uint8_t len           = 0;
    bool    valid         = false;
    uint8_t rex           = 0;
    bool    has66         = false;
    bool    has67         = false;
    bool    isVex         = false;
    bool    isTwoByte     = false;
    bool    isThreeByte38 = false;
    bool    isThreeByte3A = false;
    uint8_t opcode        = 0;
    bool    hasModRM      = false;
    uint8_t mod           = 0;
    uint8_t reg           = 0;   // includes REX.R (0..15)
    uint8_t rm            = 0;   // includes REX.B (0..15)
    uint8_t rawRm         = 0;   // modrm & 7
    bool    hasSib        = false;
    uint8_t sib           = 0;
    bool    hasDisp       = false;
    uint8_t dispOffset    = 0;
    uint8_t dispSize      = 0;
    int32_t disp          = 0;
    bool    hasImm        = false;
    uint8_t immSize       = 0;
    int64_t imm           = 0;
    bool    isRipRelative = false;
    bool    isRelBranch   = false;

    bool RexW() const { return (rex & 0x08) != 0; }
    bool RexR() const { return (rex & 0x04) != 0; }
    bool RexX() const { return (rex & 0x02) != 0; }
    bool RexB() const { return (rex & 0x01) != 0; }
};

namespace detail {

inline bool IsLegacyPrefix(uint8_t b) {
    switch (b) {
        case 0xF0: case 0xF2: case 0xF3:
        case 0x2E: case 0x36: case 0x3E: case 0x26:
        case 0x64: case 0x65: case 0x66: case 0x67:
            return true;
        default:
            return false;
    }
}

// Returns true if a 1-byte opcode takes a ModRM byte.
inline bool OneByteHasModRM(uint8_t op) {
    if (op <= 0x3F) {
        const uint8_t lo = op & 0x07;
        return lo <= 0x03;
    }
    if (op >= 0x40 && op <= 0x5F) return false;
    if (op >= 0x60 && op <= 0x6F) {
        return op == 0x62 || op == 0x63 || op == 0x69 || op == 0x6B;
    }
    if (op >= 0x70 && op <= 0x7F) return false;
    if (op >= 0x80 && op <= 0x8F) return op != 0x8D ? true : true; // all 80..8F have ModRM
    if (op >= 0x90 && op <= 0xBF) return false;
    switch (op) {
        case 0xC0: case 0xC1: case 0xC4: case 0xC5: case 0xC6: case 0xC7:
        case 0xD0: case 0xD1: case 0xD2: case 0xD3:
        case 0xD8: case 0xD9: case 0xDA: case 0xDB:
        case 0xDC: case 0xDD: case 0xDE: case 0xDF:
        case 0xF6: case 0xF7: case 0xFE: case 0xFF:
            return true;
        default:
            return false;
    }
}

// Returns true if a 0F XX 2-byte opcode takes a ModRM byte.
inline bool TwoByteHasModRM(uint8_t op) {
    if (op <= 0x03) return true;
    if (op >= 0x10 && op <= 0x1F) return true;
    if (op >= 0x20 && op <= 0x2F) return true;
    if (op >= 0x40 && op <= 0x7F) return true;
    if (op >= 0x80 && op <= 0x8F) return false; // Jcc rel32
    if (op >= 0x90 && op <= 0x9F) return true;  // SETcc
    if (op == 0xA3 || op == 0xA4 || op == 0xA5 || op == 0xAB || op == 0xAC || op == 0xAD || op == 0xAE || op == 0xAF) return true;
    if (op >= 0xB0 && op <= 0xBF) return true;
    if (op == 0xC0 || op == 0xC1 || op == 0xC2 || op == 0xC3 || op == 0xC4 || op == 0xC5 || op == 0xC6 || op == 0xC7) return true;
    if (op >= 0xD0 && op <= 0xFF && op != 0xFF) return true;
    return false;
}

inline uint8_t OperandImm32Or16(const X64Insn& ins) {
    if (ins.RexW()) return 4;
    if (ins.has66)  return 2;
    return 4;
}

inline bool VexOpHasImm8(uint8_t map, uint8_t op) {
    if (map == 3) return true; // 0F 3A map
    if (map == 1) {            // 0F map
        switch (op) {
            case 0x70: case 0x71: case 0x72: case 0x73:
            case 0xA4: case 0xAC: case 0xBA:
            case 0xC2: case 0xC4: case 0xC5: case 0xC6:
                return true;
            default:
                return false;
        }
    }
    return false;
}

} // namespace detail

inline bool DecodeX64Insn(const uint8_t* code, size_t maxLen, X64Insn& out) {
    out = {};
    if (!code || maxLen == 0) return false;
    const size_t limit = maxLen < 15 ? maxLen : 15;
    size_t pos = 0;

    // 1. Legacy prefixes (up to 4)
    size_t prefixCount = 0;
    while (pos < limit && prefixCount < 4 && detail::IsLegacyPrefix(code[pos])) {
        if (code[pos] == 0x66) out.has66 = true;
        if (code[pos] == 0x67) out.has67 = true;
        ++pos;
        ++prefixCount;
    }
    if (pos >= limit) return false;

    uint8_t vexMap = 0;

    // 2. VEX 2-byte (C5) or 3-byte (C4) prefix (in 64-bit mode these are always VEX)
    if (code[pos] == 0xC5 && pos + 2 < limit) {
        const uint8_t b1 = code[pos + 1];
        out.isVex = true;
        vexMap = 1;
        out.isTwoByte = true;
        if ((b1 & 0x80) == 0) out.rex |= 0x04; // inverted R
        out.has66 = (b1 & 0x03) == 1;
        pos += 2;
    } else if (code[pos] == 0xC4 && pos + 3 < limit) {
        const uint8_t b1 = code[pos + 1];
        const uint8_t b2 = code[pos + 2];
        vexMap = b1 & 0x1F;
        if (vexMap == 0 || vexMap > 3) return false;
        out.isVex = true;
        if ((b1 & 0x80) == 0) out.rex |= 0x04; // inverted R
        if ((b1 & 0x40) == 0) out.rex |= 0x02; // inverted X
        if ((b1 & 0x20) == 0) out.rex |= 0x01; // inverted B
        if ((b2 & 0x80) != 0) out.rex |= 0x08; // W
        out.has66 = (b2 & 0x03) == 1;
        if (vexMap == 1)      out.isTwoByte = true;
        else if (vexMap == 2) out.isThreeByte38 = true;
        else if (vexMap == 3) out.isThreeByte3A = true;
        pos += 3;
    } else {
        // 3. Optional REX prefix
        if (code[pos] >= 0x40 && code[pos] <= 0x4F) {
            out.rex = code[pos];
            ++pos;
            if (pos >= limit) return false;
        }
    }

    // 4. Opcode
    uint8_t op = code[pos++];
    out.opcode = op;
    uint8_t immSize = 0;

    if (out.isVex) {
        out.hasModRM = true;
        if (vexMap == 1 && (op == 0x77 || op == 0xAE || op == 0x90 || op == 0x91 || op == 0x92 || op == 0x93 || op == 0x98 || op == 0x99)) {
            if (op == 0x77) out.hasModRM = false; // vzeroupper / vzeroall
        }
        if (detail::VexOpHasImm8(vexMap, op)) {
            immSize = 1;
        }
    } else if (op == 0x0F) {
        if (pos >= limit) return false;
        out.isTwoByte = true;
        op = code[pos++];
        out.opcode = op;

        if (op == 0x38) {
            if (pos >= limit) return false;
            out.isThreeByte38 = true;
            out.opcode = code[pos++];
            out.hasModRM = true;
        } else if (op == 0x3A) {
            if (pos >= limit) return false;
            out.isThreeByte3A = true;
            out.opcode = code[pos++];
            out.hasModRM = true;
            immSize = 1;
        } else if (op >= 0x80 && op <= 0x8F) {
            out.isRelBranch = true;
            immSize = 4;
        } else {
            out.hasModRM = detail::TwoByteHasModRM(op);
            switch (op) {
                case 0x70: case 0x71: case 0x72: case 0x73:
                case 0xA4: case 0xAC: case 0xBA:
                case 0xC2: case 0xC4: case 0xC5: case 0xC6:
                    immSize = 1;
                    break;
                default:
                    break;
            }
        }
    } else {
        out.hasModRM = detail::OneByteHasModRM(op);
        if ((op >= 0x70 && op <= 0x7F) || (op >= 0xE0 && op <= 0xE3) || op == 0xEB) {
            out.isRelBranch = true;
            immSize = 1;
        } else if (op == 0xE8 || op == 0xE9) {
            out.isRelBranch = true;
            immSize = 4;
        } else if (op >= 0xB8 && op <= 0xBF) {
            if (out.RexW())     immSize = 8;
            else if (out.has66) immSize = 2;
            else                immSize = 4;
        } else if (op >= 0xA0 && op <= 0xA3) {
            immSize = out.has67 ? 4 : 8;
        } else if (op >= 0xB0 && op <= 0xB7) {
            immSize = 1;
        } else if (op == 0xC2 || op == 0xCA) {
            immSize = 2;
        } else if (op == 0xC8) {
            immSize = 3; // ENTER imm16, imm8
        } else if (op == 0x68 || op == 0x69 || op == 0x81 || op == 0xC7 || op == 0xA9) {
            immSize = detail::OperandImm32Or16(out);
        } else if (op == 0x6A || op == 0x6B || op == 0x80 || op == 0x82 || op == 0x83 ||
                   op == 0xC0 || op == 0xC1 || op == 0xC6 || op == 0xA8 || op == 0xCD ||
                   (op >= 0xE4 && op <= 0xE7)) {
            immSize = 1;
        } else if (op <= 0x3F) {
            const uint8_t lo = op & 0x07;
            if (lo == 0x04)      immSize = 1;
            else if (lo == 0x05) immSize = detail::OperandImm32Or16(out);
        }
    }

    // 5. ModRM / SIB / Displacement
    if (out.hasModRM) {
        if (pos >= limit) return false;
        const uint8_t modrm = code[pos++];
        out.mod   = (modrm >> 6) & 0x03;
        out.reg   = ((modrm >> 3) & 0x07) | (out.RexR() ? 8 : 0);
        out.rawRm = modrm & 0x07;
        out.rm    = out.rawRm | (out.RexB() ? 8 : 0);

        // Special immediates for unary group 3 (F6 / F7)
        if (!out.isVex && !out.isTwoByte) {
            const uint8_t rawReg = (modrm >> 3) & 0x07;
            if (out.opcode == 0xF6 && rawReg <= 1) {
                immSize = 1;
            } else if (out.opcode == 0xF7 && rawReg <= 1) {
                immSize = detail::OperandImm32Or16(out);
            }
        }

        if (out.mod != 3) {
            if (out.rawRm == 4) {
                if (pos >= limit) return false;
                out.hasSib = true;
                out.sib = code[pos++];
                if (out.mod == 0 && (out.sib & 0x07) == 5) {
                    out.dispSize = 4;
                }
            } else if (out.mod == 0 && out.rawRm == 5) {
                out.isRipRelative = true;
                out.dispSize = 4;
            }
            if (out.mod == 1)      out.dispSize = 1;
            else if (out.mod == 2) out.dispSize = 4;
        }

        if (out.dispSize > 0) {
            if (pos + out.dispSize > limit) return false;
            out.hasDisp = true;
            out.dispOffset = static_cast<uint8_t>(pos);
            if (out.dispSize == 1) {
                out.disp = static_cast<int8_t>(code[pos]);
            } else {
                std::memcpy(&out.disp, code + pos, 4);
            }
            pos += out.dispSize;
        }
    }

    // 6. Immediate
    if (immSize > 0) {
        if (pos + immSize > limit) return false;
        out.hasImm = true;
        out.immSize = immSize;
        if (immSize == 1) {
            out.imm = static_cast<int8_t>(code[pos]);
        } else if (immSize == 2) {
            int16_t v = 0;
            std::memcpy(&v, code + pos, 2);
            out.imm = v;
        } else if (immSize == 4) {
            int32_t v = 0;
            std::memcpy(&v, code + pos, 4);
            out.imm = v;
        } else if (immSize == 8) {
            std::memcpy(&out.imm, code + pos, 8);
        }
        pos += immSize;
    }

    if (pos == 0 || pos > 15) return false;
    out.len = static_cast<uint8_t>(pos);
    out.valid = true;
    return true;
}

inline size_t ComputeSafePrologueLen(const uint8_t* code, size_t maxBytes, size_t minBytes = 14, bool* outHasRipRel = nullptr) {
    if (outHasRipRel) *outHasRipRel = false;
    if (!code || maxBytes < minBytes) return 0;

    size_t offset = 0;
    bool hasRipRel = false;
    while (offset < minBytes) {
        X64Insn ins;
        if (!DecodeX64Insn(code + offset, maxBytes - offset, ins)) {
            return 0;
        }
        if (ins.isRelBranch) {
            return 0;
        }
        if (ins.isRipRelative) {
            hasRipRel = true;
        }
        offset += ins.len;
        if (offset > 48) {
            return 0;
        }
    }

    if (outHasRipRel) *outHasRipRel = hasRipRel;
    return offset;
}

} // namespace azlb
