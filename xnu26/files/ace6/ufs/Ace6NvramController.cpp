/* Adapted from K90/PLQ110 AnnibaleNVRAM, backed by Ace 6's native UFS queue. */
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/nvram/IONVRAMController.h>
#include "Ace6Nvram.h"

bool ace6_nvram_proxy_installed(void);
bool ace6_nvram_is_controller(const IONVRAMController *controller);

class Ace6NvramController : public IONVRAMController
{
    OSDeclareDefaultStructors(Ace6NvramController);
    uint32_t bank;

public:
    IOReturn select(uint32_t index) APPLE_KEXT_OVERRIDE;
    IOReturn eraseBank() APPLE_KEXT_OVERRIDE;
    IOReturn read(IOByteCount offset, UInt8 *buffer, IOByteCount length) APPLE_KEXT_OVERRIDE;
    IOReturn write(IOByteCount offset, UInt8 *buffer, IOByteCount length) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(Ace6NvramController, IONVRAMController);
static Ace6NvramController *controller;

IOReturn Ace6NvramController::select(uint32_t index)
{
    if (index >= ACE6_NVRAM_BANK_COUNT) return kIOReturnBadArgument;
    bank = index;
    return kIOReturnSuccess;
}

IOReturn Ace6NvramController::eraseBank()
{
    return kIOReturnSuccess; // UFS rewrites blocks in place.
}

IOReturn Ace6NvramController::read(IOByteCount offset, UInt8 *buffer, IOByteCount length)
{
    if (offset > ACE6_NVRAM_BANK_SIZE || length > ACE6_NVRAM_BANK_SIZE - offset)
        return kIOReturnBadArgument;
    return ace6_nvram_read(bank, (uint32_t)offset, buffer, (uint32_t)length) == 0 ?
        kIOReturnSuccess : kIOReturnIOError;
}

IOReturn Ace6NvramController::write(IOByteCount offset, UInt8 *buffer, IOByteCount length)
{
    if (offset || length != ACE6_NVRAM_BANK_SIZE) return kIOReturnBadArgument;
    // commit includes both cache barriers so a flush error reaches the CHRP handler.
    return ace6_nvram_commit(bank, buffer) == 0 ? kIOReturnSuccess : kIOReturnIOError;
}

bool ace6_nvram_is_controller(const IONVRAMController *candidate)
{
    return controller && controller == candidate;
}

void ace6_nvram_register(void)
{
    IOService *platform = IOService::getPlatform();
    if (controller || !platform || !ace6_nvram_proxy_installed()) return;
    auto *service = OSTypeAlloc(Ace6NvramController);
    if (!service || !service->init() || !service->attach(platform)) {
        OSSafeReleaseNULL(service);
        IOLog("ace6-nvram: controller attach failed\n");
        return;
    }
    controller = service;
    IOLog("ace6-nvram: controller registered\n");
    controller->registerService();
}

void ace6_nvram_sync_on_return(void)
{
    if (controller) PESyncNVRAM();
}
