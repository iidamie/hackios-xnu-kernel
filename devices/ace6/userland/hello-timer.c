/* SPDX-License-Identifier: MIT
 * Static, raw-syscall PID1 probe. No libc, dyld, firmware or block access.
 * XNU 8796.121.2 syscalls.master: select=93, gettimeofday=116.
 */
typedef unsigned long u64;
struct timeval64 { long seconds; int microseconds; int padding; };

static long call(long number, long a, long b, long c, long d, long e, long f)
{
    register long x16 __asm__("x16") = number;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    register long x4 __asm__("x4") = e;
    register long x5 __asm__("x5") = f;
    unsigned error;
    __asm__ volatile ("svc #0x80\n cset %w1, cs" : "+r"(x0), "=&r"(error) :
        "r"(x16), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory", "cc");
    return error ? -x0 : x0;
}
static unsigned length(const char *s) { unsigned n=0; while(s[n])n++; return n; }
static void put(long fd, const char *s) { call(4,fd,(long)s,length(s),0,0,0); }
static void number(long fd, u64 n)
{
    char s[24]; unsigned at=sizeof(s); s[--at]=0;
    do { s[--at]='0'+n%10; n/=10; } while(n);
    put(fd,s+at);
}
static long microtime(void)
{
    struct timeval64 tv={0,0,0};
    if(call(116,(long)&tv,0,0,0,0,0)!=0 || tv.seconds<0 ||
        tv.microseconds<0 || tv.microseconds>=1000000)return -1;
    return tv.seconds*1000000+tv.microseconds;
}
void start(void)
{
    long fd=call(5,(long)"/dev/console",2,0,0,0,0);
    if(fd<0)goto Exit;
    put(fd,"\nHello from user space on Darwin!\nI am process ");
    long pid=call(20,0,0,0,0,0,0),uid=call(24,0,0,0,0,0,0);
    number(fd,(u64)pid);put(fd,", uid ");number(fd,(u64)uid);put(fd,"\n");
    if(pid!=1 || uid!=0)goto Fail;
    long began=microtime();
    if(began<0)goto Fail;
    for(unsigned tick=1;tick<=3;tick++) {
        struct timeval64 timeout={1,0,0};
        if(call(93,0,0,0,0,(long)&timeout,0)!=0)goto Fail;
        put(fd,"ACE6 USER TIMER tick ");number(fd,tick);put(fd,"/3\n");
    }
    long ended=microtime();
    if(ended<began)goto Fail;
    put(fd,"ACE6 USER TIMER elapsed_us=");number(fd,(u64)(ended-began));put(fd,"\n");
    if(ended-began<2500000 || ended-began>15000000)goto Fail;
    put(fd,"ACE6 USER TIMER PASS; three one-second sleeps completed.\n");
    goto Exit;
Fail:
    put(fd,"ACE6 USER TIMER FAILED; inspect syscall/time progress.\n");
Exit:
    // Exiting PID1 intentionally panics and returns the collected log.
    call(1,0,0,0,0,0,0);
    for(;;) {}
}
