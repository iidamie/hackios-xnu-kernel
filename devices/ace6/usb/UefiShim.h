// SPDX-License-Identifier: MIT
// Local type/utility shim for the frozen open DWC3 implementation.
// No firmware service pointers are used after XNU entry.
#ifndef ACE6_XUSB_UEFI_SHIM_H
#define ACE6_XUSB_UEFI_SHIM_H
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
typedef uint8_t UINT8;typedef uint16_t UINT16;typedef uint32_t UINT32;typedef uint64_t UINT64;
typedef int8_t INT8;typedef int16_t INT16;typedef int32_t INT32;typedef int64_t INT64;
typedef uintptr_t UINTN;typedef intptr_t INTN;typedef uint8_t BOOLEAN;typedef char CHAR8;typedef uint16_t CHAR16;
typedef void VOID;typedef UINTN EFI_STATUS;typedef UINT64 EFI_PHYSICAL_ADDRESS;typedef VOID *EFI_HANDLE;typedef VOID EFI_SYSTEM_TABLE;
typedef struct {UINT32 Data1;UINT16 Data2,Data3;UINT8 Data4[8];} EFI_GUID;
#define IN
#define OUT
#define OPTIONAL
#define CONST const
#define STATIC static
#define EFIAPI
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define EFIERR(n) ((EFI_STATUS)(UINT64_C(1)<<63)|(n))
#define EFI_ERROR(s) (((EFI_STATUS)(s)&(UINT64_C(1)<<63))!=0)
#define EFI_SUCCESS 0
#define EFI_INVALID_PARAMETER EFIERR(2)
#define EFI_UNSUPPORTED EFIERR(3)
#define EFI_BAD_BUFFER_SIZE EFIERR(4)
#define EFI_BUFFER_TOO_SMALL EFIERR(5)
#define EFI_NOT_READY EFIERR(6)
#define EFI_DEVICE_ERROR EFIERR(7)
#define EFI_OUT_OF_RESOURCES EFIERR(9)
#define EFI_NOT_FOUND EFIERR(14)
#define EFI_ACCESS_DENIED EFIERR(15)
#define EFI_TIMEOUT EFIERR(18)
#define EFI_NOT_STARTED EFIERR(19)
#define EFI_ALREADY_STARTED EFIERR(20)
#define EFI_ABORTED EFIERR(21)
#define SIZE_1KB 1024U
#define SIZE_4KB 4096U
#define EFI_SIZE_TO_PAGES(n) (((n)+4095U)/4096U)
#define EFI_PAGES_TO_SIZE(n) ((n)*4096U)
#define ALIGN_VALUE(n,a) (((n)+(a)-1)&~((a)-1))
#ifndef MIN
#define MIN(a,b) ((a)<(b)?(a):(b))
#endif
#ifndef MAX
#define MAX(a,b) ((a)>(b)?(a):(b))
#endif
#define SIGNATURE_32(a,b,c,d) ((UINT32)(a)|((UINT32)(b)<<8)|((UINT32)(c)<<16)|((UINT32)(d)<<24))
#define CR(p,t,f,s) ((t *)((UINT8 *)(p)-offsetof(t,f)))
#define STATIC_ASSERT(c,m) _Static_assert(c,m)
#define DEBUG(...) do{}while(0)
#define ASSERT(c) do{if(!(c))xu_assert_fail(#c);}while(0)
static void xu_assert_fail(const char *message);
static void xu_fence(void);
static UINT32 xu_mmio_read(UINTN address);
static void xu_mmio_write(UINTN address,UINT32 value);
static EFI_STATUS xu_stall(UINTN us);
#define MemoryFence() xu_fence()
#define MmioRead32(a) xu_mmio_read(a)
#define MmioWrite32(a,v) xu_mmio_write(a,v)
static VOID *CopyMem(VOID *dest,CONST VOID *src,UINTN bytes){
 volatile UINT8 *d=dest;const volatile UINT8 *s=src;for(UINTN i=0;i<bytes;i++)d[i]=s[i];return dest;
}
static VOID *ZeroMem(VOID *dest,UINTN bytes){volatile UINT8 *d=dest;for(UINTN i=0;i<bytes;i++)d[i]=0;return dest;}
static INTN AsciiStrCmp(CONST CHAR8 *a,CONST CHAR8 *b){while(*a&&*a==*b){a++;b++;}return (UINT8)*a-(UINT8)*b;}
static INTN AsciiStrnCmp(CONST CHAR8 *a,CONST CHAR8 *b,UINTN n){while(n&&*a&&*a==*b){a++;b++;n--;}return n?(UINT8)*a-(UINT8)*b:0;}
static UINTN AsciiStrLen(CONST CHAR8 *a){UINTN n=0;while(a[n])n++;return n;}
static UINTN AsciiSPrint(CHAR8 *out,UINTN cap,CONST CHAR8 *format,...){va_list ap;va_start(ap,format);int n=vsnprintf(out,cap,format,ap);va_end(ap);return n<0?0:(UINTN)n;}
static UINTN StrSize(CONST CHAR16 *s){UINTN n=0;while(s[n])n++;return (n+1)*2;}
static VOID *WriteBackDataCacheRange(VOID *p,UINTN n){(void)n;xu_fence();return p;}
static VOID *WriteBackInvalidateDataCacheRange(VOID *p,UINTN n){(void)n;xu_fence();return p;}
static VOID *InvalidateDataCacheRange(VOID *p,UINTN n){(void)n;xu_fence();return p;}
static CONST struct {EFI_STATUS (*Stall)(UINTN);} xu_boot_shim={xu_stall};
#define gBS (&xu_boot_shim)
#endif
