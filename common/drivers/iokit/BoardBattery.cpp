/*
 * HakiosBattery: the phone's battery as Darwin looks for it, an IOPMPowerSource.
 *
 * powerd finds every service of the class IOPMPowerSource (it calls the first "InternalBattery-0"),
 * listens for its kIOPMMessageBatteryStatusHasChanged and then reads its properties: whether a
 * battery is installed, CurrentCapacity and MaxCapacity (without both it gives up on the battery),
 * whether a charger is connected and charging, voltage, current, cycles, the charger's details.
 * From them it makes the power sources list (IOPSCopyPowerSourcesInfo) and posts its notifications,
 * and everything else follows from that: the status bar's battery, the lock screen's "Charging",
 * the Batteries widget, Settings > Battery.
 *
 * What the values are comes from the audio DSP's battery manager (bsd/dev/board/adsp.c,
 * with adsp=1, unless battmgr=0), by way of bsd/dev/board/battery.c, which calls
 * HakiosBatteryReport() with every reading. On PLQ110, the SN28 driver registers the service
 * before starting its worker so that batteryintelligenced can read its property dictionaries
 * even before telemetry arrives. Nothing here asks the charger anything or tells it anything.
 *
 * As on Apple's newer batteries, CurrentCapacity is the percentage that the fuel gauge shows (and
 * MaxCapacity 100); the charges in mAh are AppleRawCurrentCapacity, AppleRawMaxCapacity (what the
 * gauge has learnt a full charge to be), NominalChargeCapacity and DesignCapacity.
 *
 * How long the charge lasts is said as a fuel gauge of Apple's says it, in minutes: TimeRemaining (-1 while it is
 * not known), and AvgTimeToEmpty and AvgTimeToFull, of which the one that does not apply, or is not known, is 65535.
 * The minutes are battery.c's (board/battery_core.h: the charge at the current averaged over a minute); with
 * battery_time=0 none of the three is there, as before. After the idea of the OnePlus Nord 2 port's piece 0701
 * (frxncyyy/ios-denniz), which found these the keys to say it by; nothing of its code is here.
 */

#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSymbol.h>

/* The same as struct hakios_battery_state in bsd/sys/board/input.h, which is not seen from here. */
struct hakios_battery_state {
	uint32_t size;
	int32_t percent_hundredths;
	int32_t voltage_uv;
	int32_t current_ua;             /* more than 0 while the battery takes charge */
	int32_t temperature_hundredths;
	int32_t present, external, status;
	int32_t charge_uah, full_uah, design_uah, cycles;
	int32_t usb_type;
	int32_t usb_voltage_uv, usb_current_ua;
	int32_t minutes_to_empty, minutes_to_full;      /* -1 not known or not what is happening, -2 not to be said */
	int32_t cell_voltage_uv[2];
	int32_t gauge_soh_percent;
	uint32_t first_use_yyyymmdd;
	int32_t gauge_ui_soh_percent;
	uint16_t cell_qmax_mah[2];
};

extern "C" void HakiosBatteryReport(const void * state, unsigned size);
extern "C" void HakiosBatteryStart(void);

class HakiosBattery : public IOPMPowerSource
{
	OSDeclareDefaultStructors(HakiosBattery);

public:
	void report(const struct hakios_battery_state * b);
	bool prepareHealthData();

private:
	bool reportedCells = false;
	bool healthDataReady = false;
	void number(const char * key, long long value);
	void flag(const char * key, bool value);
	void object(const char * key, OSObject * value);
	void forget(const char * key);
};

OSDefineMetaClassAndStructors(HakiosBattery, IOPMPowerSource);

static HakiosBattery * battery;

static void
dictionary_number(OSDictionary * dict, const char * key, uint32_t value)
{
	OSNumber * n = OSNumber::withNumber(value, 32);
	if (n != NULL) {
		dict->setObject(key, n);
		n->release();
	}
}

static OSDictionary *
battery_data(const struct hakios_battery_state * b, bool gauge_capacities)
{
	OSDictionary * data = OSDictionary::withCapacity(9);
	OSDictionary * lifetime = OSDictionary::withCapacity(1);
	if (data == NULL || lifetime == NULL || !data->setObject("LifetimeData", lifetime)) {
		OSSafeReleaseNULL(data);
	}
	OSSafeReleaseNULL(lifetime);

	/* Unavailable leaves remain absent, including lifetime and charge-voltage limit. */
	if (data == NULL || b == NULL) return data;
	if (gauge_capacities) {
		dictionary_number(data, "CycleCount", b->cycles);
		dictionary_number(data, "NominalChargeCapacity", b->full_uah / 1000);
	}
	if (b->design_uah > 0) dictionary_number(data, "DesignCapacity", b->design_uah / 1000);
	if (b->gauge_soh_percent >= 0 && b->gauge_soh_percent <= 100) {
		dictionary_number(data, "Ace6StateOfHealth", b->gauge_soh_percent);
	}
	if (b->first_use_yyyymmdd != 0) dictionary_number(data, "Ace6FirstUseDate", b->first_use_yyyymmdd);
	if (b->gauge_ui_soh_percent >= 0 && b->gauge_ui_soh_percent <= 100) {
		dictionary_number(data, "Ace6OplusUISOH", b->gauge_ui_soh_percent);
	}
	if (b->cell_qmax_mah[0] != 0 && b->cell_qmax_mah[1] != 0) {
		/* 23G90 powerd uses the first Qmax element. For this series pack,
		 * use the lower cell's Qmax as in the stock energy_full property. */
		OSArray * cells = OSArray::withCapacity(2);
		OSArray * pack = OSArray::withCapacity(1);
		OSNumber * first = OSNumber::withNumber(b->cell_qmax_mah[0], 32);
		OSNumber * second = OSNumber::withNumber(b->cell_qmax_mah[1], 32);
		if (first != NULL && second != NULL) {
			if (cells != NULL && cells->setObject(first) && cells->setObject(second)) {
				data->setObject("Ace6CellQmax", cells);
			}
			OSNumber * limiting = b->cell_qmax_mah[0] <= b->cell_qmax_mah[1] ? first : second;
			if (pack != NULL && pack->setObject(limiting)) {
				data->setObject("Qmax", pack);
			}
		}
		OSSafeReleaseNULL(second);
		OSSafeReleaseNULL(first);
		OSSafeReleaseNULL(pack);
		OSSafeReleaseNULL(cells);
	}
	return data;
}

bool
HakiosBattery::prepareHealthData()
{
	if (healthDataReady) return true;
	OSDictionary * data = battery_data(NULL, false);
	OSDictionary * charger = OSDictionary::withCapacity(1);
	if (data != NULL && charger != NULL) {
		/* Like K90, satisfy the dictionary types required by batteryintelligenced. */
		object("BatteryData", data);
		object("ChargerData", charger);
		healthDataReady = true;
	}
	OSSafeReleaseNULL(data);
	OSSafeReleaseNULL(charger);
	return healthDataReady;
}

void
HakiosBattery::number(const char * key, long long value)
{
	const OSSymbol * symbol = OSSymbol::withCString(key);
	OSNumber * n = OSNumber::withNumber((unsigned long long) value, 32);

	if (symbol != NULL && n != NULL) {
		setPSProperty(symbol, n);
	}
	OSSafeReleaseNULL(n);
	OSSafeReleaseNULL(symbol);
}

void
HakiosBattery::flag(const char * key, bool value)
{
	const OSSymbol * symbol = OSSymbol::withCString(key);

	if (symbol != NULL) {
		setPSProperty(symbol, value ? kOSBooleanTrue : kOSBooleanFalse);
	}
	OSSafeReleaseNULL(symbol);
}

void
HakiosBattery::object(const char * key, OSObject * value)
{
	const OSSymbol * symbol = OSSymbol::withCString(key);

	if (symbol != NULL && value != NULL) {
		setPSProperty(symbol, value);
	}
	OSSafeReleaseNULL(symbol);
}

void
HakiosBattery::forget(const char * key)
{
	const OSSymbol * symbol = OSSymbol::withCString(key);
	if (symbol != NULL && properties->getObject(symbol) != NULL) {
		properties->removeObject(symbol);
		removeProperty(symbol);
		settingsChangedSinceUpdate = true;
	}
	OSSafeReleaseNULL(symbol);
}

/*
 * What Darwin calls the charger by (IOPSKeysPrivate.h's kIOPSFamilyCode*, iokit_family_err(sub_iokit_usb, n)),
 * from Linux's POWER_SUPPLY_USB_TYPE_*, as the DSP gives it.
 */
static unsigned
family_code(int usb_type)
{
	switch (usb_type) {
	case 1: return 0xe0004000;      /* SDP, a computer's port: kIOPSFamilyCodeUSBHost */
	case 2: return 0xe0004004;      /* DCP, a charger: kIOPSFamilyCodeUSBChargingPortDedicated */
	case 3: return 0xe0004005;      /* CDP, a computer's charging port: kIOPSFamilyCodeUSBChargingPortDownstream */
	case 5: return 0xe0004009;      /* USB-C: kIOPSFamilyCodeUSBCTypeC */
	case 6: case 7: case 8: return 0xe000400a;      /* USB Power Delivery: kIOPSFamilyCodeUSBCPD */
	default: return 0xe0004007;     /* kIOPSFamilyCodeUSBUnknown */
	}
}

void
HakiosBattery::report(const struct hakios_battery_state * b)
{
	int percent = (b->percent_hundredths + 50) / 100;
	bool external = b->external > 0;
	bool charging = external && b->status == 1;            /* POWER_SUPPLY_STATUS_CHARGING */
	bool cell_measurements = b->present && b->cell_voltage_uv[0] > 0 && b->cell_voltage_uv[1] > 0;
	bool gauge_capacities = cell_measurements && b->full_uah > 0;

	percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
	setBatteryInstalled(b->present != 0);
	setExternalConnected(external);
	setExternalChargeCapable(external);
	setIsCharging(charging);
	flag("FullyCharged", external && b->status == 4);       /* POWER_SUPPLY_STATUS_FULL */
	flag("AppleRawExternalConnected", external);
	if (cell_measurements || reportedCells) {
		number("Ace6Cell1Voltage", cell_measurements ? b->cell_voltage_uv[0] / 1000 : 0);
		number("Ace6Cell2Voltage", cell_measurements ? b->cell_voltage_uv[1] / 1000 : 0);
		flag("Ace6USBStateKnown", cell_measurements && b->external >= 0);
		flag("Ace6ChargingStateKnown", cell_measurements && b->status != 0);
		number("Ace6ChargingState", cell_measurements ? b->status : 0);
		bool input_voltage = cell_measurements && external && b->usb_voltage_uv >= 0;
		bool input_current = cell_measurements && external && b->usb_current_ua >= 0;
		if (input_voltage) number("Ace6USBInputVoltage", b->usb_voltage_uv / 1000);
		else forget("Ace6USBInputVoltage");
		if (input_current) number("Ace6USBInputCurrent", b->usb_current_ua / 1000);
		else forget("Ace6USBInputCurrent");
		if (input_voltage && input_current) {
			number("Ace6USBInputPower", (long long) b->usb_voltage_uv * b->usb_current_ua / 1000000000);
		} else {
			forget("Ace6USBInputPower");
		}
		if (cell_measurements && external && b->usb_type >= 0) number("Ace6USBAdapterType", b->usb_type);
		else forget("Ace6USBAdapterType");
	}
	setCurrentCapacity((unsigned) percent);
	setMaxCapacity(100);
	/* (the DSP's numbers are signed: one below zero, as a gauge that has not settled may give, is none for powerd, not a
	 * voltage of four billion millivolts) */
	setVoltage((unsigned) (b->voltage_uv > 0 ? b->voltage_uv / 1000 : 0));
	setAmperage(b->current_ua / 1000);
	number("InstantAmperage", b->current_ua / 1000);
	number("Temperature", b->temperature_hundredths);
	if (gauge_capacities || b->charge_uah > 0) {
		number("AppleRawCurrentCapacity", b->charge_uah / 1000);
	} else if (reportedCells) {
		forget("AppleRawCurrentCapacity");
	}
	if (b->full_uah > 0) {
		number("AppleRawMaxCapacity", b->full_uah / 1000);
		number("NominalChargeCapacity", b->full_uah / 1000);
	} else if (reportedCells) {
		forget("AppleRawMaxCapacity");
		forget("NominalChargeCapacity");
	}
	if (b->design_uah > 0) {
		number("DesignCapacity", b->design_uah / 1000);
	} else if (reportedCells) {
		forget("DesignCapacity");
	}
	if (gauge_capacities || b->cycles > 0) {
		setCycleCount((unsigned) b->cycles);
	} else if (reportedCells) {
		forget("CycleCount");
	}
	if ((healthDataReady || cell_measurements) && prepareHealthData()) {
		OSDictionary * data = battery_data(cell_measurements ? b : NULL, gauge_capacities);
		if (data != NULL) {
			object("BatteryData", data);
			data->release();
		}
	}
	reportedCells = cell_measurements;
	if (b->minutes_to_empty >= -1 && b->minutes_to_full >= -1) {
		/* (battery.c knows at most one of the two at a time) */
		setTimeRemaining(b->minutes_to_empty >= 0 ? b->minutes_to_empty : b->minutes_to_full);
		number("AvgTimeToEmpty", b->minutes_to_empty >= 0 ? b->minutes_to_empty : 65535);
		number("AvgTimeToFull", b->minutes_to_full >= 0 ? b->minutes_to_full : 65535);
	}

	if (external) {
		OSDictionary * adapter = OSDictionary::withCapacity(6);
		if (adapter != NULL) {
			/* For Ace 6, VBUS and IBUS measure live draw. Adapter ratings need a separate source. */
			if (!cell_measurements) {
				long long mv = b->usb_voltage_uv > 0 ? b->usb_voltage_uv / 1000 : 0;
				long long ma = b->usb_current_ua > 0 ? b->usb_current_ua / 1000 : 0;
				dictionary_number(adapter, kIOPMPSAdapterDetailsWattsKey, (mv * ma + 500000) / 1000000);
				dictionary_number(adapter, kIOPMPSAdapterDetailsAmperageKey, ma);
				dictionary_number(adapter, kIOPMPSAdapterDetailsVoltage, mv);
			}
			dictionary_number(adapter, kIOPMPSAdapterDetailsFamilyKey, family_code(b->usb_type));
			adapter->setObject("IsWireless", kOSBooleanFalse);
			object(kIOPMPSAdapterDetailsKey, adapter);
			adapter->release();
		}
	} else {
		OSDictionary * none = OSDictionary::withCapacity(1);
		OSNumber * n = OSNumber::withNumber(0ULL, 32);    /* kIOPSFamilyCodeDisconnected */

		if (none != NULL && n != NULL) {
			none->setObject(kIOPMPSAdapterDetailsFamilyKey, n);
			object(kIOPMPSAdapterDetailsKey, none);
		}
		OSSafeReleaseNULL(n);
		OSSafeReleaseNULL(none);
	}
	updateStatus();
}

/* Creation and updates are serialized by battery_report_lock in bsd/dev/board/battery.c. */
static bool
make_battery_service(const struct hakios_battery_state * b)
{
	IOService * platform = IOService::getPlatform();
	if (platform == NULL) return false;
	HakiosBattery * made = OSTypeAlloc(HakiosBattery);
	if (made == NULL) return false;
	if (!made->init()) {
		made->release();
		return false;
	}
	if (b != NULL) {
		made->report(b);
	} else {
		if (!made->prepareHealthData()) {
			made->release();
			return false;
		}
		/* setPSProperty stages values. Copy them to the registry before matching. */
		made->updateStatus();
	}
	if (!made->attach(platform)) {
		made->release();
		return false;
	}
	made->setName("HakiosBattery");
	if (!made->start(platform)) {
		made->detach(platform);
		made->release();
		return false;
	}
	made->registerService();
	battery = made;
	return true;
}

void
HakiosBatteryStart(void)
{
	if (battery == NULL) {
		if (!make_battery_service(NULL)) IOLog("HakiosBattery: could not register before the first reading\n");
	} else if (battery->prepareHealthData()) {
		battery->updateStatus();
	}
}

void
HakiosBatteryReport(const void * state, unsigned size)
{
	const struct hakios_battery_state * b = (const struct hakios_battery_state *) state;

	if (size != sizeof(struct hakios_battery_state) || b->size != sizeof(struct hakios_battery_state)) {
		static bool said;

		if (!said) {
			said = true;
			IOLog("HakiosBattery: the battery's state is %u bytes, not %lu: bsd/sys/board/input.h and this file disagree\n",
			    size, sizeof(struct hakios_battery_state));
		}
		return;
	}
	if (battery != NULL) {
		battery->report(b);
		return;
	}
	if (make_battery_service(b)) {
		IOLog("HakiosBattery: the battery's power source is up: %d%%, %s\n", (b->percent_hundredths + 50) / 100,
		    b->external < 0 ? "USB supply unknown" : !b->external ? "not on a charger" :
		    b->status == 1 ? "charging" : b->status == 0 ? "charging state unknown" : "on a charger, not charging");
	}
}
