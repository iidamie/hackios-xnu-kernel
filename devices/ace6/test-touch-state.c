/* SPDX-License-Identifier: MIT
 * Run the actual firmware probe against read-only anonymous fake MMIO pages.
 * The SE page is inaccessible while clocks are off, so a bad gate faults.
 */
#define _GNU_SOURCE
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
typedef uint64_t UINT64;
typedef uint32_t UINT32;
typedef uintptr_t UINTN;
typedef bool BOOLEAN;
typedef void VOID;
typedef char CHAR8;
#define STATIC static
#define CONST const
#define TRUE true
#define FALSE false
#define MAX_UINT32 UINT32_MAX
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
static unsigned complete,skipped;
static char readiness[96];
static void MemoryFence(void) { __sync_synchronize(); }
static void Line(const char *format,...)
{
    if(strstr(format,"ACE6 TOUCH STATE READ COMPLETE"))complete++;
    if(strstr(format,"SE register reads SKIPPED"))skipped++;
    if(!strcmp(format,"READINESS=%a\r\n")){
        va_list args;va_start(args,format);
        snprintf(readiness,sizeof(readiness),"%s",va_arg(args,const char *));
        va_end(args);
    } else if(!strncmp(format,"READINESS=",10)) {
        size_t n=strcspn(format+10,"\r\n");
        assert(n<sizeof(readiness));memcpy(readiness,format+10,n);readiness[n]=0;
    }
}
#include "uefi/files/ace6Pkg/Diagnostic/TouchStateProbe.inc"
static const uintptr_t pages[]={0xf130000,0xf131000,0xf132000,0xf133000,0xf1a1000,0xf1a2000,
                                0x152000,0x118000,0x123000,0xa90000};
static void put(uintptr_t address,uint32_t value) { *(uint32_t *)address=value; }
static void run_case(uint32_t vote,uint32_t se,uint32_t master,uint32_t slave,
                     bool valid_gpio,bool mux,bool accessible,uint32_t firmware,const char *expected)
{
    for(size_t i=0;i<ARRAY_SIZE(pages);i++){
        assert(!mprotect((void *)pages[i],4096,PROT_READ|PROT_WRITE));
        memset((void *)pages[i],0,4096);
    }
    for(unsigned i=0;i<6;i++){
        uint32_t pin=(uint32_t[]){48,49,50,51,161,162}[i];
        put(0xf100000+(uintptr_t)pin*4096,valid_gpio?(i<4?(mux?4:0):0):UINT32_MAX);
    }
    put(0x152008,vote);put(0x1183cc,se);put(0x123140,master);put(0x123144,slave);
    put(0xa90068,firmware);put(0xa90040,0);
    for(size_t i=0;i<ARRAY_SIZE(pages);i++)assert(!mprotect((void *)pages[i],4096,PROT_READ));
    if(!accessible)assert(!mprotect((void *)0xa90000,4096,PROT_NONE));
    complete=skipped=0;readiness[0]=0;
    TouchStateProbe();
    assert(complete==1);assert(skipped==(accessible?0:1));assert(!strcmp(readiness,expected));
}
int main(void)
{
    for(size_t i=0;i<ARRAY_SIZE(pages);i++)
        assert(mmap((void *)pages[i],4096,PROT_READ|PROT_WRITE,
                    MAP_ANONYMOUS|MAP_PRIVATE|MAP_FIXED_NOREPLACE,-1,0)==(void *)pages[i]);
    const char *closed="CLOCK_GATE_NOT_PROVEN";
    run_case(0,0,0,0,true,true,false,0,closed);
    run_case(0x04300000,0x80000000,0,0,true,true,false,0,closed);
    run_case(0x04300000,0,0x80000000,0,true,true,false,0,closed);
    run_case(0x04300000,0,0,0x80000000,true,true,false,0,closed);
    run_case(UINT32_MAX,0,0,0,true,true,false,0,closed);
    run_case(0x04300000,0,0,0,false,true,false,0,closed);
    run_case(0x04300000,0,0,0,true,true,true,0x100,"SPI_CONTROLLER_PREREQUISITES");
    run_case(0x04300000,0,0,0,true,false,true,0x100,"PINMUX_OR_SPI_FIRMWARE_NOT_READY");
    run_case(0x04300000,0,0,0,true,true,true,0,"PINMUX_OR_SPI_FIRMWARE_NOT_READY");
    puts("Actual touch-state C probe: 9 cases PASS; protected MMIO never written; gated SE never accessed.");
    return 0;
}
