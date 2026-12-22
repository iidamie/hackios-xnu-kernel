/* Actuator routing and controls adapted from iola1999's K90 audio_plugin_actuator.inc (5b3f3727b192). */

enum {
	ACTUATOR_SOURCE = 'pact',
	ACTUATOR_SOURCE_CURRENT = 'ssrc',
	ACTUATOR_SOURCE_LIST = 'ssc#',
	ACTUATOR_MUTE = 'mute',
	ACTUATOR_VOLUME_DB = 'vold',
};

static CFArrayRef actuator_accessories;
static UInt32 actuator_muted;
static Float32 actuator_db;
static Float32 actuator_gain = 1.0f;

static bool
actuator_output_scope(UInt32 scope)
{
	return scope == kAudioObjectPropertyScopeOutput || scope == kAudioObjectPropertyScopeGlobal;
}

static bool
actuator_property(const AudioObjectPropertyAddress *address, struct value *value)
{
	UInt32 word;
	switch (address->mSelector) {
	case ACTUATOR_SOURCE_CURRENT:
	case ACTUATOR_SOURCE_LIST:
		word = ACTUATOR_SOURCE;
		break;
	case ACTUATOR_MUTE:
		if (!actuator_output_scope(address->mScope)) {
			return false;
		}
		word = __atomic_load_n(&actuator_muted, __ATOMIC_RELAXED);
		break;
	case ACTUATOR_VOLUME_DB:
		if (!actuator_output_scope(address->mScope)) {
			return false;
		}
		__atomic_load(&actuator_db, &value->u.decimal, __ATOMIC_RELAXED);
		value->size = sizeof(Float32);
		return true;
	case 'clok':
	case 'cstb':
	case 'siso':
	case 'exsm':
	case 'drte':
	case 'auto':
		if (address->mScope != kAudioObjectPropertyScopeGlobal) {
			return false;
		}
		word = address->mSelector == 'clok' ? 'raww' : address->mSelector == 'cstb';
		break;
	case 'accs':
		if (address->mScope != kAudioObjectPropertyScopeGlobal || actuator_accessories == NULL) {
			return false;
		}
		value->u.string = (CFStringRef)actuator_accessories;
		value->string = true;
		value->size = sizeof(CFArrayRef);
		return true;
	default:
		return false;
	}
	value->u.words[0] = word;
	value->size = sizeof(UInt32);
	return true;
}

static bool
actuator_settable(const AudioObjectPropertyAddress *address)
{
	return address->mSelector == ACTUATOR_SOURCE_CURRENT ||
	       (actuator_output_scope(address->mScope) &&
	       (address->mSelector == ACTUATOR_MUTE || address->mSelector == ACTUATOR_VOLUME_DB));
}

static OSStatus
actuator_set(const AudioObjectPropertyAddress *address, UInt32 size, const void *data)
{
	if (size != sizeof(UInt32)) {
		return kAudioHardwareBadPropertySizeError;
	}
	switch (address->mSelector) {
	case ACTUATOR_SOURCE_CURRENT:
		return *(const UInt32 *)data == ACTUATOR_SOURCE ? 0 : kAudioHardwareIllegalOperationError;
	case ACTUATOR_MUTE:
		__atomic_store_n(&actuator_muted, *(const UInt32 *)data != 0, __ATOMIC_RELAXED);
		return 0;
	case ACTUATOR_VOLUME_DB: {
		Float32 db = *(const Float32 *)data;
		if (!isfinite(db)) {
			return kAudioHardwareIllegalOperationError;
		}
		Float32 gain = db < 0 ? powf(10.0f, db / 20.0f) : 1.0f;
		__atomic_store(&actuator_db, &db, __ATOMIC_RELAXED);
		__atomic_store(&actuator_gain, &gain, __ATOMIC_RELAXED);
		return 0;
	}
	}
	return kAudioHardwareUnknownPropertyError;
}
