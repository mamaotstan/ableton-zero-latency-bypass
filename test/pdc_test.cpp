// Exercise the real decision code without loading Live or installing hooks.
// This separate test executable includes the implementation for its private helpers.
#include "../src/pdc_mod.cpp"
#include <cassert>

namespace {
struct alignas(8) Object {
    unsigned char data[0x300]{};
    template<typename T> void put(size_t offset, T value) {
        assert(offset + sizeof(T) <= sizeof(data));
        std::memcpy(data + offset, &value, sizeof(T));
    }
};

struct LayoutCase {
    const char* name;
    azlb::ResolvedOffsets offsets;
};

void CheckLayout(const LayoutCase& tc) {
    using namespace azlb;
    g_offsets = tc.offsets;
    g_devices.clear();

    Object module, unit, rack, node, device, active, on, timeable;
    module.put(g_offsets.offModuleParent, &unit);
    module.put(g_offsets.offModuleLatNode, &node);
    node.put(g_offsets.offLatNodeOwnLatency, 64);
    device.put(g_offsets.offIsActiveProp, &active);
    device.put(g_offsets.offOnParam, &on);
    on.put(g_offsets.offParamTimeable, &timeable);
    DetourConnectModel(&unit, &device);

    auto check = [&](BypassMode mode, bool enabled, int automation, int expected) {
        g_mode.store(static_cast<int>(mode));
        active.put(g_offsets.offPropBoolValue, static_cast<uint8_t>(enabled));
        timeable.put(g_offsets.offTimeableAutoState, automation);
        node.put(g_offsets.offLatNodeEffLatency, 64); // simulate host reset
        DetourResetLatency(&module);
        int32_t own = -1, effective = -1;
        assert(SafeReadI32(&node, g_offsets.offLatNodeOwnLatency, &own) && own == 64);
        assert(SafeReadI32(&node, g_offsets.offLatNodeEffLatency, &effective) && effective == expected);
    };

    check(BypassMode::StudioSmartFL, true, 0, 64);
    check(BypassMode::StudioSmartFL, false, 0, 0);
    check(BypassMode::StudioSmartFL, false, -99, 0);
    check(BypassMode::StudioSmartFL, false, 1, 64);
    check(BypassMode::StudioForceAll, false, 1, 0);
    check(BypassMode::StudioForceAll, true, 1, 64);
    check(BypassMode::LiveDefault, false, 0, 64);

    // Nested rack: automated disabled parent rack protects child in Smart FL
    Object parent, parentActive, parentOn, parentTimeable;
    unit.put(g_offsets.offModuleParent, &rack);
    parent.put(g_offsets.offIsActiveProp, &parentActive);
    parent.put(g_offsets.offOnParam, &parentOn);
    parentOn.put(g_offsets.offParamTimeable, &parentTimeable);
    parentTimeable.put(g_offsets.offTimeableAutoState, 1);
    DetourConnectModel(&rack, &parent);
    check(BypassMode::StudioSmartFL, false, 0, 64);
    check(BypassMode::StudioForceAll, false, 0, 0);
    DetourDisconnectModel(&rack, &parent);
    check(BypassMode::StudioSmartFL, false, 0, 0);

    // Fail-safe: broken automation pointer in Smart FL must NOT zero; Force All still zeroes
    device.put(g_offsets.offOnParam, static_cast<void*>(nullptr));
    check(BypassMode::StudioSmartFL, false, 0, 64);
    check(BypassMode::StudioForceAll, false, 0, 0);
    device.put(g_offsets.offOnParam, &on);

    // Fail-safe: broken timeable pointer in Smart FL must NOT zero
    on.put(g_offsets.offParamTimeable, static_cast<void*>(nullptr));
    check(BypassMode::StudioSmartFL, false, 0, 64);
    check(BypassMode::StudioForceAll, false, 0, 0);
    on.put(g_offsets.offParamTimeable, &timeable);

    // Fail-safe: broken activeProp pointer must NOT zero in either studio mode
    device.put(g_offsets.offIsActiveProp, static_cast<void*>(nullptr));
    check(BypassMode::StudioSmartFL, false, 0, 64);
    check(BypassMode::StudioForceAll, false, 0, 64);
    device.put(g_offsets.offIsActiveProp, &active);

    // Fail-safe: cyclic parent chain must NOT zero in Smart FL
    Object other;
    unit.put(g_offsets.offModuleParent, &other);
    other.put(g_offsets.offModuleParent, &unit);
    check(BypassMode::StudioSmartFL, false, 0, 64);
    check(BypassMode::StudioForceAll, false, 0, 0);

    // Clean root termination (nullptr parent) must zero normally in Smart FL
    unit.put(g_offsets.offModuleParent, static_cast<void*>(nullptr));
    check(BypassMode::StudioSmartFL, false, 0, 0);

    DetourDisconnectModel(&unit, &device);
    check(BypassMode::StudioSmartFL, false, 0, 64);
    assert(g_devices.empty());
    std::printf("PASS: %s (synthetic PDC + fail-safe)\n", tc.name);
}
} // namespace

int main() {
    const LayoutCase cases[] = {
        { "Live 12 layout", { 0xA8, 0x40, 0x100, 0x5C, 0x60, 0x143, 0x158, 0x68, 0x128, 0x1E8, 0xF8 } },
        { "Live 13 layout", { 0xA8, 0x40, 0x100, 0x5C, 0x60, 0x143, 0x138, 0x68, 0x108, 0x1F0, 0xFC } },
    };
    for (const auto& tc : cases) {
        CheckLayout(tc);
    }
    return 0;
}
