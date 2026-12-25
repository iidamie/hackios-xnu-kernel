/* Publish the SSC-backed front light sensor in the IOKit service plane. */
#include "Ace6AmbientLight.h"
#include <IOKit/IOBSD.h>
#include <kern/locks.h>
#include <kern/task.h>
#include <libkern/c++/OSData.h>
#include <sys/ace6_sensors.h>
#include <sys/errno.h>
#include <sys/systm.h>
OSDefineMetaClassAndStructors(Ace6AmbientLight, IOService);

static Ace6AmbientLight *ambientLight;
static Ace6AmbientLight *hidNode;
static task_t hidOwner;
static LCK_GRP_DECLARE(alsLockGroup, "ace6-als");
static LCK_MTX_DECLARE(alsLock, &alsLockGroup);
static TUNABLE(uint32_t, stockBrightnessProfile, "blp", 1);

/*
 * 23G90 AABC::open parses the six four-float arrays from the registry entry
 * matched by the ALS HID ID. Each array pair defines a three-segment curve.
 * Fit the stock PLQ110 expressiveness spline in the AA605 DCS range. All
 * three profile slots use the same stock baseline; AABC owns user learning.
 */
static void
publishBrightnessProfile(IOService *sensor)
{
	static constexpr float lux[] = { 0.0f, 25.5f, 3750.0f, 10547.0f };
	static constexpr float nits[] = { 2.5f, 79.08f, 427.208f, 783.965f };
	auto *luxData = OSData::withBytes(lux, sizeof(lux));
	auto *nitsData = OSData::withBytes(nits, sizeof(nits));
	uint32_t supported = 1;
	if (!luxData || !nitsData ||
	    !sensor->setProperty("low-curve-lux-points", luxData) ||
	    !sensor->setProperty("low-curve-nits-points", nitsData) ||
	    !sensor->setProperty("med-curve-lux-points", luxData) ||
	    !sensor->setProperty("med-curve-nits-points", nitsData) ||
	    !sensor->setProperty("high-curve-lux-points", luxData) ||
	    !sensor->setProperty("high-curve-nits-points", nitsData) ||
	    !sensor->setProperty("support-custom-curve", &supported, sizeof(supported))) {
		IOLog("ace6-env: cannot publish the AA605 automatic brightness profile\n");
	}
	OSSafeReleaseNULL(luxData);
	OSSafeReleaseNULL(nitsData);
}

static bool
removeHIDNode()
{
	if (hidNode) {
		if (!hidNode->terminate(kIOServiceRequired)) return false;
		OSSafeReleaseNULL(hidNode);
		task_deallocate(hidOwner);
		hidOwner = TASK_NULL;
	}
	return true;
}

static Ace6AmbientLight *
makeLightNode(IOService *provider, uint64_t hidID)
{
	if (!provider) return nullptr;
	Ace6AmbientLight *sensor = OSTypeAlloc(Ace6AmbientLight);
	if (!sensor) return nullptr;
	/* Only the physical provider advertises the MobileGestalt capability. */
	/* CoreBrightness reads this device-tree property from the HID-matched
	 * node as four bytes. The HID event carries the calibrated float lux. */
	uint32_t supportsFloatLux = 1;
	if (!sensor->init() ||
	    (hidID ? (!sensor->initHIDRegistryID(hidID) ||
	    !sensor->setProperty("supports-float-lux", &supportsFloatLux, sizeof(supportsFloatLux))) :
	    (!sensor->setProperty("PrimaryUsagePage", HID_PAGE_APPLE_VENDOR, 32) ||
	    !sensor->setProperty("PrimaryUsage", HID_USAGE_APPLE_ALS, 32)))) {
		sensor->release();
		return nullptr;
	}
	if (hidID && stockBrightnessProfile == 1) publishBrightnessProfile(sensor);
	if (!sensor->attach(provider)) {
		sensor->release();
		return nullptr;
	}
	if (!sensor->start(provider)) {
		sensor->detach(provider);
		sensor->release();
		return nullptr;
	}
	return sensor;
}

/* The ADSP worker calls this outside the motion and QRTR locks. */
extern "C" void
ace6_ambient_light_publish(bool ready)
{
	lck_mtx_lock(&alsLock);
	if (hidOwner && !task_is_active(hidOwner)) removeHIDNode();
	/* A transient SSC reset invalidates samples, not the installed sensor or
	 * the HID service that owns this binding. */
	if (ready && !ambientLight) {
		ambientLight = makeLightNode(IOService::getResourceService(), 0);
		if (ambientLight) {
			ambientLight->registerService();
			IOLog("ace6-env: TCS3720 ambient light service published in IORegistry\n");
		}
	}
	lck_mtx_unlock(&alsLock);
}

extern "C" void
ace6_ambient_light_stop(void)
{
	lck_mtx_lock(&alsLock);
	if (removeHIDNode() && ambientLight && ambientLight->terminate(kIOServiceRequired)) {
		OSSafeReleaseNULL(ambientLight);
	}
	lck_mtx_unlock(&alsLock);
}

static int
bindHIDNode(task_t task, uint64_t id)
{
	if (!ambientLight) return EAGAIN;
	if (id < (1ULL << 48)) return EINVAL;
	if (hidNode) {
		if (task_is_active(hidOwner)) {
			return hidOwner == task && hidNode->getRegistryEntryID() == id ? 0 : EBUSY;
		}
		if (!removeHIDNode()) return EBUSY;
	}
	auto matching = IOService::registryEntryIDMatching(id);
	if (!matching) return ENOMEM;
	IOService *existing = IOService::copyMatchingService(matching);
	matching->release();
	if (existing) {
		existing->release();
		return EEXIST;
	}
	hidNode = makeLightNode(ambientLight, id);
	if (!hidNode) return ENOMEM;
	hidOwner = task;
	task_reference(hidOwner);
	/* The HID enumeration callback can return the ALS usage after this call. */
	hidNode->registerService(kIOServiceSynchronous);
	IOLog("ace6-env: TCS3720 HID registry binding %#llx\n", (unsigned long long)id);
	return 0;
}

extern "C" int
ace6_ambient_light_bind_hid(uint64_t id, bool bind)
{
	task_t task = current_task();
	if (!IOTaskHasEntitlement(task, "com.apple.private.hid.client.event-dispatch")) return EPERM;
	lck_mtx_lock(&alsLock);
	int error = 0;
	if (bind) error = bindHIDNode(task, id);
	else if (hidNode && hidOwner == task && hidNode->getRegistryEntryID() == id && !removeHIDNode()) error = EBUSY;
	lck_mtx_unlock(&alsLock);
	return error;
}
