/* Compare inside the declaring translation unit. No callback addresses
 * or timer arguments are retained by the producer profiler. */
#include "mk_timer.c"

bool direct_is_mach_timer(thread_call_func_t callback);

bool
direct_is_mach_timer(thread_call_func_t callback)
{
    return callback == mk_timer_expire;
}
