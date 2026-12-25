#!/usr/bin/env python3
"""Exercise the production ALS publication and ownership logic with a mock registry."""
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]
DRIVER = ROOT / 'xnu26/files/iokit/Kernel/Ace6AmbientLight.cpp'
MOCK = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#define OSDeclareDefaultStructors(type) static_assert(true)
#define OSDefineMetaClassAndStructors(type, base) static_assert(true)
#define OSTypeAlloc(type) new type
#define OSSafeReleaseNULL(node) do { if (node) (node)->release(); (node) = nullptr; } while (0)
#define IOLog(...) ((void)0)
#define TUNABLE(type, name, bootarg, fallback) type name = fallback
#define LCK_GRP_DECLARE(name, desc) int name
#define LCK_MTX_DECLARE(name, group) int name = *group
enum { kIOServiceRequired = 1, kIOServiceSynchronous = 2 };
struct Task { bool entitled; bool active; unsigned references; };
using task_t = Task *;
constexpr task_t TASK_NULL = nullptr;
static task_t caller;
static constexpr uint64_t firstID = 0x1016fdc000003;
static constexpr uint64_t secondID = firstID + 1;
static unsigned registrations, terminations, releases;
static uint64_t collision;
static bool failStart, failTermination, failFloatLuxProperty;
static bool failProfileProperty;
static task_t current_task() { return caller; }
static bool IOTaskHasEntitlement(task_t task, const char *name) {
    assert(!std::strcmp(name, "com.apple.private.hid.client.event-dispatch"));
    return task->entitled;
}
static bool task_is_active(task_t task) { return task->active; }
static void task_reference(task_t task) { task->references++; }
static void task_deallocate(task_t task) { assert(task->references--); }
static void lck_mtx_lock(int *lock) { assert((*lock)++ == 0); }
static void lck_mtx_unlock(int *lock) { assert((*lock)-- == 1); }

struct Match { uint64_t id; void release() { delete this; } };
struct OSData {
    float points[4];
    static OSData *withBytes(const void *bytes, unsigned length) {
        assert(length == 4 * sizeof(float));
        auto *data = new OSData;
        std::memcpy(data->points, bytes, length);
        return data;
    }
    void release() { delete this; }
};
struct IOService {
    uint64_t id = 0;
    unsigned properties = 0;
    bool floatLux = false;
    unsigned profileArrays = 0;
    bool profileEnabled = false;
    bool attached = false;
    static IOService *getResourceService() { static IOService resources; return &resources; }
    static Match *registryEntryIDMatching(uint64_t id) { return new Match{id}; }
    static IOService *copyMatchingService(Match *match) {
        return match->id == collision ? new IOService : nullptr;
    }
    bool init() { return true; }
    bool setProperty(const char *, unsigned, unsigned) { properties++; return true; }
    bool setProperty(const char *key, OSData *data) {
        assert(id && !attached && std::strstr(key, "-curve-"));
        const auto &points = data->points;
        for (unsigned i = 1; i < 4; ++i) assert(points[i] > points[i-1]);
        if (std::strstr(key, "-lux-")) assert(points[0] == 0.0f && points[3] == 10547.0f);
        else assert(points[0] == 2.5f && points[3] == 783.965f);
        if (failProfileProperty && profileArrays == 3) return false;
        profileArrays++;
        return true;
    }
    bool setProperty(const char *key, void *bytes, unsigned length) {
        assert(id && !attached);
        uint32_t supported = 0;
        assert(length == sizeof(supported));
        std::memcpy(&supported, bytes, length);
        assert(supported == 1);
        if (!std::strcmp(key, "support-custom-curve")) {
            assert(profileArrays == 6);
            profileEnabled = true;
        } else {
            assert(!std::strcmp(key, "supports-float-lux"));
            if (failFloatLuxProperty) return false;
            floatLux = true;
        }
        return true;
    }
    bool attach(IOService *provider) { assert(provider); attached = true; return true; }
    bool start(IOService *provider) { assert(provider && attached); return !failStart; }
    void detach(IOService *provider) { assert(provider && attached); attached = false; }
    void registerService(unsigned options = 0) {
        assert(attached && (id ? (options == kIOServiceSynchronous && floatLux && !properties) :
                            (!floatLux && properties == 2)));
        registrations++;
    }
    bool terminate(unsigned flags) {
        assert(flags == kIOServiceRequired && attached);
        terminations++;
        return !failTermination;
    }
    virtual ~IOService() = default;
    void release() { releases++; delete this; }
    uint64_t getRegistryEntryID() const { return id; }
};
'''

CHECKS = r'''
bool Ace6AmbientLight::initHIDRegistryID(uint64_t identifier) {
    assert(!attached && !id && identifier >= (1ULL << 48));
    id = identifier;
    return true;
}
int main() {
    Task first{true, true, 0}, second{true, true, 0}, denied{false, true, 0};
    caller = &first;
    assert(ace6_ambient_light_bind_hid(firstID, true) == EAGAIN);
    ace6_ambient_light_publish(true);
    ace6_ambient_light_publish(true);
    assert(registrations == 1);
    assert(ace6_ambient_light_bind_hid(0x100000182, true) == EINVAL);
    caller = &denied;
    assert(ace6_ambient_light_bind_hid(firstID, true) == EPERM);
    caller = &first;
    collision = firstID;
    assert(ace6_ambient_light_bind_hid(firstID, true) == EEXIST && !first.references);
    collision = 0;
    failFloatLuxProperty = true;
    assert(ace6_ambient_light_bind_hid(firstID, true) == ENOMEM && !first.references);
    assert(registrations == 1 && !hidNode);
    failFloatLuxProperty = false;
    failStart = true;
    assert(ace6_ambient_light_bind_hid(firstID, true) == ENOMEM && !first.references);
    failStart = false;
    assert(ace6_ambient_light_bind_hid(firstID, true) == 0);
    assert(ace6_ambient_light_bind_hid(firstID, true) == 0);
    assert(hidNode->profileArrays == 6 && hidNode->profileEnabled);
    assert(registrations == 2 && first.references == 1);
    ace6_ambient_light_publish(false);
    assert(!terminations && first.references == 1);
    caller = &second;
    assert(ace6_ambient_light_bind_hid(secondID, true) == EBUSY);
    assert(ace6_ambient_light_bind_hid(firstID, false) == 0 && first.references == 1);
    first.active = false;
    failTermination = true;
    assert(ace6_ambient_light_bind_hid(secondID, true) == EBUSY && first.references == 1);
    failTermination = false;
    stockBrightnessProfile = 0;
    assert(ace6_ambient_light_bind_hid(secondID, true) == 0);
    assert(!hidNode->profileArrays && !hidNode->profileEnabled);
    assert(registrations == 3 && !first.references && second.references == 1);
    second.active = false;
    ace6_ambient_light_publish(true);
    assert(!second.references && !hidNode && ambientLight);
    ace6_ambient_light_stop();
    assert(!ambientLight && !hidNode && releases == 6);
    stockBrightnessProfile = 1;
    caller = &first;
    first.active = true;
    failProfileProperty = true;
    ace6_ambient_light_publish(true);
    assert(ace6_ambient_light_bind_hid(firstID, true) == 0);
    assert(hidNode->floatLux && hidNode->profileArrays == 3 && !hidNode->profileEnabled);
    ace6_ambient_light_stop();
    assert(!first.references && !ambientLight && !hidNode);
}
'''

with TemporaryDirectory() as directory:
    tmp = Path(directory)
    for name in ('IOKit/IOService.h', 'IOKit/IOBSD.h', 'kern/locks.h', 'kern/task.h',
                 'libkern/c++/OSData.h', 'sys/ioccom.h', 'sys/systm.h'):
        path = tmp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(MOCK if name == 'IOKit/IOService.h' else '')
    fixture = tmp / 'test.cpp'
    fixture.write_text(f'#include "{DRIVER}"\n' + CHECKS)
    for compiler in ('clang++', 'g++'):
        binary = tmp / 'test'
        subprocess.run([compiler, '-std=c++17', '-Wall', '-Wextra', '-Werror', '-no-pie',
                        '-fsanitize=address,undefined', '-I', str(tmp), '-I', str(ROOT / 'xnu26/files/bsd'),
                        str(fixture), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
        print(f'{compiler}: ALS float precision, AA605 curve properties, ownership, SSC reset and teardown passed')
