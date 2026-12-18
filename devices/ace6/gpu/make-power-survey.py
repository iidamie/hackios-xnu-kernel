"""Package a read-only RSC/GCC/conditionally GPUCC survey."""
from pathlib import Path
import hashlib,json,re
p=Path(__file__).resolve().parents[1];w=p.parents[2]
power=w/'references/UniXNU-Adreno830/platform/sm8750/Sm8750GpuPower.c'
text=power.read_text()
for name,value in [('GccGpuCfgAhb',0x71004),('GccClockVote',0x52000),('CxBcr',0x907c),('CxGdscr',0x9080),('CxCfgGdscr',0x9084),('CxGdsHwCtrl',0x9094),('GmuBcr',0x9314),('GmuRcg',0x9318),('HubRcg',0x93ec),('AhbCbcr',0x90bc)]:
 assert int(re.search(r'\b'+name+r'\s*=\s*(0x[0-9a-f]+|\d+)',text)[1],0)==value,name
files=[p/'gpu/generated/Ace6GpuInputs.h',p/'gpu/PowerSurvey.h',p/'gpu/IoMapWindow.h',p/'gpu/XnuPowerSurvey.inc']
out=p/'drivers/gpu/hakios.ace6_gpu_power_survey.c'
out.write_text('#include <libkern/libkern.h>\n'+'\n'.join(f.read_text().replace('#pragma once','').replace('static inline ','static __attribute__((unused)) inline ') if f.suffix=='.h' else f.read_text() for f in files))
report={'output':str(out.relative_to(p)),'output_sha256':hashlib.sha256(out.read_bytes()).hexdigest(),
 'inputs':{str(f.relative_to(w)):hashlib.sha256(f.read_bytes()).hexdigest() for f in files+[power]},
 'physical_reads':True,'writes_exposed':False,'gpu_core_gmu_execution_smmu_regs_accessed':False,'gpucc_requires_inherited_ahb_enable':True,'clk_off_is_observation_only':True}
(out.parent/'power-survey-manifest.json').write_text(json.dumps(report,indent=2)+'\n')
print('Generated read-only RSC/GCC/GPUCC survey with native-page allocation/release bookkeeping')
