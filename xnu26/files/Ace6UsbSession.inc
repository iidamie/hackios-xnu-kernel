/* SPDX-License-Identifier: MIT */
/* The USB worker owns the controller and DMA buffers across cable sessions.
 * End each confirmed detached session before accepting a new host address. */
static void
xu_reset_session(void)
{
    ace6_ipa_receive_aborted();
    Configured = RxPending = TxPending = BlobValid = FALSE;
    RuntimeStopReplyPending = FALSE;
    Speed = UsbBusSpeedHigh;
    Phase = Command;
    Total = Received = BlobBytes = UploadAt = 0;
    TxBytes = 0;
}

static bool
xu_session_start(void)
{
    xu_reset_session();
    EFI_STATUS status = Usb->StartController(Usb);
    hakios_say("ace6-usb: StartController=%llx\n", (unsigned long long)status);
    if (EFI_ERROR(status)) return false;
    status = Usb->ConfigureEnableEndpoints(Usb, &Device);
    hakios_say("ace6-usb: ConfigureEndpoints=%llx\n", (unsigned long long)status);
    return !EFI_ERROR(status);
}

/* The USB31 core can hold DEVCTRLHLT low while an event is unacknowledged.
 * During teardown the worker owns the event buffer and discards session events
 * instead of dispatching them to handlers that can start more transfers. */
static bool
xu_halt_session(void)
{
    uint32_t ctl = xu_core_read(DWC3_DCTL);
    if (ctl == UINT32_MAX) return false;
    xu_core_write(DWC3_DCTL, ctl & ~DWC3_DCTL_RUN_STOP);
    for (unsigned i = 0; i < 1000; i++) {
        uint32_t count = xu_core_read(DWC3_GEVNTCOUNT(0));
        uint32_t sts = xu_core_read(DWC3_DSTS);
        if (count == UINT32_MAX || sts == UINT32_MAX) return false;
        count &= DWC3_GEVNTCOUNT_MASK;
        if (count > DWC3_EVENT_BUFFER_SIZE) return false;
        if (count != 0) {
            xu_core_write(DWC3_GEVNTCOUNT(0), count);
        } else if (sts & DWC3_DSTS_DEVCTRLHLT) {
            return true;
        }
        xu_stall(1000);
    }
    return false;
}

static bool
xu_session_stop(void)
{
    DWC3_DEV *dev = &xu_static_device;
    hakios_say("ace6-usb: stopping device session ep0=%u\n", (unsigned)dev->Ep0State);
    xu_reset_session();

    for (unsigned i = 0; i < dev->NumPhysicalEps; i++) {
        DWC3_ENDPOINT *ep = &dev->Endpoints[i];
        if (!ep->Enabled || !ep->TransferStarted ||
            (i <= DWC3_EP0_IN && dev->Ep0State != Ace6XnuDwc3Ep0StateData)) {
            continue;
        }
        uint32_t cmd = DWC3_DEPCMD_ENDTRANSFER | DWC3_DEPCMD_HIPRI_FORCERM |
            DWC3_DEPCMD_CMDIOC | DWC3_DEPCMD_PARAM(ep->ResourceIndex);
        EFI_STATUS status = Ace6XnuDwc3SendEpCommand(dev, i, cmd, 0, 0, 0, NULL);
        if (EFI_ERROR(status)) {
            hakios_say("ace6-usb: detach ENDTRANSFER ep=%u status=%llx\n",
                i, (unsigned long long)status);
            return false;
        }
        ep->TransferStarted = FALSE;
        ep->ResourceIndex = 0;
    }
    if (!ace6_usb_wrapper_session(xu_platform_read, xu_platform_write, false)) {
        hakios_say("ace6-usb: detach VBUS readback failed\n");
        return false;
    }
    if (!xu_halt_session()) {
        hakios_say("ace6-usb: detach halt failed dctl=%#x dsts=%#x events=%#x\n",
            xu_core_read(DWC3_DCTL), xu_core_read(DWC3_DSTS),
            xu_core_read(DWC3_GEVNTCOUNT(0)));
        return false;
    }

    Ace6XnuDwc3CoreExit(dev);
    dev->Started = FALSE;
    dev->MessageHead = dev->MessageTail = 0;
    if (!xu_controller_quiet()) return false;
    hakios_say("ace6-usb: device session detached\n");
    return true;
}

static bool
xu_session_sync(int32_t present)
{
    if (present == 0 && xu_static_device.Started) return xu_session_stop();
    if (present == 1 && !xu_static_device.Started) return xu_session_start();
    /* Missing/expired telemetry is not a confirmed detach. */
    return true;
}
