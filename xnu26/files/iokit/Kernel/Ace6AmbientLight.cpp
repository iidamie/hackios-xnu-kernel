/* Publish the SSC-backed front light sensor in the IOKit service plane. */
#include <IOKit/IOService.h>
#include <sys/ace6_sensors.h>

class Ace6AmbientLight : public IOService {
	OSDeclareDefaultStructors(Ace6AmbientLight);
};
OSDefineMetaClassAndStructors(Ace6AmbientLight, IOService);

static Ace6AmbientLight *ambientLight;

/* Called only by the ADSP client worker, outside the motion and QRTR locks.
 * MobileGestalt matches these properties in IOService. CoreBrightness gets
 * the readings from the same SSC channel via the environmental HID bridge. */
extern "C" void
ace6_ambient_light_publish(bool ready)
{
	if (!ready) {
		if (ambientLight && ambientLight->terminate(kIOServiceRequired)) {
			OSSafeReleaseNULL(ambientLight);
		}
		return;
	}
	if (ambientLight) return;

	IOService *provider = IOService::getResourceService();
	if (!provider) return;
	Ace6AmbientLight *sensor = OSTypeAlloc(Ace6AmbientLight);
	if (!sensor) return;
	if (!sensor->init() ||
	    !sensor->setProperty("PrimaryUsagePage", HID_PAGE_APPLE_VENDOR, 32) ||
	    !sensor->setProperty("PrimaryUsage", HID_USAGE_APPLE_ALS, 32) ||
	    !sensor->attach(provider)) {
		sensor->release();
		return;
	}
	if (!sensor->start(provider)) {
		sensor->detach(provider);
		sensor->release();
		return;
	}
	ambientLight = sensor;
	sensor->registerService();
	IOLog("ace6-env: TCS3720 ambient light service published in IORegistry\n");
}
