"""Run actual initializer bodies with host thread/boot-argument stubs.

Worker hardware code is deliberately not executed. This regression catches
the former cpus!=1 no-op while preserving feature-off and thread-failure paths.
"""
from pathlib import Path
import subprocess,tempfile
p=Path(__file__).resolve().parent
targets=[('input/XnuS3910.inc','hakios_ace6_s3910_init'),('input/XnuButtons.inc','hakios_ace6_buttons_init'),('usb/XnuUsb.inc','hakios_ace6_usb_init')]
functions=[]
for file,name in targets:
 s=(p/file).read_text();begin=s.index('void '+name+'(');at=s.index('{',begin);depth=1;end=at+1
 while depth:
  depth+=(s[end]=='{')-(s[end]=='}');end+=1
 functions.append(s[begin:end])
prefix=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef void *thread_t;
#define KERN_SUCCESS 0
static unsigned cpus,starts[3],deallocs,enabled[3],fail_start,cpus_reads;
static void ace6_thread(void){} static void ab_thread(void){} static void xu_thread(void){}
static int PE_parse_boot_argn(const char *name,void *out,unsigned bytes){
 assert(bytes==sizeof(uint32_t));
 uint32_t value;
 if(!strcmp(name,"cpus")){value=cpus;cpus_reads++;}
 else if(!strcmp(name,"touchscreen"))value=enabled[0];
 else if(!strcmp(name,"buttons"))value=enabled[1];
 else {assert(!strcmp(name,"ace6_usb"));value=enabled[2];}
 memcpy(out,&value,sizeof(value));return 1;
}
static void hakios_tl(const char *fmt,...){(void)fmt;}
static int kernel_thread_start(void (*worker)(void),void *arg,thread_t *out){
 assert(arg==NULL);unsigned i=worker==ace6_thread?0:worker==ab_thread?1:2;
 assert(i<2||worker==xu_thread);starts[i]++;*out=(void *)(uintptr_t)0x1234;return fail_start?1:KERN_SUCCESS;
}
static void thread_deallocate(thread_t thread){assert(thread==(void *)(uintptr_t)0x1234);deallocs++;}
'''
main=r'''
static void reset(void){memset(starts,0,sizeof(starts));deallocs=cpus_reads=0;enabled[0]=enabled[1]=enabled[2]=1;fail_start=0;}
static void run(void){hakios_ace6_s3910_init();hakios_ace6_buttons_init();hakios_ace6_usb_init();}
int main(void){
 const unsigned counts[]={0,1,2,4,6,8,64,0xffffffffU};
 for(unsigned n=0;n<sizeof(counts)/sizeof(counts[0]);n++){
  reset();cpus=counts[n];run();assert(starts[0]==1&&starts[1]==1&&starts[2]==1&&deallocs==3&&cpus_reads==0);
 }
 for(unsigned i=0;i<3;i++){
  reset();enabled[i]=0;run();assert(starts[i]==0&&deallocs==2);
  for(unsigned j=0;j<3;j++)if(j!=i)assert(starts[j]==1);
 }
 reset();fail_start=1;run();assert(starts[0]==1&&starts[1]==1&&starts[2]==1&&deallocs==0);
 puts("Actual runtime initializers PASS: CPU-count independent, feature-disable and thread-failure paths; ASan/UBSan");
 return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='ace6-init-test-') as d:
 source=Path(d)/'initializers.c';binary=Path(d)/'initializers';source.write_text(prefix+'\n'.join(functions)+main)
 subprocess.run(['clang','-std=c11','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-g',str(source),'-o',str(binary)],check=True)
 r=subprocess.run([str(binary)],text=True,capture_output=True,check=True);assert not r.stderr,r.stderr;print(r.stdout.strip())
