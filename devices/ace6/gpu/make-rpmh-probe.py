"""Generate default-off RAM-model and physical host-rail diagnostics."""
from pathlib import Path
import hashlib,json
p=Path(__file__).resolve().parents[1];r=p.parents[2]
files=[r/'references/UniXNU-Adreno830/platform/sm8750/Sm8750Rpmh.h',p/'gpu/RpmhBridge.h',p/'gpu/RpmhRamModel.h',p/'gpu/IoMapWindow.h',p/'gpu/HostRailProbe.h',p/'gpu/GxRailPlan.h']
text='#include <libkern/libkern.h>\n'
text+='\n'.join(f.read_text().replace('#pragma once','').replace('static inline ','static __attribute__((unused)) inline ') if f.suffix=='.h' else f.read_text() for f in files)
probe=(p/'gpu/XnuRpmhProbe.inc').read_text()
marker='void hakios_ace6_gpu_rpmh_init(void);'
assert probe.count(marker)==1
probe=probe.replace(marker,(p/'gpu/XnuHostRailProbe.inc').read_text()+'\n'+(p/'gpu/XnuGxRailProbe.inc').read_text()+'\n'+marker)
text+=probe
files += [p/'gpu/XnuRpmhProbe.inc',p/'gpu/XnuHostRailProbe.inc',p/'gpu/XnuGxRailProbe.inc']
out=p/'drivers/gpu/hakios.ace6_gpu_rpmh_probe.c';out.write_text(text)
report={'output':str(out.relative_to(p)),'output_sha256':hashlib.sha256(out.read_bytes()).hexdigest(),'inputs':{str(f.relative_to(r)):hashlib.sha256(f.read_bytes()).hexdigest() for f in files},'physical_rsc_mapped':True,'physical_rsc_writes':True,'default_off':True,'ram_only_mode':1,'physical_host_rail_mode':2,'host_votes':'table maximum, retained until hardware reset','no_gpu_clock_domain_firmware_or_dma':True}
(out.parent/'rpmh-probe-manifest.json').write_text(json.dumps(report,indent=2)+'\n')
print('Generated common RPMh probe; mode 1 RAM only, mode 2 physical top MX/CX retained until reset')
