#!/usr/bin/env python3
"""Run the production IOKit property writer against a host power source."""

import os
from pathlib import Path
import subprocess
import tempfile


KERNEL = Path(__file__).resolve().parents[2]
DRIVER = KERNEL / "common/drivers/iokit/BoardBattery.cpp"

STUB = r"""
#include <cassert>
#include <cstdint>
#include <map>
#include <string>

struct OSObject {
    virtual ~OSObject() = default;
    void release() const { delete this; }
};
struct OSSymbol : OSObject {
    std::string name;
    explicit OSSymbol(const char *key) : name(key) {}
    static OSSymbol *withCString(const char *key) { return new OSSymbol(key); }
};
struct OSNumber : OSObject {
    uint32_t value;
    explicit OSNumber(unsigned long long number) : value(static_cast<uint32_t>(number)) {}
    static OSNumber *withNumber(unsigned long long number, unsigned bits) {
        assert(bits == 32);
        return new OSNumber(number);
    }
};
struct OSDictionary : OSObject {
    std::map<std::string, long long> numbers;
    static OSDictionary *withCapacity(unsigned) { return new OSDictionary; }
    void setObject(const char *key, OSObject *object);
};
static OSObject true_value, false_value;
static OSObject *kOSBooleanTrue = &true_value, *kOSBooleanFalse = &false_value;

void OSDictionary::setObject(const char *key, OSObject *object)
{
    auto *number = dynamic_cast<OSNumber *>(object);
    assert(number || object == kOSBooleanTrue || object == kOSBooleanFalse);
    numbers[key] = number ? number->value : object == kOSBooleanTrue;
}

#define OSSafeReleaseNULL(object) do { if (object) { (object)->release(); (object) = nullptr; } } while (0)
#define kIOPMPSAdapterDetailsWattsKey "Watts"
#define kIOPMPSAdapterDetailsAmperageKey "Amperage"
#define kIOPMPSAdapterDetailsVoltage "Voltage"
#define kIOPMPSAdapterDetailsFamilyKey "Family"
#define kIOPMPSAdapterDetailsKey "AdapterDetails"

class IOPMPowerSource {
public:
    OSDictionary properties;
    OSDictionary adapter;
    OSDictionary published_properties;
    OSDictionary published_adapter;
    unsigned updates = 0;

    void setPSProperty(const OSSymbol *key, OSObject *value) {
        if (auto *dictionary = dynamic_cast<OSDictionary *>(value)) adapter = *dictionary;
        else properties.setObject(key->name.c_str(), value);
    }
    void setBatteryInstalled(bool value) { properties.numbers["BatteryInstalled"] = value; }
    void setExternalConnected(bool value) { properties.numbers["ExternalConnected"] = value; }
    void setExternalChargeCapable(bool value) { properties.numbers["ExternalChargeCapable"] = value; }
    void setIsCharging(bool value) { properties.numbers["IsCharging"] = value; }
    void setCurrentCapacity(unsigned value) { properties.numbers["CurrentCapacity"] = value; }
    void setMaxCapacity(unsigned) {}
    void setVoltage(unsigned) {}
    void setAmperage(int) {}
    void setCycleCount(unsigned) {}
    void setTimeRemaining(int value) { properties.numbers["TimeRemaining"] = value; }
    void updateStatus() {
        published_properties = properties;
        published_adapter = adapter;
        updates++;
    }
};

#define OSDeclareDefaultStructors(class_name)
"""

SCENARIOS = r"""
int main()
{
    HakiosBattery service;
    const struct {
        int external, status, capacity, charging, full, known;
    } states[] = {
        { -1, 0, 64, 0, 0, 0 },
        {  1, 0, 64, 0, 0, 0 },
        {  1, 1, 100, 1, 0, 1 },
        {  1, 3, 100, 0, 0, 1 },
        {  1, 4, 100, 0, 1, 1 },
        {  1, 2, 99, 0, 0, 1 },
        {  0, 2, 99, 0, 0, 1 },
        {  1, 0, 99, 0, 0, 0 },
        {  1, 4, 100, 0, 1, 1 },
        { -1, 0, 100, 0, 0, 0 },
    };
    hakios_battery_state state{};
    state.size = sizeof(state);
    state.present = 1;
    state.cell_voltage_uv[0] = 4300000;
    state.cell_voltage_uv[1] = 4301000;
    state.usb_type = 1;
    state.usb_voltage_uv = 5000000;
    state.usb_current_ua = 500000;
    unsigned count = 0;
    for (const auto &expected : states) {
        state.external = expected.external;
        state.status = expected.status;
        state.percent_hundredths = 100 * expected.capacity;
        state.minutes_to_empty = -1;
        state.minutes_to_full = expected.charging ? 1 : -1;
        service.report(&state);
        const auto &ps = service.published_properties.numbers;
        assert(ps.at("ExternalConnected") == (expected.external > 0));
        assert(ps.at("ExternalChargeCapable") == ps.at("ExternalConnected"));
        assert(ps.at("AppleRawExternalConnected") == ps.at("ExternalConnected"));
        assert(ps.at("IsCharging") == expected.charging);
        assert(ps.at("FullyCharged") == expected.full);
        assert(ps.at("Ace6USBStateKnown") == (expected.external >= 0));
        assert(ps.at("Ace6ChargingStateKnown") == expected.known);
        assert(ps.at("Ace6ChargingState") == expected.status);
        assert(ps.at("CurrentCapacity") == expected.capacity);
        assert(ps.at("TimeRemaining") == state.minutes_to_full);
        assert(service.published_adapter.numbers.at("Family") == (expected.external > 0 ? 0xe0004000 : 0));
        assert(service.updates == ++count);
    }
    state.external = 1;
    state.status = 4;
    service.report(&state);
    state.cell_voltage_uv[0] = state.cell_voltage_uv[1] = 0;
    state.status = 1;
    service.report(&state);
    const auto &ps = service.published_properties.numbers;
    assert(ps.at("Ace6ChargingStateKnown") == 0 && ps.at("Ace6ChargingState") == 0);
    assert(ps.at("Ace6USBStateKnown") == 0);
    assert(ps.at("CurrentCapacity") == 100 && ps.at("FullyCharged") == 0);
    assert(ps.at("IsCharging") == 1);
}
"""


def main():
    source = DRIVER.read_text()
    start = source.index("struct hakios_battery_state {")
    end = source.index("/* With every reading of the battery")
    implementation = source[start:end]
    implementation = "\n".join(
        line for line in implementation.splitlines()
        if not line.startswith(("OSDefineMetaClassAndStructors", "static HakiosBattery * battery;"))
    )
    with tempfile.TemporaryDirectory(prefix="ace6-battery-publication-") as folder:
        fixture = Path(folder) / "battery-publication.cpp"
        binary = fixture.with_suffix("")
        fixture.write_text(STUB + implementation + SCENARIOS)
        subprocess.run(
            [os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
             "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-pie", "-no-pie",
             str(fixture), "-o", str(binary)],
            check=True,
        )
        subprocess.run([str(binary)], check=True)
    print("Battery IOKit publication passed")


if __name__ == "__main__":
    main()
