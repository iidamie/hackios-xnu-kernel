/* SPDX-License-Identifier: MIT */
/* Read-only empty SMC key catalogue for 23G90 power telemetry. The enumeration
 * contract follows iola1999's K90 fix 3c7f1352 and the stock libSMC client.
 */
#include <IOKit/IOLib.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOUserClient.h>

namespace {
constexpr size_t smc_packet_size = 0xa8;
constexpr size_t smc_result_offset = 0x28;
constexpr size_t smc_command_offset = 0x2a;
constexpr uint32_t smc_key_count = 0x234b4559; /* #KEY */
constexpr uint32_t smc_ui32 = 0x75693332; /* ui32 */

IOReturn
ace6_smc_query(const IOExternalMethodArguments &args)
{
	if (args.structureInput == nullptr || args.structureOutput == nullptr ||
	    args.structureInputSize != smc_packet_size || args.structureOutputSize < smc_packet_size) {
		return kIOReturnBadArgument;
	}
	const auto *input = static_cast<const uint8_t *>(args.structureInput);
	auto *output = static_cast<uint8_t *>(args.structureOutput);
	const uint8_t command = input[smc_command_offset];
	uint32_t key;
	memcpy(&key, input, sizeof(key));
	if (command != 5 && command != 8 && command != 9) return kIOReturnUnsupported;

	memset(output, 0, smc_packet_size);
	memcpy(output, &key, sizeof(key));
	output[smc_command_offset] = command;
	if (command == 8) { /* GetKeyFromIndex. libSMC maps range end to -4. */
		output[smc_result_offset] = 0xb8;
	} else if (key != smc_key_count) {
		output[smc_result_offset] = 0x84;
	} else if (command == 9) { /* GetKeyInfo for #KEY. ReadKey already has a zero payload. */
		const uint32_t size = sizeof(uint32_t);
		memcpy(output + 0x1c, &size, sizeof(size));
		memcpy(output + 0x20, &smc_ui32, sizeof(smc_ui32));
		output[0x24] = 0x80; /* readable */
	}
	return kIOReturnSuccess;
}
} // namespace

/* libSMC matches AppleSMC by class and opens its standard user client. */
class AppleSMCUserClient : public IOUserClient {
	OSDeclareDefaultStructors(AppleSMCUserClient);
public:
	IOReturn clientClose() override;
	IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
	    IOExternalMethodDispatch *, OSObject *, void *) override;
};

OSDefineMetaClassAndStructors(AppleSMCUserClient, IOUserClient);

IOReturn
AppleSMCUserClient::clientClose()
{
	terminate();
	return kIOReturnSuccess;
}

IOReturn
AppleSMCUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args,
    IOExternalMethodDispatch *, OSObject *, void *)
{
	switch (selector) {
	case 0: /* open */
	case 1: /* close */
		if (args == nullptr || args->scalarInputCount != 0 || args->scalarOutputCount != 0 ||
		    args->structureInputSize != 0 || args->structureOutputSize != 0) return kIOReturnBadArgument;
		return kIOReturnSuccess;
	case 2: { /* struct call */
		if (args == nullptr || args->scalarInputCount != 0 || args->scalarOutputCount != 0) {
			return kIOReturnBadArgument;
		}
		IOReturn result = ace6_smc_query(*args);
		if (result == kIOReturnSuccess) args->structureOutputSize = smc_packet_size;
		return result;
	}
	default:
		return kIOReturnUnsupported;
	}
}

class AppleSMC : public IOService {
	OSDeclareDefaultStructors(AppleSMC);
};

OSDefineMetaClassAndStructors(AppleSMC, IOService);

extern "C" void
ace6_smc_init(void)
{
	IOService *platform = IOService::getPlatform();
	if (platform == nullptr) return;
	AppleSMC *service = OSTypeAlloc(AppleSMC);
	if (service == nullptr) return;
	if (!service->init() || !service->setProperty(kIOUserClientClassKey, "AppleSMCUserClient") ||
	    !service->attach(platform)) {
		service->release();
		return;
	}
	if (!service->start(platform)) {
		service->detach(platform);
		service->release();
		return;
	}
	service->registerService();
	IOLog("ace6-smc: registered read-only empty key catalogue\n");
}
