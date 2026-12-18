/* SPDX-License-Identifier: MIT */
#pragma once
/* Thread-context cleanup for this read-only diagnostic. It owns no GPU
 * state. Future active GPU tests require their own proven GPU teardown. */
typedef struct {
    int (*can_return)(void);
    void (*usb_stop)(void);
    void (*buttons_stop)(void);
    void (*touch_stop)(void);
} Ace6GpuInputReturnOps;
static int Ace6GpuInputPrepareReturn(const Ace6GpuInputReturnOps *ops)
{
    if (!ops || !ops->can_return || !ops->usb_stop || !ops->buttons_stop || !ops->touch_stop) return 3;
    if (!ops->can_return()) return 1;
    ops->usb_stop();
    if (!ops->can_return()) return 2;
    ops->buttons_stop();
    ops->touch_stop();
    return 0;
}
