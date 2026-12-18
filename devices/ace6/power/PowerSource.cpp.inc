// SPDX-License-Identifier: MIT
// Ace6's measured gauge fields published through XNU's native power-source API.
// Charger/external-power state remains unknown: no fabricated charger properties.
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSymbol.h>
extern "C" void hakios_tl(const char *,...);
extern "C" int Ace6PowerReport(const void *,unsigned);
extern "C" int Ace6PowerInfo(unsigned *,unsigned *,unsigned *);

// The existing userland recognises this class and hands battery queries to Darwin.
class HakiosBattery : public IOPMPowerSource {
 OSDeclareDefaultStructors(HakiosBattery);
public:
 void report(const struct ace6_power_values *v);
private:
 void number(const char *key,uint32_t value);
};
OSDefineMetaClassAndStructors(HakiosBattery,IOPMPowerSource);
static HakiosBattery *ace6_power_source;
void HakiosBattery::number(const char *key,uint32_t value){
 const OSSymbol *symbol=OSSymbol::withCString(key);OSNumber *n=OSNumber::withNumber((unsigned long long)value,32);
 if(symbol&&n)setPSProperty(symbol,n);OSSafeReleaseNULL(n);OSSafeReleaseNULL(symbol);
}
void HakiosBattery::report(const struct ace6_power_values *v){
 setBatteryInstalled(true);setCurrentCapacity(v->percent);setMaxCapacity(100);
 setVoltage(v->voltage_mv);setAmperage(v->current_ma);
 number("InstantAmperage",(uint32_t)v->current_ma);number("Temperature",(uint32_t)v->temperature_hundredths);
 number("Ace6GaugeFlags",v->flags);number("Ace6SampleSequence",v->sequence);
 number("Ace6ChargerStateKnown",0);updateStatus();
}
extern "C" int Ace6PowerInfo(unsigned *percent,unsigned *maximum,unsigned *sequence){
 if(!ace6_power_source||!percent||!maximum||!sequence)return 0;
 OSNumber *p=OSDynamicCast(OSNumber,ace6_power_source->getProperty("CurrentCapacity"));
 OSNumber *m=OSDynamicCast(OSNumber,ace6_power_source->getProperty("MaxCapacity"));
 OSNumber *n=OSDynamicCast(OSNumber,ace6_power_source->getProperty("Ace6SampleSequence"));
 if(!p||!m||!n)return 0;*percent=p->unsigned32BitValue();*maximum=m->unsigned32BitValue();*sequence=n->unsigned32BitValue();
 return *percent<=100&&*maximum==100&&*sequence>0;
}
extern "C" int Ace6PowerReport(const void *state,unsigned size){
 struct ace6_power_values v;
 if(!ace6_power_decode((const struct ace6_power_sample *)state,size,&v))return 0;
 if(!ace6_power_source){
  IOService *platform=IOService::getPlatform();if(!platform)return 0;
  HakiosBattery *made=OSTypeAlloc(HakiosBattery);if(!made)return 0;
  if(!made->init()){made->release();return 0;}made->report(&v);
  if(!made->attach(platform)){made->release();return 0;}made->setName("HakiosBattery");
  if(!made->start(platform)){made->detach(platform);made->release();return 0;}
  made->registerService();ace6_power_source=made;
  hakios_tl("ACE6 POWER SOURCE REGISTERED; percent=%u max=100 seq=%u\n",v.percent,v.sequence);
 }else ace6_power_source->report(&v);
 unsigned percent=0,maximum=0,sequence=0;
 return Ace6PowerInfo(&percent,&maximum,&sequence)&&percent==v.percent&&sequence==v.sequence;
}
