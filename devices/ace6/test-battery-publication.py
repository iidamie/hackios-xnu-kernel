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
#include <vector>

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
struct OSArray : OSObject {
    std::vector<uint32_t> values;
    static OSArray *withCapacity(unsigned) { return new OSArray; }
    bool setObject(OSNumber *number) {
        values.push_back(number->value);
        return true;
    }
};
struct OSDictionary : OSObject {
    std::map<std::string, long long> numbers;
    std::map<std::string, OSDictionary> dictionaries;
    std::map<std::string, std::vector<uint32_t>> arrays;
    static OSDictionary *withCapacity(unsigned) { return new OSDictionary; }
    bool setObject(const char *key, OSObject *object);
    OSObject *getObject(const OSSymbol *key);
    void removeObject(const OSSymbol *key) {
        numbers.erase(key->name);
        dictionaries.erase(key->name);
        arrays.erase(key->name);
    }
};
static OSObject true_value, false_value;
static OSObject *kOSBooleanTrue = &true_value, *kOSBooleanFalse = &false_value;

bool OSDictionary::setObject(const char *key, OSObject *object)
{
    if (auto *dict = dynamic_cast<OSDictionary *>(object)) {
        dictionaries.insert_or_assign(key, *dict);
        return true;
    }
    if (auto *array = dynamic_cast<OSArray *>(object)) {
        arrays.insert_or_assign(key, array->values);
        return true;
    }
    auto *number = dynamic_cast<OSNumber *>(object);
    assert(number || object == kOSBooleanTrue || object == kOSBooleanFalse);
    numbers[key] = number ? number->value : object == kOSBooleanTrue;
    return true;
}

OSObject *OSDictionary::getObject(const OSSymbol *key)
{
    return numbers.count(key->name) || dictionaries.count(key->name) || arrays.count(key->name) ? kOSBooleanTrue : nullptr;
}

#define OSSafeReleaseNULL(object) do { if (object) { (object)->release(); (object) = nullptr; } } while (0)
#define kIOPMPSAdapterDetailsWattsKey "Watts"
#define kIOPMPSAdapterDetailsAmperageKey "Amperage"
#define kIOPMPSAdapterDetailsVoltage "Voltage"
#define kIOPMPSAdapterDetailsFamilyKey "Family"
#define kIOPMPSAdapterDetailsKey "AdapterDetails"

class IOService : public OSObject {
public:
    static IOService *getPlatform() { static IOService platform; return &platform; }
    bool init() { return true; }
    bool attach(IOService *) { return true; }
    void detach(IOService *) {}
    void setName(const char *) {}
    bool start(IOService *) { return true; }
};

class IOPMPowerSource : public IOService {
public:
    OSDictionary staged;
    OSDictionary *properties = &staged;
    OSDictionary published_properties;
    bool settingsChangedSinceUpdate = false;
    unsigned updates = 0;
    unsigned registrations = 0;
    OSDictionary at_registration;

    void registerService() {
        at_registration = published_properties;
        registrations++;
    }

    void setPSProperty(const OSSymbol *key, OSObject *value) {
        staged.setObject(key->name.c_str(), value);
    }
    void setBatteryInstalled(bool value) { staged.numbers["BatteryInstalled"] = value; }
    void setExternalConnected(bool value) { staged.numbers["ExternalConnected"] = value; }
    void setExternalChargeCapable(bool value) { staged.numbers["ExternalChargeCapable"] = value; }
    void setIsCharging(bool value) { staged.numbers["IsCharging"] = value; }
    void setCurrentCapacity(unsigned value) { staged.numbers["CurrentCapacity"] = value; }
    void setMaxCapacity(unsigned) {}
    void setVoltage(unsigned) {}
    void setAmperage(int value) { staged.numbers["Amperage"] = value; }
    void setCycleCount(unsigned value) { staged.numbers["CycleCount"] = value; }
    void setTimeRemaining(int value) { staged.numbers["TimeRemaining"] = value; }
    void removeProperty(const OSSymbol *key) { published_properties.removeObject(key); }
    void updateStatus() {
        for (const auto &number : staged.numbers)
            published_properties.numbers.insert_or_assign(number.first, number.second);
        for (const auto &dictionary : staged.dictionaries)
            published_properties.dictionaries.insert_or_assign(dictionary.first, dictionary.second);
        updates++;
    }
};

#define OSDeclareDefaultStructors(class_name)
#define OSDefineMetaClassAndStructors(class_name, base_class)
#define OSTypeAlloc(class_name) new class_name
static void IOLog(const char *, ...) {}
"""

SCENARIOS = r"""
int main()
{
    HakiosBatteryStart();
    assert(battery);
    auto &service = *battery;
    const auto &initial = service.at_registration;
    assert(initial.numbers.empty());
    assert(initial.dictionaries.at("BatteryData").dictionaries.count("LifetimeData"));
    assert(initial.dictionaries.at("BatteryData").arrays.empty());
    assert(initial.dictionaries.at("ChargerData").numbers.empty());
    HakiosBatteryStart();
    assert(battery == &service && service.registrations == 1);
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
    state.full_uah = 3191000;
    state.design_uah = 3900000;
    state.cycles = 374;
    state.gauge_soh_percent = 94;
    state.first_use_yyyymmdd = 20240229;
    state.gauge_ui_soh_percent = 93;
    state.cell_qmax_mah[0] = 3608;
    state.cell_qmax_mah[1] = 3605;
    unsigned count = service.updates;
    for (const auto &expected : states) {
        state.external = expected.external;
        state.status = expected.status;
        state.percent_hundredths = 100 * expected.capacity;
        state.minutes_to_empty = -1;
        state.minutes_to_full = expected.charging ? 1 : -1;
        HakiosBatteryReport(&state, sizeof(state));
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
        const auto &dicts = service.published_properties.dictionaries;
        assert(dicts.at("AdapterDetails").numbers.at("Family") == (expected.external > 0 ? 0xe0004000 : 0));
        assert(!dicts.at("AdapterDetails").numbers.count("Watts"));
        if (expected.external > 0) {
            assert(ps.at("Ace6USBInputVoltage") == 5000 && ps.at("Ace6USBInputCurrent") == 500);
            assert(ps.at("Ace6USBInputPower") == 2500 && ps.at("Ace6USBAdapterType") == 1);
        } else {
            assert(!ps.count("Ace6USBInputVoltage") && !ps.count("Ace6USBInputCurrent"));
            assert(!ps.count("Ace6USBInputPower") && !ps.count("Ace6USBAdapterType"));
        }
        const auto &detail = dicts.at("BatteryData");
        assert(detail.numbers.at("CycleCount") == 374 && ps.at("CycleCount") == 374);
        assert(detail.numbers.at("NominalChargeCapacity") == 3191 && ps.at("AppleRawMaxCapacity") == 3191);
        assert(detail.numbers.at("DesignCapacity") == 3900 && ps.at("DesignCapacity") == 3900);
        assert(detail.numbers.at("Ace6StateOfHealth") == 94);
        assert(detail.numbers.at("Ace6FirstUseDate") == 20240229);
        assert(detail.numbers.at("Ace6OplusUISOH") == 93);
        assert((detail.arrays.at("Qmax") == std::vector<uint32_t>{3605}));
        assert((detail.arrays.at("Ace6CellQmax") == std::vector<uint32_t>{3608, 3605}));
        assert(detail.dictionaries.at("LifetimeData").numbers.empty());
        assert(dicts.at("ChargerData").numbers.empty());
        assert(service.updates == ++count);
    }
    /* A stock SDP port can supply less than the active system consumes.
     * Publish the controller status and signed pack current independently. */
    const auto previous_state = state;
    state.external = 1;
    state.percent_hundredths = 7100;
    state.minutes_to_full = -1;
    for (int status : { 1, 3 }) {
        state.status = status;
        for (int current : { -894000, -146000, 0, 100000 }) {
            state.current_ua = current;
            service.report(&state);
            const auto &ps = service.published_properties.numbers;
            assert(ps.at("IsCharging") == (status == 1));
            assert(ps.at("Ace6ChargingState") == status);
            assert(ps.at("Amperage") == current / 1000);
            assert(static_cast<int32_t>(ps.at("InstantAmperage")) == current / 1000);
            assert(ps.at("ExternalConnected") == 1 && ps.at("Ace6USBInputCurrent") == 500);
        }
    }
    state = previous_state;
    state.external = 1;
    state.status = 4;
    service.report(&state);
    state.usb_voltage_uv = -1;
    state.usb_current_ua = 0;
    state.usb_type = -1;
    service.report(&state);
    const auto &input = service.published_properties.numbers;
    assert(input.at("ExternalConnected") == 1 && input.at("FullyCharged") == 1);
    assert(input.at("Ace6USBInputCurrent") == 0 && !input.count("Ace6USBInputVoltage"));
    assert(!input.count("Ace6USBInputPower") && !input.count("Ace6USBAdapterType"));
    state.cycles = 0;
    state.gauge_soh_percent = 0;
    service.report(&state);
    const auto &dicts = service.published_properties.dictionaries;
    assert(dicts.at("BatteryData").numbers.at("CycleCount") == 0);
    assert(dicts.at("BatteryData").numbers.at("Ace6StateOfHealth") == 0);
    state.gauge_soh_percent = -1;
    state.first_use_yyyymmdd = 0;
    state.gauge_ui_soh_percent = -1;
    state.cell_qmax_mah[0] = 3605;
    state.cell_qmax_mah[1] = 3608;
    service.report(&state);
    assert((dicts.at("BatteryData").arrays.at("Qmax") == std::vector<uint32_t>{3605}));
    assert((dicts.at("BatteryData").arrays.at("Ace6CellQmax") == std::vector<uint32_t>{3605, 3608}));
    state.cell_qmax_mah[1] = 0;
    service.report(&state);
    assert(!dicts.at("BatteryData").numbers.count("Ace6StateOfHealth"));
    assert(!dicts.at("BatteryData").numbers.count("Ace6FirstUseDate"));
    assert(!dicts.at("BatteryData").numbers.count("Ace6OplusUISOH"));
    assert(!dicts.at("BatteryData").arrays.count("Qmax"));
    assert(!dicts.at("BatteryData").arrays.count("Ace6CellQmax"));
    assert(dicts.at("BatteryData").numbers.at("NominalChargeCapacity") == 3191);
    state.cell_voltage_uv[0] = state.cell_voltage_uv[1] = 0;
    state.full_uah = state.design_uah = 0;
    state.status = 1;
    service.report(&state);
    const auto &ps = service.published_properties.numbers;
    assert(ps.at("Ace6ChargingStateKnown") == 0 && ps.at("Ace6ChargingState") == 0);
    assert(ps.at("Ace6USBStateKnown") == 0);
    assert(ps.at("CurrentCapacity") == 100 && ps.at("FullyCharged") == 0);
    assert(ps.at("IsCharging") == 1);
    assert(!ps.count("Ace6USBInputCurrent"));
    assert(dicts.at("AdapterDetails").numbers.at("Watts") == 0);
    const auto &unavailable = dicts.at("BatteryData");
    assert(unavailable.numbers.empty() && unavailable.dictionaries.count("LifetimeData"));
    assert(dicts.at("ChargerData").numbers.empty());
    assert(!ps.count("CycleCount") && !ps.count("NominalChargeCapacity"));
    assert(!ps.count("DesignCapacity") && !ps.count("AppleRawMaxCapacity") && !ps.count("AppleRawCurrentCapacity"));
    delete battery;
    battery = nullptr;

    /* Boards without the SN28 startup path retain lazy registration. */
    HakiosBatteryReport(&state, sizeof(state));
    assert(battery && battery->at_registration.numbers.count("CurrentCapacity"));
    assert(!battery->at_registration.dictionaries.count("BatteryData"));
    assert(!battery->at_registration.dictionaries.count("ChargerData"));
    delete battery;
    battery = nullptr;
}
"""


def main():
    source = DRIVER.read_text()
    start = source.index("struct hakios_battery_state {")
    implementation = source[start:]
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
