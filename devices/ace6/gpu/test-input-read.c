/* SPDX-License-Identifier: MIT */
#define ACE6_GPU_INPUT_HOST 1
#include "../drivers/gpu/hakios.ace6_gpu_inputs.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t command_db[0x20000], shared_mem[0x200000];
static Sm8750CmdDb snapshot;
typedef struct { unsigned maps, unmaps, active, fail_map, reads, fail_read, phases; } Model;
static void put16(uint8_t *p, unsigned x) { p[0]=(uint8_t)x; p[1]=(uint8_t)(x>>8); }
static void put32(uint8_t *p, uint32_t x) { put16(p,x); put16(p+2,x>>16); }
static void fixtures(void)
{
    memset(command_db,0,sizeof(command_db)); memset(shared_mem,0,sizeof(shared_mem));
    put32(command_db,0x30001); put32(command_db+4,Sm8750CmdDbMagic);
    const char *arc[]={"gfx.lvl","mx.lvl","cx.lvl"};
    const char *bcm[]={"SH0","MC0","ACV","CN0"};
    for(unsigned slave=0;slave<2;slave++) {
        unsigned table=slave?128:0, data=slave?224:72, count=slave?4:3;
        uint8_t *h=command_db+8+16*slave;
        put16(h,slave?5:3);put16(h+2,table);put16(h+4,data);put16(h+6,count);put16(h+8,0x100);
        for(unsigned n=0;n<count;n++) {
            uint8_t *e=command_db+144+table+24*n,*aux=command_db+144+data+8*n;
            const char *name=slave?bcm[n]:arc[n];memcpy(e,name,strlen(name));
            put32(e+16,(slave?0x50000:0x30000)+4*n);put16(e+20,8);put16(e+22,8*n);
            if(slave) {put32(aux,1000000);put16(aux+4,4);aux[6]=1;}
            else {put16(aux,0);put16(aux+2,0x40);put16(aux+4,0x80);}
        }
    }
    uint8_t *toc=shared_mem+0x1ff000,*part=shared_mem+0x1000;
    put32(toc,0x434f5424);put32(toc+4,1);put32(toc+8,1);
    put32(toc+0x20,0x1000);put32(toc+0x24,0x9d000);
    put32(toc+0x2c,0xfffefffe);put32(toc+0x30,64);
    put32(part,0x54525024);put32(part+4,0xfffefffe);put32(part+8,0x9d000);
    put32(part+12,0x20+16+0xc0);put32(part+16,0x9d000);
    put32(part+0x20,0xa5a5u|(137u<<16));put32(part+0x24,0xc0);
    uint8_t *soc=part+0x30;put32(soc,0x10);put32(soc+4,618);put32(soc+8,0x20000);
    put32(soc+0x2c,0x24c);put32(soc+0x30,2);
}
static uintptr_t model_map(void *cookie,uint64_t pa,uint64_t bytes)
{
    Model *m=cookie;assert(!m->active);m->maps++;
    assert((pa==0x81c60000 && bytes==sizeof(command_db)) || (pa==0x81d00000 && bytes==sizeof(shared_mem)));
    if(m->fail_map==m->maps)return 0;
    m->active=pa==0x81c60000?1:2;return (uintptr_t)(m->active==1?command_db:shared_mem);
}
static void model_unmap(void *cookie,uintptr_t va,uint64_t bytes)
{
    Model *m=cookie;assert(m->active);
    assert(va==(uintptr_t)(m->active==1?command_db:shared_mem));
    assert(bytes==(m->active==1?sizeof(command_db):sizeof(shared_mem)));
    m->active=0;m->unmaps++;
}
static int model_read(void *cookie,uintptr_t va,uint32_t *value)
{
    Model *m=cookie;assert(m->active);
    uintptr_t base=(uintptr_t)(m->active==1?command_db:shared_mem);assert(va>=base);
    uintptr_t offset=va-base;assert(!(offset&3));
    if(m->active==1)assert(offset<=sizeof(command_db)-4);
    else assert((offset>=0x1000 && offset<=0x9dffc) || (offset>=0x1ff000 && offset<=0x1ffffc));
    if(++m->reads==m->fail_read)return -1;memcpy(value,(const void *)va,4);return 0;
}
static void model_phase(void *cookie,unsigned phase) { Model *m=cookie;assert(phase==++m->phases); }
static Ace6GpuInputReport run(Model *m)
{
    Ace6GpuInputReport r;const Ace6GpuInputOps ops={m,model_map,model_unmap,model_read,model_phase};
    Ace6GpuInputRun(&ops,&snapshot,&r);assert(!m->active && m->unmaps==r.unmaps && r.maps==r.unmaps);
    assert(m->phases==3);return r;
}
static unsigned return_calls, return_sequence, return_deny;
static int can_return(void) { return ++return_calls != return_deny; }
static void stop_usb(void) { return_sequence=return_sequence*10+1; }
static void stop_buttons(void) { return_sequence=return_sequence*10+2; }
static void stop_touch(void) { return_sequence=return_sequence*10+3; }
static void test_clean_return(void)
{
    const Ace6GpuInputReturnOps ops={can_return,stop_usb,stop_buttons,stop_touch};
    assert(Ace6GpuInputPrepareReturn(NULL)==3);
    for(unsigned deny=0;deny<=2;deny++) {
        return_calls=return_sequence=0;return_deny=deny;
        assert(Ace6GpuInputPrepareReturn(&ops)==(int)deny);
        assert(return_sequence==(deny==1?0:deny==2?1:123));
    }
}
int main(void)
{
    test_clean_return();
    fixtures();Model m={0};Ace6GpuInputReport r=run(&m);assert(r.passed && r.maps==2 && r.reads==m.reads);
    for(unsigned fail=1;fail<=2;fail++) {fixtures();m=(Model){.fail_map=fail};r=run(&m);assert(!r.passed && r.maps==1);}
    const unsigned failures[]={1,2,32769,32770};
    for(unsigned i=0;i<sizeof(failures)/sizeof(failures[0]);i++) {
        fixtures();m=(Model){.fail_read=failures[i]};r=run(&m);assert(!r.passed && r.io_failed);
    }
    fixtures();put32(command_db+4,0);m=(Model){0};r=run(&m);assert(!r.passed && r.copy_status==Sm8750RpmhNotFound);
    fixtures();memset(command_db+144,0,8);m=(Model){0};r=run(&m);assert(!r.passed && r.resources.failed==Sm8750RpmhResGfx);
    fixtures();put32(shared_mem+0x1034,639);m=(Model){0};r=run(&m);assert(!r.passed && r.soc_status==Sm8750SocInfoOk);
    fixtures();put32(shared_mem+0x1ff020,0xa0000);m=(Model){0};r=run(&m);assert(!r.passed && r.soc_status!=Sm8750SocInfoOk);
    fixtures();put32(shared_mem+0x1020,0);m=(Model){0};r=run(&m);assert(!r.passed && r.soc_status==Sm8750SocInfoCorrupt);
    fixtures();m=(Model){.active=2};r=(Ace6GpuInputReport){0};
    Ace6GpuInputOps ops={&m,model_map,model_unmap,model_read,model_phase};
    Ace6GpuInputReader reader={&ops,&r,(uintptr_t)shared_mem,sizeof(shared_mem),1};uint32_t value=0;
    const uint32_t denied[]={0,0xffc,0x9e000,0x100000,0x1feffc,0x200000,0xffffffff,0x1001};
    for(unsigned i=0;i<sizeof(denied)/sizeof(denied[0]);i++)assert(Ace6GpuInputRead32(&reader,denied[i],&value));
    assert(!m.reads && r.refused==8);r.reads=200000;assert(Ace6GpuInputRead32(&reader,0x1000,&value));assert(!m.reads);
    puts("PASS: GPU input read, two mapping failures, four I/O failures, malformed DB/SMEM, identity and eight denied offsets; no write API");
    return 0;
}
