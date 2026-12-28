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

void CheckProfile(const azlb::VersionProfile& profile) {
    using namespace azlb;
    g_offsets = profile.offsets;
    Object module, unit, rack, node, device, active, on, timeable;
    module.put(kOffModuleParent, &unit);
    module.put(kOffModuleLatNode, &node);
    node.put(kOffLatNodeOwnLatency, 64);
    device.put(g_offsets.offIsActiveProp, &active);
    device.put(g_offsets.offOnParam, &on);
    on.put(g_offsets.offParamTimeable, &timeable);
    DetourConnectModel(&unit, &device);

    auto check = [&](BypassMode mode, bool enabled, int automation, int expected) {
        g_mode.store(static_cast<int>(mode));
        active.put(kOffPropBoolValue, static_cast<uint8_t>(enabled));
        timeable.put(g_offsets.offTimeableAutoState, automation);
        node.put(kOffLatNodeEffLatency, 64); // simulate the host's normal reset
        DetourResetLatency(&module);
        int32_t own = -1, effective = -1;
        assert(SafeReadI32(&node, kOffLatNodeOwnLatency, &own) && own == 64);
        assert(SafeReadI32(&node, kOffLatNodeEffLatency, &effective) && effective == expected);
    };
    check(BypassMode::StudioSmartFL, true, 0, 64);
    check(BypassMode::StudioSmartFL, false, 0, 0);
    check(BypassMode::StudioSmartFL, false, -99, 0);
    check(BypassMode::StudioSmartFL, false, 1, 64);
    check(BypassMode::StudioForceAll, false, 1, 0);
    check(BypassMode::StudioForceAll, true, 1, 64);
    check(BypassMode::LiveDefault, false, 0, 64);

    Object parent, parentActive, parentOn, parentTimeable;
    unit.put(kOffModuleParent, &rack);
    parent.put(g_offsets.offIsActiveProp, &parentActive);
    parent.put(g_offsets.offOnParam, &parentOn);
    parentOn.put(g_offsets.offParamTimeable, &parentTimeable);
    parentTimeable.put(g_offsets.offTimeableAutoState, 1);
    DetourConnectModel(&rack, &parent);
    check(BypassMode::StudioSmartFL, false, 0, 64); // automated disabled rack
    check(BypassMode::StudioForceAll, false, 0, 0);
    DetourDisconnectModel(&rack, &parent);
    check(BypassMode::StudioSmartFL, false, 0, 0);
    DetourDisconnectModel(&unit, &device);
    check(BypassMode::StudioSmartFL, false, 0, 64);
    assert(g_devices.empty());
    std::printf("PASS: %s (synthetic PDC)\n", profile.name);
}
} // namespace

int main() {
    for (const auto& profile : azlb::kProfiles) CheckProfile(profile);
}
