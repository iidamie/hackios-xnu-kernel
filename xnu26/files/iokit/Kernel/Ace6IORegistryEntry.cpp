/* Compile the XNU registry with the ALS node's pre-attach ID initializer.
 * Keep the ExpansionData definition in its owning XNU translation unit. */
#include "IORegistryEntry.cpp"
#include "Ace6AmbientLight.h"

bool
Ace6AmbientLight::initHIDRegistryID(uint64_t id)
{
	/* Native registry IDs start at 2^32. The event server allocates virtual
	 * IDs in the high range from its connection identity and sequence. */
	auto entry = IORegistryEntry::reserved;
	if (id < (1ULL << 48) || !entry || entry->fRegistryEntryID != 0) {
		return false;
	}
	entry->fRegistryEntryID = id;
	return true;
}
