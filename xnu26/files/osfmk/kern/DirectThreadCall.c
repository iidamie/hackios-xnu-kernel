/* Compile with the matching XNU recipe so the current worker's private
 * state and its lifetime come from the same source as thread_call_invoke. */
#include "thread_call.c"

extern bool direct_is_mach_timer(thread_call_func_t callback);
extern bool direct_is_event_timer(thread_call_func_t callback);
char direct_call_source(uint64_t *started);

/* Called only on a kernel worker, outside interrupts. The call object may
 * already have been freed. Use the worker's stack snapshot exclusively. */
char
direct_call_source(uint64_t *started)
{
    if (!(thread_get_tag_internal(current_thread()) & THREAD_TAG_CALLOUT)) return 'k';
    const struct thread_call_thread_state *state = current_thread()->thc_state;
    if (!state || !state->thc_call) return 'k';
    *started = state->thc_call_start;
    if (direct_is_event_timer(state->thc_func)) return 'e';
    if (direct_is_mach_timer(state->thc_func)) return 'm';
    return 'c';
}
