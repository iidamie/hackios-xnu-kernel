/* The kqueue timer callback is local to kern_event.c. */
#include "kern_event.c"

bool direct_is_event_timer(thread_call_func_t callback);

bool
direct_is_event_timer(thread_call_func_t callback)
{
    return callback == filt_timerexpire;
}
