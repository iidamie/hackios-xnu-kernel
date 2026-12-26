#!/usr/bin/env python3
"""Exercise the production SMC struct method without Apple hardware."""
import os
from pathlib import Path
import subprocess
import tempfile


SOURCE = Path(__file__).resolve().parents[2] / 'xnu26/files/iokit/Kernel/Ace6SMC.cpp'

STUB = r"""
#include <cassert>
#include <cstdint>
#include <cstring>

using IOReturn = int;
enum { kIOReturnSuccess, kIOReturnBadArgument, kIOReturnUnsupported };
struct IOExternalMethodArguments {
    const void *structureInput = nullptr;
    size_t structureInputSize = 0;
    void *structureOutput = nullptr;
    size_t structureOutputSize = 0;
    unsigned scalarInputCount = 0, scalarOutputCount = 0;
};
struct IOExternalMethodDispatch {};
struct OSObject {};
class IOUserClient {
public:
    virtual ~IOUserClient() = default;
    virtual IOReturn clientClose() = 0;
    virtual IOReturn externalMethod(uint32_t, IOExternalMethodArguments *,
        IOExternalMethodDispatch *, OSObject *, void *) = 0;
    void terminate() { terminated = true; }
    bool terminated = false;
};
#define OSDeclareDefaultStructors(class_name)
#define OSDefineMetaClassAndStructors(class_name, base)
"""

TEST = r"""
int main()
{
    AppleSMCUserClient client;
    unsigned char in[0xa8], out[0xb0];
    memset(in, 0x5a, sizeof(in));
    memset(out, 0xcc, sizeof(out));
    IOExternalMethodArguments args;
    auto call = [&](unsigned selector) {
        return client.externalMethod(selector, &args, nullptr, nullptr, nullptr);
    };
    assert(call(0) == kIOReturnSuccess && call(1) == kIOReturnSuccess);
    assert(call(2) == kIOReturnBadArgument && call(3) == kIOReturnUnsupported);
    args = {in, sizeof(in) - 1, out, sizeof(out)};
    assert(call(2) == kIOReturnBadArgument);
    args.structureInputSize = sizeof(in);
    args.structureOutputSize = sizeof(in) - 1;
    assert(call(2) == kIOReturnBadArgument);
    args.structureOutputSize = sizeof(out);
    args.scalarOutputCount = 1;
    assert(call(2) == kIOReturnBadArgument);
    args.scalarOutputCount = 0;
    in[0x2a] = 6;
    assert(call(2) == kIOReturnUnsupported && out[0] == 0xcc);
    in[0x2a] = 8;
    assert(call(2) == kIOReturnSuccess && out[0x28] == 0xb8);
    assert(args.structureOutputSize == sizeof(in) && out[0xa8] == 0xcc);
    in[0x2a] = 9;
    assert(call(2) == kIOReturnSuccess && out[0x28] == 0x84);
    const uint32_t key = 0x234b4559;
    memcpy(in, &key, sizeof(key));
    assert(call(2) == kIOReturnSuccess && out[0x28] == 0 && out[0x24] == 0x80);
    uint32_t size, type;
    memcpy(&size, out + 0x1c, sizeof(size));
    memcpy(&type, out + 0x20, sizeof(type));
    assert(size == 4 && type == 0x75693332);
    in[0x2a] = 5;
    assert(call(2) == kIOReturnSuccess && out[0x28] == 0);
    for (unsigned i = 0x30; i < sizeof(in); i++) assert(out[i] == 0);
    assert(client.clientClose() == kIOReturnSuccess && client.terminated);
}
"""


def main():
    source = SOURCE.read_text()
    implementation = source[source.index('namespace {'):source.index('class AppleSMC :')]
    with tempfile.TemporaryDirectory(prefix='ace6-smc-') as folder:
        fixture = Path(folder) / 'smc.cpp'
        binary = fixture.with_suffix('')
        fixture.write_text(STUB + implementation + TEST)
        subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-pie', '-no-pie',
                        str(fixture), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
    print('SMC catalogue host regression passed')


if __name__ == '__main__':
    main()
