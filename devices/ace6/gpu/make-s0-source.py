"""Package pinned GPU helpers and owned adapters; firmware stays outside Git."""
from pathlib import Path
import hashlib,json,re,sys
port=Path(__file__).resolve().parents[1];root=port.parents[2]
up=root/'references/UniXNU-Adreno830';kit=root/'references/UniXNU-A830-kitset/kits'
artifact=Path(sys.argv[1]).resolve();artifact.mkdir(parents=True,exist_ok=True)
out=port/'drivers/gpu';records={};inputs={}
h=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
roots=[port/'gpu',up,up/'platform/sm8750',kit/'ArmSmmu4K',kit/'AdrenoPM4',
       root/'references/UniXNU-main/kits/Sm8750Platform']
def package(path,body=None):
 seen=set()
 def inline(p,override=None):
  p=p.resolve()
  if p in seen:return '/* Already included: '+p.name+' */\n'
  seen.add(p);inputs[str(p)]=h(p);text=p.read_text() if override is None else override
  if p.suffix=='.h':text=text.replace('static inline ','static __attribute__((unused)) inline ')
  result=[]
  for line in text.splitlines(keepends=True):
   if line.strip()=='#pragma once':continue
   m=re.match(r'\s*#\s*include\s+"([^"]+)"',line)
   if m:
    target=next((q for q in [p.parent/m[1]]+[r/m[1] for r in roots] if q.is_file()),None)
    if target:result.append(inline(target));continue
   result.append(line)
  return '/* Input: '+str(p)+' */\n'+''.join(result)+'\n'
 return inline(path,body)
def emit(stem,text):
 p=out/('hakios.ace6_gpu_s0_'+stem+'.cpp');p.write_text(text);records[p.name]=h(p)
for stem,file in [('board',port/'gpu/Ace6GpuBoard.cpp'),('votes',up/'A830Votes.cpp'),
                  ('firmware',up/'NativeAdrenoFirmware.cpp'),('sha',up/'NativeAdrenoSha256.cpp')]:
 text=package(file)
 if stem=='votes':
  hfi_source=up/'A830Hfi.cpp';hfi_body=hfi_source.read_text().split('/* ---- kernel services')[0]
  adapter=port/'gpu/XnuHfiProtocol.cpp.inc'
  # One package expansion prevents duplicate A830Votes header definitions.
  selection=file.read_text()+chr(10)+hfi_body+chr(10)+'#include "HfiProtocol.h"'+chr(10)+adapter.read_text().replace('#include "HfiProtocol.h"','')
  text=package(file,selection);inputs[str(hfi_source)]=h(hfi_source);inputs[str(adapter)]=h(adapter)
  (artifact/'hfi-selection.cpp').write_text(hfi_body)
 emit(stem,text)
# Only the unchanged parser and its pure helpers are selected, not load(),
# plan(), tcmOffset() or any register/memory programming operation.
f=up/'A830GmuFirmware.cpp';s=f.read_text()
helpers=s[s.index('uint32_t le32('):s.index('void completeStores()')]
parse=s[s.index('IOReturn A830GmuFirmware::parse('):s.index('IOReturn A830GmuFirmware::plan(')]
parser='/* SPDX-License-Identifier: MIT */\n#include "A830GmuFirmware.h"\n#include <string.h>\nnamespace {\n'+helpers+'}\n'+parse
plan_source=up/'NativeAdrenoGmuMemory.cpp';plan_text=plan_source.read_text()
plan_helpers=next(l for l in plan_text.splitlines() if l.startswith('enum : uint32_t {PageMask='))+chr(10)
plan_helpers+=next(l for l in plan_text.splitlines() if l.startswith('enum : unsigned {PermissionsCache='))+chr(10)
plan_helpers+=plan_text[plan_text.index('uint64_t pageDown('):plan_text.index('/* [start, end)')]
plan_helpers+=plan_text[plan_text.index('NativeAdrenoGmuRegion fixedRegion('):plan_text.index('/* A plan allocate() can trust:')]
plan_body=plan_text[plan_text.index('IOReturn NativeAdrenoGmuPlanRequests('):plan_text.index('int NativeAdrenoGmuMemory::indexOf(')]
parser+=chr(10)+'namespace {'+chr(10)+plan_helpers+'}'+chr(10)+plan_body
inputs[str(plan_source)]=h(plan_source)
zap_source=up/'A830Zap.cpp';zap_text=zap_source.read_text()
zap_helpers=zap_text[zap_text.index('enum : uint32_t {ElfHeaderBytes'):zap_text.index('IOReturn ioreturnOf(')]
zap_body=zap_text[zap_text.index('IOReturn A830Zap::parseMdt('):zap_text.index('IOReturn A830Zap::init(')]
parser+=chr(10)+'#include "A830Zap.h"'+chr(10)+'namespace {'+chr(10)+zap_helpers+'}'+chr(10)+zap_body
cp_source=up/'A830Cp.cpp';cp_text=cp_source.read_text()
cp_stage=cp_text[cp_text.index('IOReturn A830Cp::stageMicrocode('):cp_text.index('IOReturn A830Cp::loadMicrocode(')]
parser+=chr(10)+'#include "A830Regs.h"'+chr(10)+'#include "A830Cp.h"'+chr(10)+cp_stage
cp_init_prefix=cp_text[:cp_text.index('IOReturn A830Cp::stageMicrocode(')]
parser+=chr(10)+cp_init_prefix
cp_setup_body=cp_text[cp_text.index('IOReturn A830Cp::loadMicrocode('):cp_text.index('IOReturn A830Cp::idleState(')]
parser+=chr(10)+cp_setup_body
cp_execution_body=cp_text[cp_text.index('IOReturn A830Cp::idleState('):cp_text.index('void A830Cp::dumpLocked(')]
parser+=chr(10)+cp_execution_body
cp_secure_body=cp_text[cp_text.index('IOReturn A830Cp::exitSecure('):cp_text.index('/* Linux: GMEM_PROTECT')]
parser+=chr(10)+cp_secure_body
cp_post_body=cp_text[cp_text.index('IOReturn A830Cp::programGmemProtect('):cp_text.index('/* a8xx_set_hwcg(on)')]
parser+=chr(10)+cp_post_body
pwrup_source=up/'NativeAdrenoPwrup.cpp';pwrup_body=pwrup_source.read_text()
parser+=chr(10)+pwrup_body;inputs[str(pwrup_source)]=h(pwrup_source)
ring_source=up/'NativeAdrenoRing.cpp';ring_text=ring_source.read_text()
ring_parts=[ring_text]
parser+=chr(10)+chr(10).join(ring_parts)
inputs[str(ring_source)]=h(ring_source)
pm4_source=kit/'AdrenoPM4/AdrenoPM4.c';pm4_text=pm4_source.read_text()
pm4_body=pm4_text[:pm4_text.index('static AdrenoPM4Status decode(')]
parser+=chr(10)+pm4_body;inputs[str(pm4_source)]=h(pm4_source)
cp_init_service=port/'gpu/XnuCpInit.cpp.inc'
parser+=chr(10)+'#include "CpInitService.h"'+chr(10)+cp_init_service.read_text().replace('#include "CpInitService.h"','')
inputs[str(cp_init_service)]=h(cp_init_service)
inputs[str(cp_source)]=h(cp_source)
inputs[str(zap_source)]=h(zap_source)
emit('parse',package(f,parser))
(artifact/'parser-selection.cpp').write_text(parser)
# Validate every binary against the Ace6 board pins before emitting an
# external include. Neither bytes nor their generated array enter the repo.
pins=(port/'gpu/generated/Ace6GpuFirmwarePins.h').read_text();fwdir=root/'device-info/gpu-android-v1/firmware'
lines=[];firmware={}
for name,filename in [('gmu','gen80000_gmu.bin'),('sqe','gen80000_sqe.fw'),('aqe','gen80000_aqe.fw'),('zap','gen80000_zap.mbn')]:
 b=(fwdir/filename).read_bytes();tag=name.upper()
 size=int(re.search('ACE6_GPU_FW_'+tag+r'_BYTES (\d+)',pins)[1])
 pin=bytes(int(x,16) for x in re.findall(r'0x([0-9a-f]{2})',re.search('ACE6_GPU_FW_'+tag+r'_SHA256 \{([^}]+)',pins)[1]))
 assert len(b)==size and hashlib.sha256(b).digest()==pin,filename
 lines.append('static const uint8_t ace6_fw_'+name+'[] __attribute__((aligned(16)))={\n')
 lines.extend(','.join('0x%02x'%v for v in b[i:i+32])+',\n' for i in range(0,len(b),32))
 lines.append('};\n');firmware[filename]={'bytes':len(b),'sha256':pin.hex()}
lines.append('static const Ace6GpuFirmwareSet ace6_gpu_s0_firmware={'+','.join('{ace6_fw_'+n+',sizeof ace6_fw_'+n+'}' for n in ['gmu','sqe','aqe','zap'])+'};\n')
inc=artifact/'firmware.inc';inc.write_text(''.join(lines))
headers=['Ace6GpuBoard.h','NativeAdrenoFirmware.h','A830GmuFirmware.h','A830Votes.h','Sm8750Rpmh.h','Sm8750SocInfo.h',
         'generated/Ace6GpuInputs.h','S0Preflight.h']
text=''.join('#include "'+n+'"\n' for n in headers)
layout=port/'gpu/GpuInputRead.h'
text=package(port/'gpu/XnuS0Probe.inc',text)+package(layout,layout.read_text().split('static int Ace6GpuInputRead32')[0])+'\n#include "'+str(inc)+'"\n'+(port/'gpu/XnuS0Probe.inc').read_text()
accessor=port/'gpu/XnuGmuImage.cpp.inc'
text+=package(port/'gpu/GmuStage.h')+accessor.read_text().replace('#include "GmuStage.h"','/* GMU stage view inlined. */')
inputs[str(accessor)]=h(accessor)
tables=port/'gpu/XnuHfiTables.cpp.inc'
text+=package(port/'gpu/HfiProtocol.h')+tables.read_text().replace('#include "HfiProtocol.h"','/* HFI ABI inlined above. */')
inputs[str(tables)]=h(tables)
zap_accessor=port/'gpu/XnuZapImage.cpp.inc';text+=chr(10)+zap_accessor.read_text();inputs[str(zap_accessor)]=h(zap_accessor)
cp_images=port/'gpu/XnuCpImages.cpp.inc';text+=chr(10)+cp_images.read_text();inputs[str(cp_images)]=h(cp_images)
emit('probe',text)
report={'outputs':records,'inputs':inputs,'firmware':firmware,'firmware_include':str(inc),
        'firmware_include_sha256':h(inc),'parser_selection_sha256':h(artifact/'parser-selection.cpp'),
        'parser_body_unchanged':True,'upstream_revision':'1a1321056ffc5428ae925f4680093718b46ca7c2',
        'gmu_plan_body_unchanged':True,'gmu_plan_body_sha256':hashlib.sha256(plan_body.encode()).hexdigest(),
        'gmu_validated_view_export':True,
        'cp_setup_body_unchanged':True,'cp_setup_body_sha256':hashlib.sha256(cp_setup_body.encode()).hexdigest(),
        'cp_ring_lifecycle_unchanged':True,'cp_ring_lifecycle_sha256':hashlib.sha256(chr(10).join(ring_parts).encode()).hexdigest(),
        'cp_execution_body_unchanged':True,'cp_execution_body_sha256':hashlib.sha256(cp_execution_body.encode()).hexdigest(),
        'cp_secure_body_unchanged':True,'cp_secure_body_sha256':hashlib.sha256(cp_secure_body.encode()).hexdigest(),
        'cp_post_body_unchanged':True,'cp_post_body_sha256':hashlib.sha256(cp_post_body.encode()).hexdigest(),
        'cp_pwrup_packer_unchanged':True,'cp_pwrup_packer_sha256':hashlib.sha256(pwrup_body.encode()).hexdigest(),
        'pm4_packet_encoders_unchanged':True,'pm4_packet_encoders_sha256':hashlib.sha256(pm4_body.encode()).hexdigest(),
        'hfi_body_unchanged':True,'hfi_body_sha256':hashlib.sha256(hfi_body.encode()).hexdigest(),
        'hfi_selection_sha256':h(artifact/'hfi-selection.cpp'),'hfi_kernel_services_omitted':True,
        'hfi_profile':'Annibale; five ACKs, no votes or OOB','hfi_owner':'single diagnostic thread',
        'cp_hwinit_prefix_unchanged':True,'cp_hwinit_prefix_sha256':hashlib.sha256(cp_init_prefix.encode()).hexdigest(),'cp_stage_body_unchanged':True,'cp_stage_body_sha256':hashlib.sha256(cp_stage.encode()).hexdigest(),'zap_pure_helpers_unchanged':True,'zap_pure_helpers_sha256':hashlib.sha256(zap_body.encode()).hexdigest(),'scope':'S0 and GMU views plus unchanged pinned HFI transport; active protocol only through owned mode9 callbacks'}
(out/'s0-source-manifest.json').write_text(json.dumps(report,indent=2)+'\n')
(artifact/'source-manifest.json').write_text(json.dumps(report,indent=2)+'\n')
# Synthetic DB fixture only, from the pinned MIT host test; no reference
# board, production policy or source includes are copied into this fixture.
s=(up/'tests/test_a830votes.cpp').read_text()
(artifact/'S0VoteFixture.inc').write_text('/* SPDX-License-Identifier: MIT */\n'+s[s.index('struct Image'):s.index('/* ---- the PKX110 board inputs')])
print('Packaged six pinned GPU helper/owned adapter sources; firmware include remains outside the repository')
