#pragma once

#include <IOKit/IOService.h>

class Ace6AmbientLight : public IOService {
	OSDeclareDefaultStructors(Ace6AmbientLight);

public:
	bool initHIDRegistryID(uint64_t id);
};
