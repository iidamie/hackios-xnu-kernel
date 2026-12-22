/*
 * MiniIOMobileFramebuffer: a stand-in for Apple's display driver family, as seen by
 * IOMobileFramebuffer.framework (and through it by CoreAnimation's window server).
 * Protocol selectors and swap layout were worked out from iOS 16.5; unimplemented selectors log once.
 */

#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/c++/OSCollectionIterator.h>
#include <kern/thread_call.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <sys/proc.h>

extern "C" {
#include <console/video_console.h>
extern struct vc_info vinfo;            /* the boot framebuffer, as the text console knows it */
}

#include <IOKit/IOBufferMemoryDescriptor.h>

#include "MiniDrivers.h"
#include "MiniIOSurface.h"
#include "MiniFramebufferScale.h"
#include "MiniFramebufferSwap.h"
#include "MiniFramebufferIsland.h"

static inline uint64_t
micros(uint64_t absolute)
{
	uint64_t ns;

	absolutetime_to_nanoseconds(absolute, &ns);
	return ns / 1000;
}

static TUNABLE(uint32_t, gDirectDelivery, "ace6_fb_delivery", 0);
#include "DirectPanelClear.inc"
#include "MiniFramebufferFlip.inc"

extern "C" void annibale_tl(const char * format, ...) __printflike(1, 2);
extern "C" void direct_stats(const char * format, ...) __printflike(1, 2);
extern "C" int cpu_number(void);
extern "C" void annibale_touch_display_power(bool on);  /* bsd/dev/annibale/annibale_goodix.c */
extern "C" void direct_gpu_display_wake(uint64_t at);
extern "C" uint32_t annibale_frames_shown;        /* (bsd/sys/annibale_input.h) */

/* IOConnectCallMethod selectors of the framebuffer user client (iOS 16.5) */
enum {
	kFBMethodGetLayerDefaultSurface = 3,
	kFBMethodSwapBegin              = 4,
	kFBMethodSwapEnd                = 5,
	kFBMethodSwapWait               = 6,
	kFBMethodGetID                  = 7,
	kFBMethodGetDisplaySize         = 8,
	kFBMethodRequestPowerChange     = 12,
	kFBMethodIsMainDisplay          = 18,
	kFBMethodSwapSignal             = 20,
	kFBMethodGetDigitalOutState     = 25,
	kFBMethodGetDotPitch            = 28,
	kFBMethodGetDisplayArea         = 29,
	kFBMethodSwapCancel             = 52,
	kFBMethodGetColorRemapMode      = 57,
	kFBMethodNotifications          = 72,
	kFBMethodChangeFrameInfo        = 73,
	kFBMethodSupportedFrameInfo     = 74,
	kFBMethodGetCurrentAbsoluteTime = 77,
	kFBMethodSetBlock               = 78,
	kFBMethodGetBlock               = 79,
	kFBMethodSwapCancelAll          = 81,
	kFBMethodGetProtectionOptions   = 82,
	kFBMethodSetDisplayType         = 88,
};

#define kFBNotifyVSync          5
#define kFBNotifyTypes          8
#define kFBRefreshHz            60                      /* unless boot-arg fb_hz says otherwise */

#define FRAME_TIMES             64                      /* milliseconds told apart between two frames */
#define FRAME_PAUSE             90                      /* from so many on, nothing was moving: not a slow frame */
#define SWAP_GPU_MS             500                     /* abandon an unfinished source, never sample it */

#define FOURCC(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))

static uint64_t gFBLogged[2];           /* selectors already reported */
static uint8_t  gFBCalls[128];          /* how many calls of each selector were traced */
static uint64_t gFBVSyncTicks, gFBVSyncNotifications, gFBVSyncMissed;

/* MobileGestalt needs a matching width, height and pixel density to select a screen class.
 * Defaults retain the D22 display. fbwidth/fbheight/fbpitch select another profile;
 * fbpitch=0 retains density scaling for the existing reduced-resolution modes. */
#define kFBDefaultWidth         1125
#define kFBDefaultHeight        2436
#define kFBDotsPerInch          458

static TUNABLE(uint32_t, gFBWidth, "fbwidth", kFBDefaultWidth);
static TUNABLE(uint32_t, gFBHeight, "fbheight", kFBDefaultHeight);
static TUNABLE(uint32_t, gFBPitch, "fbpitch", 0);
/*
 * Boot-arg fbscale=2: the same 375 x 812 points drawn at two pixels a point instead of three.
 * Everything that is drawn is drawn by the processor, and this is 2.25 times fewer pixels to
 * draw; the picture is then enlarged to the panel and is that much less sharp.
 */
#define kFBPointsWide           375
#define kFBPointsHigh           812
#define kFBDefaultScale         3
static TUNABLE(uint32_t, gFBScale, "fbscale", 0);
/* Boot-arg fbtrace=N: log the first N calls of every selector (default 3). */
static TUNABLE(uint32_t, gFBTrace, "fbtrace", 3);

/*
 * A recording of the screen, for a machine one cannot look at while it runs (the phone is
 * reached only through the boot loader, before and after the kernel).
 * Boot-args rec_secs=N [rec_start=S] [rec_mb=M]: from S seconds after the first frame, for N
 * seconds, every frame that is shown is also kept -- one pixel of every REC_STEP in each
 * direction, three bytes a pixel -- in a piece of memory of M megabytes (default 480, which
 * is 520 frames) that is left in place when the kernel returns to the loader. The loader
 * hands it to the host ("xl recording"), where tools/recording.py makes a video of it.
 *
 *   struct rec_header, then per frame: struct rec_frame, width * height pixels (R, G, B)
 *
 * Boot-arg rec_ring=1: when the memory is full the recording does not stop but goes on over its
 * oldest frames, so that what it holds at the end is the last of the run: for something that
 * happens once in a long session, the run is ended right after it (five fingers) and the frames
 * before it are there. The header ("RWREC003") says where the oldest frame is (frames are all
 * the same size, one after the other) and when the recording began, in the kernel's time, for the
 * frames to be matched with what the window server's per-frame lines (glframes=1,
 * userland/src/eagl.c) say. rec_step=N (2 to 8, default 3) keeps one pixel of every N instead of 3:
 * N = 4 holds 1.8 times as many frames, 6 four times. The memory is taken from the system's for the
 * whole run: 640 MB of it under a long session of applications had iOS killing processes for
 * memory, SpringBoard and the window server among them (two respring in one run); 256 did not.
 */
static TUNABLE(uint32_t, gRecSeconds, "rec_secs", 0);
static TUNABLE(uint32_t, gRecStart, "rec_start", 0);
static TUNABLE(uint32_t, gRecMegabytes, "rec_mb", 480);
static TUNABLE(uint32_t, gRecRing, "rec_ring", 0);
static TUNABLE(uint32_t, gRecStep, "rec_step", 3);
static TUNABLE(uint32_t, gDiff, "fb_diff", 0);
/*
 * Boot-arg fb_filter=0: the picture is scaled to the panel nearest neighbour, as it once was. The
 * iPhone's 1125 x 2436 on this panel's 1080 x 2400 is 45 columns and 36 rows fewer: nearest
 * neighbour leaves out every 25th column and every 67th row, and where one of them goes through a
 * letter or a slanting line, that is a step in it or a stroke a pixel thinner -- text and lines a
 * little crooked, here and there and never in the same places twice. By default every pixel of the
 * panel is worked out from the four of the picture around where it falls (bilinear). fb_filter=2:
 * nearest neighbour while frames come, bilinear once they stop (MiniFramebufferPacing.inc).
 */
static TUNABLE(uint32_t, gFilter, "fb_filter", 1);
static TUNABLE(uint32_t, gRefreshHz, "fb_hz", kFBRefreshHz);
static TUNABLE(uint32_t, gOnTheBeat, "fb_beat", 1);
/*
 * Boot-arg fb_threads=N (1 to 8): so many processors scale a frame onto the panel together (see
 * drawRows()). Three by default: a frame is in the panel's memory 3 ms after its turn instead of 9
 * to 10 (the phone, 15 October; fb_threads=1 is how it was).
 */
static TUNABLE(uint32_t, gThreads, "fb_threads", 3);
static TUNABLE(uint32_t, gRows, "fb_rows", 1);           /* draw only the rows that changed: see dirtyBand() */
#define SWAP_QUEUE              2                       /* maximum ring entries, selected by fb_queue */
/* A saturated queue replaces an unstarted frame. At depth one, a latest-frame mailbox
 * keeps SwapEnd from sleeping while the only ring entry is in progress. */
static TUNABLE(uint32_t, gQueue, "fb_queue", 2);
static inline unsigned
swapQueue(void)
{
	return gQueue >= 1 && gQueue <= SWAP_QUEUE ? gQueue : 1;
}
/* tl: s/v give swap times in microseconds; tl: l gives the observed CTL_FLUSH and frame count. */
static TUNABLE(uint32_t, gTouchLat, "touch_lat", 0);
#if defined(ACE6_FULL_PERFORMANCE)
extern "C" void direct_schedule_sample(uint32_t swap, bool submit, uint32_t hz);
#endif
static inline uint32_t
refreshHz(void)
{
	return gRefreshHz >= 1 && gRefreshHz <= 240 ? gRefreshHz : kFBRefreshHz;
}
static inline uint32_t
recStep(void)
{
	return gRecStep >= 2 && gRecStep <= 8 ? gRecStep : 3;
}
#define REC_STEP        recStep()

struct rec_header {
	char     magic[8];              /* "RWREC003" */
	uint32_t width, height;
	uint32_t frames;
	uint32_t oldest;                /* the place of the oldest frame (rec_ring; 0 until the memory has once been full) */
	uint64_t began;                 /* when the first frame was recorded, in nanoseconds of the kernel's time */
};
struct rec_frame {
	uint64_t nanoseconds;           /* since the first frame of the recording */
};

extern "C" uint64_t loader_recording[3];        /* { physical address, bytes, kernel address }: osfmk/arm64/loader_return.c */

static uint32_t
swapWord(const uint8_t * swap, unsigned offset)
{
	uint32_t value;

	memcpy(&value, swap + offset, sizeof(value));
	return value;
}

#include "MiniFramebufferLayers.inc"

/*
 * A sparse probe of a surface's pixels: some sixty machine words spread evenly over the rows.
 * Batch 8's black windows are zero in every pixel of the full panel, status bar included, so a
 * probe this sparse settles what only a full scan could prove -- which is what it is for: a hint
 * of the presenter log, cheap enough to take on every frame, not a proof about every pixel.
 */
static bool
surfacePixelsZero(MiniIOSurface * s)
{
	size_t rows = s->info.height, rowBytes = s->info.bytesPerRow, width = s->info.width;

	if (rows == 0 || width == 0 || rowBytes == 0) {
		return false;
	}
	size_t span = (rows - 1) * rowBytes + width * 4;
	size_t count = span / 8;

	if (count == 0) {
		return false;
	}
	size_t step = count / 64 + 1;
	const uint8_t * base = s->pixels();

	for (size_t i = 0; i < count; i += step) {
		uint64_t word;

		memcpy(&word, base + i * 8, sizeof(word));
		if (word != 0) {
			return false;
		}
	}
	return true;
}

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */

struct RowJob;
struct YuvJob;
struct RowTiming {
	enum Path { Unmeasured, Native, Video, Rgb, Hybrid, PathCount } path;
	uint32_t stagedBytes, dpuPixels, cpuPixels;
	bool matchedPitch, insetVideo;
	const char *mode;
	uint64_t dirty, draw;
	uint32_t band;
	uint64_t presenter, helper, top;        /* (helper mode) each thread's share, the presenter's rows to the island's bottom */
	uint32_t presenterCpu, helperCpu, topRows, clockMhz;
	uint32_t presenterPieces, helperPieces, totalPieces;
};

class IOMobileFramebuffer : public IOService
{
	OSDeclareDefaultStructors(IOMobileFramebuffer);

public:
	IOLock *        fLock;
	uint8_t *       fBase;                  /* where frames are drawn: the boot framebuffer, or the buffer off screen (fb_flip) */
	uint32_t        fPanelWidth, fPanelHeight, fRowBytes;
	uint32_t        fWidth, fHeight;        /* the display as user space sees it */
	MiniIOSurface * fDefaultSurface;
	uint32_t        fSwapID;
	uint32_t        fSwapsShown;
	uint32_t        fLayersShown;           /* which layers the last swap had a surface in */
	bool            fGraphics;              /* the text console has been told to stop */
	/*
	 * A frame goes to the panel when the GPU is done with it: a thread waits for that and copies
	 * it there. A swap keeps its place in the ring until its pixels are copied. SwapEnd never
	 * sleeps on a full ring. It replaces only a not-yet-started frame, with every queued layer's
	 * pixel backing reserved until its last source read. A writer recycling that backing waits
	 * on that surface alone.
	 */
	IOLock *        fSwapLock;              /* protects queue contents, indices and timestamps */
	struct SwapTiming {
		uint64_t lockStart, locked, queued, consumed;
		unsigned occupied, replacements;
	} fSwapTiming[SWAP_QUEUE];
	uint8_t         fSwap[SWAP_QUEUE][SWAP_SIZE];   /* the swaps on their way to the panel (fb_queue), from fSwapFirst on */
	MiniIOSurface * fSwapSurfaces[SWAP_QUEUE][SWAP_LAYERS]; /* ... their surfaces, held from SwapEnd on: their maker may let go of them */
	unsigned        fSwapFirst, fSwapsWaiting;
	uint8_t         fSwapPending[SWAP_SIZE];       /* latest frame at depth one, promoted when the current entry completes */
	MiniIOSurface * fSwapPendingSurfaces[SWAP_LAYERS];
	struct SwapTiming fSwapPendingTiming;
	bool            fSwapPendingValid;
	/*
	 * ... and not whenever the GPU happens to be done, but on a beat of the refresh rate
	 * (boot-arg fb_beat=0: at once): frames then follow each other at an even pace whatever
	 * each took to draw, as long as there is one for every beat. The beat is this driver's own.
	 * (CoreAnimation does not go by the refresh notifications of this driver -- it never asks
	 * for them -- but by a clock of its own at the rate it reads here; and where the panel's
	 * scan is nobody can read: the display block's register clock is off.) It starts with a
	 * frame that comes later than a beat and a half after the one before -- the first after a
	 * pause, or every one of a renderer that does not keep up, the software one: such a frame
	 * is shown at once, a beat would only make it later still -- and gives way by an eighth of
	 * what a frame is early or late, so that frames are ready some six milliseconds before
	 * their beat: neither a slow one nor a quick one then lands on the wrong side of it.
	 */
	uint64_t        fBeat;                  /* the beat the last frame was shown on */
	uint64_t        fReady;                 /* when the last frame was ready to be shown */
	uint32_t        fStatOnBeat;            /* frames that waited for a refresh, and for how long together */
	uint64_t        fStatBeatWait;
	uint32_t        fStatSurfaces[8];       /* the first different surfaces the bottom layer was given */
	uint32_t        fStatQueueFull, fStatCoalesced, fStatLost; /* full queue arrivals, replaced queued frames, and lost frames */
	uint64_t        fSwapTime;              /* when the last swap was handed over */
	uint32_t        fStatSwapsLate;         /* swaps that came more than a refresh and a quarter after the one before (and no pause) */
	uint64_t        fStatWaiting;           /* how long frames waited for the GPU here */
	/* how the display is doing: frames and time spent drawing them here since fStatSince */
	uint32_t        fStatFrames;
	struct {
		uint32_t frames, partial, matched, inset;
		uint64_t bytes, dpu, cpu;
	} fStage[RowTiming::PathCount];
	uint64_t        fStatSince, fStatDrawing;
	/* ... and how evenly: hardware refresh intervals when available, copy-begin intervals otherwise */
	uint64_t        fLastFrame;
	uint32_t        fLastFrameRefresh;
	bool            fTraceNextPowerLatch;  /* first observed latch after a power request, under fLock */
	bool            fPowerOffRequested;    /* under fLock */
	uint64_t        fGpuWakeStarted;       /* under fLock, until the first resumed latch */
	thread_call_t   fScreenOffCall;
	uint64_t        fScreenOffLimit;
	uint64_t        fScreenOffDeadline;    /* under fLock */
	uint32_t        fFrameTimes[FRAME_TIMES + 1], fFramePauses, fFrameLongest;
	/* boot-arg fb_diff=1: which pixels of the panel each frame changed (it costs: the panel's memory is slow to read) */
	bool            fDiff;
	uint64_t        fDiffPixels;
	uint32_t        fDiffLeft, fDiffTop, fDiffRight, fDiffBottom;
	/* dirtyBand(): a hash of every source row of the frame before, and what that frame was */
	uint64_t *      fRowHash;
	uint32_t *      fRowChanged;
	uint32_t        fRowHashSize, fRowHashRows;
	uint32_t        fRowSeq, fAllChangedSeq, fBufferSeq[3];
	int32_t         fRowHashGeometry[10];
	uint64_t        fBandAt;                /* when the frame before came; frames in a row that changed whole, frames unhashed since */
	uint32_t        fWholeFrames, fUnhashed, fStatUnhashed, fLastChangedRows;
	uint32_t        fSourceTl;
	bool            fSingleLayer;           /* this frame is one surface, in the bottom layer */
	uint32_t        fStatUnchanged;         /* frames with no row changed, not drawn */
	uint64_t        fStatBandRows;          /* panel rows drawn */
	uint64_t        fStatChangedRows;       /* source rows that actually changed (not the first..last span) */
	int32_t         fStatRowsFrom, fStatRowsTo;     /* the source rows that changed, first and last */
	/* the screen recording, if one was asked for */
	uint32_t *      fColumn;                /* drawLayer(): source column for every panel column */
	uint16_t *      fColumnWeight;          /* ... with fb_filter: how much of the column after it, of 256 */
	int32_t         fColumnGeometry[5];
	bool            fColumnValid;
	uint32_t *      fBlendRow;              /* ... and a row of the picture blended from two (fBlendRowSize pixels) */
	uint32_t        fBlendRowSize;
	IOBufferMemoryDescriptor * fRecDesc;
	uint8_t *       fRecBase;
	uint64_t        fRecSize, fRecUsed;
	uint64_t        fFirstFrame, fRecFirst; /* when the first frame was shown, and the first recorded */
	uint64_t        fRecDurationNs, fRecStartDelayNs;
	bool            fRecDone;
	bool            fRecWrapped;            /* (rec_ring) the memory has been full once: frames go over the oldest */
	bool            fRecScanout;
	bool            fGPUStopSaid;           /* show(): swaps stopped going on the panel once the GPU stopped */
	/*
	 * kern.annibale.rec_stream (MiniFramebufferRecord.inc): at most this many frames a second, over the
	 * oldest without end, each one flushed for the host to read while the kernel runs; 0 when off.
	 */
	uint32_t        fRecStreamFps;
	uint64_t        fRecLastAt;             /* mach time of the newest frame recorded */
	bool            fRecHeld;               /* a frame was shown too soon after it and not recorded */
	thread_call_t   fRecTail;               /* records the panel once a held frame stays the last */
	uint32_t *      fRecRow;                /* one panel row read from the scanout buffer at once */
	int32_t         fLastBy0, fLastBy1;
	uint32_t        fLastBufSeqBefore, fLastBufSeqAfter;
	bool            fLastAllDirty;
	/* fb_filter=2 (MiniFramebufferPacing.inc): drawing the frame again filtered; a layer of this frame drawn unfiltered */
	bool            fSettling, fDrewNearest;
	uint32_t        fStatSettled;           /* frames drawn again filtered, and how long that took together */
	uint64_t        fStatSettleTime;
	uint64_t        fZeroSwapSilentUntil;   /* show(): a zero-swap line was written, nothing more of it until then */
	struct fb_island_mask fIsland, fIslandCopy;     /* the resting island on the panel; on the copy fb_dpu_scale scales */
	bool            fIslandFresh;           /* the island's rows drawn this frame by other than drawRows(), not black yet */
	void islandMask(struct fb_island_mask * m, uint32_t gw, uint32_t gh);
	bool islandCovers(int32_t x0, int32_t y0, int32_t x1, int32_t y1);
	void islandPanel(void);

	virtual bool start(IOService * provider) APPLE_KEXT_OVERRIDE;
	/* CoreBrightness's IOMFBBrightnessLevel goes to the backlight; anything else is refused, as without this */
	virtual IOReturn
	setProperties(OSObject * properties) APPLE_KEXT_OVERRIDE
	{
		return MiniAppleARMBacklightFramebufferProperties(properties);
	}
	void publishModes(void);
	MiniIOSurface * defaultSurface(void);
	IOReturn present(const uint8_t * swap, MiniFramebufferLayer *layers);
	bool show(const uint8_t * swap, MiniIOSurface ** surfaces);
	void noteLatch(uint64_t frame_when);
	void flipWatchdog(void);
	static void screenOff(thread_call_param_t self, thread_call_param_t unused);
	void finishSwapLocked();
	void failDisplaySwap(uint32_t swap_id);
	void presenter(void);
	static void presenterMain(void * self, wait_result_t result);
	void settle(const uint8_t * swap, MiniIOSurface ** surfaces);
	void reportFrameTimes(void);
	void drawLayer(MiniIOSurface * s, const int32_t * src, const int32_t * dst, RowTiming * timing = NULL);
	bool drawYuvLayer(MiniIOSurface * s, const int32_t * src, const int32_t * dst,
	    bool clearBg, MiniIOSurface *overlay, RowTiming *timing, bool canMix);
	void drawYuvJob(YuvJob &video, bool mixed, RowTiming *timing);
	void compositeLayerOver(MiniIOSurface * s, const int32_t * src, const int32_t * dst);
	bool drawRgbLayers(const uint8_t *swap, MiniIOSurface **surfaces, uint32_t layers, RowTiming *timing);
	void showLayers(const uint8_t * swap, MiniIOSurface ** surfaces, uint32_t set, bool report,
	    uint32_t * layersOut, MiniIOSurface ** recordedOut, bool * clearedBlackOut, RowTiming * timing,
	    bool canMix = false, YuvJob *staged = nullptr);
	bool drawDpuScaled(MiniIOSurface * s, int32_t sx, int32_t sy, int32_t sw, int32_t sh, int32_t px0, int32_t py0, int32_t px1, int32_t py1, RowTiming * timing);
	void copyDpuRows(const RowJob * job, int32_t y, int32_t end);
	void runHelperRows(struct RowJob * job, uint32_t * blendRow);
	void drawShare(RowJob * job, unsigned share, unsigned shares, uint32_t * blendRow, uint32_t * islandRow);
	void drawRows(const struct RowJob * job, int32_t y0, int32_t y1, uint32_t * blendRow, uint32_t * islandRow);
	void hashRows(struct RowJob * job, unsigned share, unsigned shares);
	bool dirtyBand(struct RowJob * job);
	static void helperMain(void * self, wait_result_t result);
	/* the scaling shared out (fb_threads): fThreads drawers, the presenter and fThreads - 1 helpers */
	unsigned        fThreads;
	IOLock *        fHelperLock;
	struct RowJob * fHelperJob;
	uint64_t        fHelperGeneration;
	unsigned        fHelpersBusy, fHelpersStarted;
	bool            fPresenterWaiting;      /* protected by fHelperLock */
	uint32_t *      fHelperBlend[7];
	uint32_t *      fIslandRow[8];          /* a panel row per drawer (0 the presenter) for the island's rows: drawRows() */
	bool ensureRecBuffer(uint32_t wantMB);
	void resetRecHeader(uint64_t durationNs, uint64_t startDelayNs, bool scanout);
	uint64_t recBytes(void) const;
	void flushRecCache(void);
	void recordFrame(const uint8_t * swap, MiniIOSurface * s, bool clearedBlack, bool drewPanel, uint64_t now);
	void recordScanout(uint8_t * to, uint32_t width, uint32_t height);
	static void recTailMain(thread_call_param_t self, thread_call_param_t unused);
};

OSDefineMetaClassAndStructors(IOMobileFramebuffer, IOService);

#include "MiniFramebufferPacing.inc"
static TUNABLE(uint32_t, gDirectCapture, "ace6_direct_capture", 0);
static uint64_t directCaptureAtUs;
struct DesktopSurfaceStamp { uint64_t generation, token; uint32_t pid; };
#include "DesktopFrameCapture26.inc"
#include "MiniFramebufferRecord.inc"

/*
 * The modes of the display, the way CoreAnimation reads them (the properties TimingElements
 * and ColorElements; without a mode it draws nothing). One timing, the panel's size at
 * 60 Hz (boot-arg fb_hz=N: at N), with one colour mode, 8-bit RGB. The identifiers are what "the current mode"
 * (block 0x40) answers with.
 */
#define kFBTimingID     1
#define kFBColorID      1

void
IOMobileFramebuffer::publishModes(void)
{
	OSDictionary * timing = OSDictionary::withCapacity(8);
	OSDictionary * horizontal = OSDictionary::withCapacity(4);
	OSDictionary * vertical = OSDictionary::withCapacity(4);
	OSDictionary * color = OSDictionary::withCapacity(8);
	OSArray * timings = OSArray::withCapacity(1);
	OSArray * colors = OSArray::withCapacity(1);
	const uint32_t rate = refreshHz() << 16;                /* 16.16 fixed point */

	if (timing == NULL || horizontal == NULL || vertical == NULL || color == NULL || timings == NULL || colors == NULL) {
		return;
	}
	setNumber(color, "ID", kFBColorID);
	setNumber(color, "PixelEncoding", 0);                   /* RGB 4:4:4 */
	setNumber(color, "Depth", 8);
	setNumber(color, "Colorimetry", 1);
	setNumber(color, "EOTF", 1);
	setNumber(color, "DynamicRange", 0);
	setNumber(color, "Score", 1);
	color->setObject("IsVirtual", kOSBooleanFalse);
	colors->setObject(color);

	setNumber(horizontal, "Active", fWidth);
	setNumber(horizontal, "Total", fWidth);
	setNumber(horizontal, "SyncRate", rate);
	setNumber(horizontal, "PreciseSyncRate", rate);
	setNumber(vertical, "Active", fHeight);
	setNumber(vertical, "Total", fHeight);
	setNumber(vertical, "SyncRate", rate);
	setNumber(vertical, "PreciseSyncRate", rate);
	setNumber(timing, "ID", kFBTimingID);
	setNumber(timing, "Score", 1);
	timing->setObject("IsVirtual", kOSBooleanFalse);
	timing->setObject("IsOverscanned", kOSBooleanFalse);
	timing->setObject("HorizontalAttributes", horizontal);
	timing->setObject("VerticalAttributes", vertical);
	timing->setObject("ColorModes", colors);
	timings->setObject(timing);

	setProperty("TimingElements", timings);
	setProperty("ColorElements", colors);
	publish_refresh(this);
	OSSafeReleaseNULL(timings);
	OSSafeReleaseNULL(colors);
	OSSafeReleaseNULL(timing);
	OSSafeReleaseNULL(horizontal);
	OSSafeReleaseNULL(vertical);
	OSSafeReleaseNULL(color);
}

bool
IOMobileFramebuffer::start(IOService * provider)
{
	thread_t thread;

	if (!IOService::start(provider)) {
		return false;
	}
	if (vinfo.v_baseaddr == 0 || vinfo.v_width == 0 || vinfo.v_height == 0 || vinfo.v_depth != 32) {
		IOLog("MiniIOMobileFramebuffer: no usable boot framebuffer (%ux%u, depth %u)\n", vinfo.v_width, vinfo.v_height,
		    vinfo.v_depth);
		return false;
	}
	fLock = IOLockAlloc();
    if (gDirectCapture) __atomic_store_n(&desktopCaptureLock, IOLockAlloc(), __ATOMIC_RELEASE);
	fSwapLock = IOLockAlloc();
	if (gFBIdleProbe == 3) {
		fScreenOffCall = thread_call_allocate(screenOff, this);
	}
	fSourceTl = gFlip == 4 ? 1 : 0;
	PE_parse_boot_argn("fb_src_tl", &fSourceTl, sizeof(fSourceTl));
	if (panel_thread_start(&IOMobileFramebuffer::presenterMain, this, &thread) != KERN_SUCCESS) {
		IOLog("MiniIOMobileFramebuffer: no thread to put frames on the panel with\n");
		return false;
	}
	thread_set_thread_name(thread, "frames to the panel");
	thread_deallocate(thread);
	fThreads = gThreads >= 1 && gThreads <= 8 ? gThreads : 1;
	fHelperLock = IOLockAlloc();
	for (unsigned i = 0; i + 1 < fThreads; i++) {
		if (panel_thread_start(&IOMobileFramebuffer::helperMain, this, &thread) != KERN_SUCCESS) {
			fThreads = i + 1;
			break;
		}
		thread_set_thread_name(thread, "frames to the panel: a helper");
		thread_deallocate(thread);
	}
	fBase = (uint8_t *) vinfo.v_baseaddr;
	fPanelWidth = vinfo.v_width;
	fPanelHeight = vinfo.v_height;
	fRowBytes = vinfo.v_rowbytes;
	flip_start(vinfo.v_physaddr, fBase, fRowBytes * fPanelHeight, fPanelHeight,
	    !gRows && !gDiff && gFilter != 2 && fPanelWidth == 1272);
	fWidth = gFBWidth ? gFBWidth : fPanelWidth;
	fHeight = gFBHeight ? gFBHeight : fPanelHeight;
	if (gFBScale != 0 && gFBScale != kFBDefaultScale) {
		static const char * const places[][2] = { { "/chosen", "display-scale" }, { "/product", "artwork-scale-factor" } };
		uint32_t scale = gFBScale;

		fWidth = kFBPointsWide * scale;
		fHeight = kFBPointsHigh * scale;
		/* what the loader's device tree says about the scale is where MobileGestalt has it from */
		for (unsigned i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
			IORegistryEntry * node = IORegistryEntry::fromPath(places[i][0], gIODTPlane);

			if (node != NULL) {
				node->setProperty(places[i][1], &scale, sizeof(scale));
				node->release();
			}
		}
	}
	fColumn = IONewZero(uint32_t, fPanelWidth);
	fColumnWeight = IONewZero(uint16_t, fPanelWidth);
	islandMask(&fIsland, fPanelWidth, fPanelHeight);
	IOLog("MiniIOMobileFramebuffer: resting island black on the panel at %d,%d, %dx%d\n", fIsland.x0, fIsland.y0, fIsland.w,
	    fIsland.h);
	fDiff = gDiff != 0;
	fDiffLeft = fDiffTop = ~0u;
	fStatRowsFrom = fStatRowsTo = -1;
	fStatChangedRows = 0;
	direct_stats("MiniIOMobileFramebuffer: display %ux%u on a panel of %ux%u (%u bytes per row)\n", fWidth, fHeight,
	    fPanelWidth, fPanelHeight, fRowBytes);

	gFBInstance = this;
	if (gRecSeconds != 0) {
		if (ensureRecBuffer(gRecMegabytes)) {
			struct rec_header * header = (struct rec_header *) fRecBase;

			resetRecHeader((uint64_t) gRecSeconds * NSEC_PER_SEC, (uint64_t) gRecStart * NSEC_PER_SEC,
			    gRecScanout != 0);
			IOLog("MiniIOMobileFramebuffer: recording %u s of the screen at %ux%u from second %u, into %llu MB at %#llx%s\n",
			    gRecSeconds, header->width, header->height, gRecStart, fRecSize >> 20, loader_recording[0],
			    gRecRing ? ", the last of it kept (rec_ring)" : "");
		} else {
			IOLog("MiniIOMobileFramebuffer: no memory for a recording of %u MB\n", gRecMegabytes);
		}
	} else if (ensureRecBuffer(96)) {
		fRecDone = true;
		fRecDurationNs = 0;
		IOLog("MiniIOMobileFramebuffer: reserved %llu MB runtime recording buffer at %#llx\n",
		    fRecSize >> 20, loader_recording[0]);
	}

	setProperty(kIOUserClientClassKey, "IOMobileFramebufferUserClient");
	/* for who draws with the GPU (userland/src/eagl.c): a frame need not be waited for before it is handed over */
	setProperty("AnnibaleWaitsForGPU", kOSBooleanTrue);
	publishModes();
	setName("disp0");
	registerService();
	return true;
}

MiniIOSurface *
IOMobileFramebuffer::defaultSurface(void)
{
	IOLockLock(fLock);
	if (fDefaultSurface == NULL) {
		fDefaultSurface = MiniIOSurfaceCreateSimple(fWidth, fHeight, FOURCC('B', 'G', 'R', 'A'));
	}
	IOLockUnlock(fLock);
	return fDefaultSurface;
}

#include "MiniFramebufferRows.inc"
#include "MiniFramebufferYuv.inc"

/*
 * How evenly the frames of the last seconds came: how many followed the one before within the
 * time of one refresh at 120, 60, 40 and 30 a second, and the times half and 95 in 100 of them
 * stayed under. With the lock held.
 */
void
IOMobileFramebuffer::reportFrameTimes(void)
{
	static const uint32_t limits[] = { 10, 18, 26, 35, FRAME_TIMES + 1 };
	uint32_t within[sizeof(limits) / sizeof(limits[0])] = { 0 }, total = 0, sum = 0, half = 0, most = 0;

	for (uint32_t ms = 0; ms <= FRAME_TIMES; ms++) {
		for (uint32_t i = 0; i < sizeof(limits) / sizeof(limits[0]); i++) {
			if (ms < limits[i]) {
				within[i] += fFrameTimes[ms];
				break;
			}
		}
		total += fFrameTimes[ms];
	}
	for (uint32_t ms = 0; ms <= FRAME_TIMES && total != 0; ms++) {
		sum += fFrameTimes[ms];
		if (half == 0 && 2 * sum >= total) {
			half = ms + 1;
		}
		if (most == 0 && 100 * sum >= 95 * total) {
			most = ms + 1;
		}
	}
	if (total != 0) {
		IOLog("MiniIOMobileFramebuffer: from one frame to the next: %u times under 10 ms, %u under 18, %u under 26, %u under 35, "
		    "%u longer (the longest %u ms); half under %u ms, 95 in 100 under %u ms; %u pauses\n", within[0], within[1],
		    within[2], within[3], within[4], fFrameLongest, half, most, fFramePauses);
	}
	bzero(fFrameTimes, sizeof(fFrameTimes));
	fFramePauses = fFrameLongest = 0;
}

/* SwapEnd hands off the latest complete frame without sleeping on a full queue. */
IOReturn
IOMobileFramebuffer::present(const uint8_t * swap, MiniFramebufferLayer *layers)
{
	uint64_t now = mach_absolute_time(), period, pause;

	/* (a frame that is late on the panel was late here already, or it was not: for telling whose it is) */
	nanoseconds_to_absolutetime(NSEC_PER_SEC / refreshHz() * 5 / 4, &period);
	nanoseconds_to_absolutetime(FRAME_PAUSE * NSEC_PER_MSEC, &pause);
	if (gTouchLat) {
		char who[24] = "?";

		proc_selfname(who, sizeof(who));
		annibale_tl("tl: s %u %d %llu %s at %llu\n", swapWord(swap, SWAP_ID),
		    proc_pid(current_proc()), (unsigned long long)thread_tid(current_thread()), who, micros(now));
#if defined(ACE6_FULL_PERFORMANCE)
		direct_schedule_sample(swapWord(swap, SWAP_ID), true, refreshHz());
#endif
	}
	uint64_t lockStart = gTouchLat ? mach_absolute_time() : 0;
	IOLockLock(fSwapLock);
	uint64_t locked = gTouchLat ? mach_absolute_time() : 0;
	fStatSwapsLate += fSwapTime != 0 && now - fSwapTime > period && now - fSwapTime < pause;
	fSwapTime = now;
	bool full = fSwapsWaiting >= swapQueue();
	/* Only the newest unstarted frame is replaceable. At depth one keep
	 * a mailbox because the presenter may already own the ring head. */
	bool mailbox = full && fSwapsWaiting == 1;
	unsigned slot = (fSwapFirst + fSwapsWaiting - (full ? 1 : 0)) % SWAP_QUEUE;
	uint8_t *destination = mailbox ? fSwapPending : fSwap[slot];
	MiniIOSurface **owners = mailbox ? fSwapPendingSurfaces : fSwapSurfaces[slot];
	/* Resolve directly in an empty slot. Preserve a queued request until
	 * the replacement has acquired every layer from its private snapshot. */
	bool releaseReplaced = full && (!mailbox || fSwapPendingValid);
	uint8_t replacement[SWAP_SIZE];
	uint8_t *incoming = releaseReplaced ? replacement : destination;
	MiniIOSurface *incomingSurfaces[SWAP_LAYERS] = {};
	memcpy(incoming, swap, SWAP_SIZE);
	if (!resolveSwapLayers(layers, incoming, incomingSurfaces)) {
		IOLockUnlock(fSwapLock);
		return kIOReturnBadArgument;
	}
	fStatQueueFull += full;
	reserveDisplayReads(incomingSurfaces);
	MiniIOSurface *replacedSurfaces[SWAP_LAYERS] = {};
	if (releaseReplaced) {
		memcpy(destination, incoming, SWAP_SIZE);
		memcpy(replacedSurfaces, owners, sizeof(replacedSurfaces));
		fStatCoalesced++;
	}
	memcpy(owners, incomingSurfaces, sizeof(incomingSurfaces));
	if (gTouchLat) {
		SwapTiming &timing = mailbox ? fSwapPendingTiming : fSwapTiming[slot];
		/* The ring includes the presenting head. At depth one a full
		 * ring can accept a mailbox entry before replacing any swap. */
		unsigned replacements = releaseReplaced ? timing.replacements + 1 : 0;
		timing = { lockStart, locked, mach_absolute_time(), 0, fSwapsWaiting, replacements };
	}
	if (mailbox) fSwapPendingValid = true;
	if (!full) {
		fSwapsWaiting++;
		/* The presenter sleeps under this lock only while the ring is empty. */
		if (fSwapsWaiting == 1) IOLockWakeup(fSwapLock, fSwap, true);
	}
	IOLockUnlock(fSwapLock);
	if (releaseReplaced) {
		releaseDisplayReads(replacedSurfaces);
		drop_surfaces(replacedSurfaces);
	}
	return kIOReturnSuccess;
}

void
IOMobileFramebuffer::finishSwapLocked()
{
	fSwapFirst = (fSwapFirst + 1) % SWAP_QUEUE;
	fSwapsWaiting--;
	if (fSwapPendingValid) {
		unsigned slot = (fSwapFirst + fSwapsWaiting) % SWAP_QUEUE;
		memcpy(fSwap[slot], fSwapPending, sizeof(fSwapPending));
		memcpy(fSwapSurfaces[slot], fSwapPendingSurfaces, sizeof(fSwapPendingSurfaces));
		if (gTouchLat) fSwapTiming[slot] = fSwapPendingTiming;
		bzero(fSwapPendingSurfaces, sizeof(fSwapPendingSurfaces));
		fSwapPendingValid = false;
		fSwapsWaiting++;
	}
}

/*
 * A latch as the panel took it, once: the frame-timing books and, under touch_lat, the line that
 * is the only report of a flip's being taken. Called from show() with its copy's start and from
 * flipWatchdog() with now, under fLock either way; without a flip engine the caller's time
 * stands in for a frame's.
 */
void
IOMobileFramebuffer::noteLatch(uint64_t frame_when)
{
	uint64_t latched = 0, nanos;
	uint32_t latch_swap = 0, latch_frame = 0;
	bool has_latch = flip_latch(&latch_swap, &latched, &latch_frame);
	if (has_latch) observePanelEdge(latch_frame);

	if (has_latch || !flip.ready) {
		uint64_t frame_at = has_latch ? latched : frame_when;

		if (fLastFrame != 0) {
			uint32_t refreshes = has_latch ? latch_frame - fLastFrameRefresh : 0;
			bool counted = fLastFrameRefresh != 0 && refreshes > 0 && refreshes <= 240;

			if (counted) {
				nanos = (uint64_t) refreshes * NSEC_PER_SEC / refreshHz();
			} else {
				absolutetime_to_nanoseconds(frame_at - fLastFrame, &nanos);
			}
			nanos /= NSEC_PER_MSEC;
			if (nanos >= FRAME_PAUSE) {
				fFramePauses++;
			} else {
				fFrameTimes[nanos < FRAME_TIMES ? nanos : FRAME_TIMES]++;
				fFrameLongest = nanos > fFrameLongest ? (uint32_t) nanos : fFrameLongest;
			}
		}
		fLastFrame = frame_at;
		fLastFrameRefresh = has_latch ? latch_frame : 0;
	}
	if (has_latch && fGpuWakeStarted != 0 && latched >= fGpuWakeStarted) {
		fGpuWakeStarted = 0;
		direct_gpu_display_wake(0);
	}
	if (gTouchLat && has_latch && gFlip == 4) {
		static unsigned previousMix;
		unsigned mode = !dpuMix.active ? 0 : dpuMix.current.rgb ? 2 : 1;
		if (previousMix != mode || latch_swap == 1 || latch_swap == 120) {
			previousMix = mode;
			/* Read back the live geometry on transitions. Initialisation can precede
			 * the first USB snapshot by more than the console ring retains. */
			uint32_t ctl = FLIP_CTL(flip.ctl);
			annibale_tl("fb dpu: mix=%u fetch=%#x active=%#x mixers=%#x swap=%u mixed=%u pipes=%#x ctl=%u at=%llu\n",
			    (unsigned)dpuMix.capable, flip_rd(ctl + FLIP_CTL_FETCH_ACTIVE), flip_rd(ctl + MIX_PIPE_ACTIVE),
			    flip_rd(ctl + DIM_CTL_LAYER_ACTIVE), latch_swap, (unsigned)dpuMix.active, flip.pipes, flip.ctl, micros(latched));
			for (unsigned p = 0; p < 2; p++) {
				uint32_t vig = FLIP_MDP + flipPipe[p].base, lm = FLIP_LM(p);
				annibale_tl("fb vig%u: size=%x xy=%x out=%x at=%x offset=%u pitch=%x fmt=%x unpack=%x op=%x q=%x csc=%x\n",
				    p, flip_rd(vig), flip_rd(vig + 8), flip_rd(vig + 12), flip_rd(vig + 16), flip.offset[p],
				    flip_rd(vig + FLIP_SSPP_YSTRIDE0), flip_rd(vig + FLIP_SSPP_SRC_FORMAT),
				    flip_rd(vig + FLIP_SSPP_SRC_UNPACK_PATTERN), flip_rd(vig + FLIP_SSPP_OP_MODE),
				    flip_rd(vig + FLIP_QSEED3_OFFSET + FLIP_QSEED3_OP_MODE), flip_rd(vig + MIX_CSC));
				uint32_t dma = mix_dma(p);
				annibale_tl("fb dma%u: size=%x xy=%x out=%x at=%x pitch=%x fmt=%x unpack=%x op=%x\n",
				    p, flip_rd(dma + FLIP_SSPP_SRC_SIZE), flip_rd(dma + FLIP_SSPP_SRC_XY),
				    flip_rd(dma + FLIP_SSPP_OUT_SIZE), flip_rd(dma + FLIP_SSPP_OUT_XY),
				    flip_rd(dma + FLIP_SSPP_YSTRIDE0), flip_rd(dma + FLIP_SSPP_SRC_FORMAT),
				    flip_rd(dma + FLIP_SSPP_SRC_UNPACK_PATTERN), flip_rd(dma + FLIP_SSPP_OP_MODE));
				annibale_tl("fb lm%u: op=%x size=%x bg=%x border=%x,%x multi=%x,%x excl=%x,%x\n", p,
				    flip_rd(lm), flip_rd(lm + 4), flip_rd(lm + DIM_LM_BG_SRC_SEL), flip_rd(lm + 0x1c), flip_rd(lm + 0x20),
				    flip_rd(vig + 0x170), flip_rd(mix_dma(p) + 0x170), flip_rd(vig + 0x40), flip_rd(mix_dma(p) + 0x40));
				for (unsigned i = 0; i < DIM_LM_STAGES; i++) {
					uint32_t stage = lm + DIM_LM_STAGE(i), sel = flip_rd(stage + DIM_STAGE_SRC_SEL);
					if (sel == 0xc0c0) continue;
					annibale_tl("fb lm%u stage=%u src=%x op=%x alpha=%x next=%x\n", p, i, sel,
					    flip_rd(stage), flip_rd(stage + DIM_STAGE_CONST_ALPHA), i + 1 < DIM_LM_STAGES ? flip_rd(stage + 0x30) : 0);
				}
			}
		}
	}
	if (gTouchLat && has_latch) {
		annibale_tl("tl: l %u at %llu frame %u source ctl_flush\n", latch_swap,
		    (unsigned long long)micros(latched), latch_frame);
	}
	if (has_latch && fTraceNextPowerLatch) {
		fTraceNextPowerLatch = false;
		annibale_tl("fb power: latch swap=%u frame=%u at=%llu us\n", latch_swap, latch_frame, micros(latched));
	}
}

void
IOMobileFramebuffer::failDisplaySwap(uint32_t swap_id)
{
	/* fLock held. With fb_queue=1 the current swap fills the queue.
	 * Retrying here would prevent both SwapEnd and the idle watchdog
	 * from making progress. Keep the pending hardware update intact. */
	bool refresh_failed = __atomic_load_n(&flip.probe_auto, __ATOMIC_ACQUIRE) != 0;
	if (refresh_failed) {
		annibale_tl("fb dpu: swap %u lost resuming refresh\n", swap_id);
	} else {
		annibale_tl("fb dpu: swap %u lost waiting for %u\n", swap_id, flip.pending_swap);
	}
	IOLockUnlock(fLock);
	IOLockLock(fSwapLock);
	fStatLost++;
	finishSwapLocked();
	IOLockUnlock(fSwapLock);
	if (!refresh_failed) flipWatchdog();
}

/* A swap's surfaces onto the panel, once the GPU is done with them. */
bool
IOMobileFramebuffer::show(const uint8_t * swap, MiniIOSurface ** surfaces)
{
	uint32_t set = swapWord(swap, SWAP_LAYERS_SET);
	uint64_t began = mach_absolute_time(), nanos, ready, copy_began, drawn, source_begin, source_end;
	uint32_t layers = 0;
	MiniIOSurface * recorded = NULL;
	bool report, cleared_black = false, drew_panel, source_tl = gTouchLat && fSourceTl;
	uint32_t swap_id = swapWord(swap, SWAP_ID);
	/* The presenter owns this slot up to finishSwapLocked. */
	SwapTiming timing = gTouchLat ? fSwapTiming[fSwapFirst] : SwapTiming{};

	/* A completed CTL update need not wait for the next GPU fence to
	 * be observed. Never block the GPU path to collect this sample. */
	if (flip.pending && IOLockTryLock(fLock)) {
		if (flip_retire(0)) noteLatch(began);
		IOLockUnlock(fLock);
	}

	uint64_t checkStarted = gTouchLat ? mach_absolute_time() : 0;
	for (unsigned layer = 0; layer < SWAP_LAYERS; layer++) {
		MiniIOSurface *s = surfaces[layer];
		if (s && !MiniIOSurfaceDrawn(s, SWAP_GPU_MS, true, swap_id)) {
			/* Never race an unfinished GPU write, including on a live GPU timeout. */
			releaseDisplayReads(surfaces);
			IOLockLock(fSwapLock);
			fStatLost++;
			finishSwapLocked();
			IOLockUnlock(fSwapLock);
			if (!MiniIOSurfaceGPUStopped()) {
				annibale_tl("fb: swap %u lost waiting for surface %u after %u ms\n", swap_id, s->sid, SWAP_GPU_MS);
			} else if (!fGPUStopSaid) {
				fGPUStopSaid = true;
				IOLog("MiniIOMobileFramebuffer: GPU stopped at swap %u, keeping last finished frame\n", swap_id);
			}
			return false;
		}
		shownDrawn[layer] = s ? s->pixelOwner()->drawn : 0;
	}
	fStatWaiting += mach_absolute_time() - began;
	began = ready = mach_absolute_time();
	if (gOnTheBeat) {
		uint64_t period = panelScanPeriod, aim, next;

		if (!period) nanoseconds_to_absolutetime(NSEC_PER_SEC / refreshHz(), &period);
		aim = period * 3 / 8;
		next = fReady;
		fReady = began;
		if (fBeat == 0 || began - next > period * 3 / 2) {
			fBeat = began;
		} else {
			for (next = fBeat + period; next < began; next += period) {
			}
			if (next - began > aim) {
				next -= (next - began - aim) / 8;
			} else {
				next += (aim - (next - began)) / 8;
			}
			clock_delay_until(next);
			fBeat = next;
			fStatOnBeat++;
			fStatBeatWait += mach_absolute_time() - began;
			began = mach_absolute_time();
		}
	}
	copy_began = began;
	IOLockLock(fLock);
	if (panel_power_holds_scanout()) {
		releaseDisplayReads(surfaces);
		failDisplaySwap(swap_id);
		return false;
	}
	fSingleLayer = swapWord(swap, SWAP_SURFACE(0)) != 0;
	for (unsigned layer = 1; layer < SWAP_LAYERS; layer++) {
		fSingleLayer = fSingleLayer && swapWord(swap, SWAP_SURFACE(layer)) == 0;
	}
	bool rgb = fSingleLayer && surfaces[0] && surfaces[0]->info.planeCount == 0 &&
	    surfaces[0]->info.bytesPerElement == 4;
	bool canMix = dpuMix.capable && fIsland.h == 0 && fWidth == fPanelWidth && fHeight == fPanelHeight;
	EarlyVideo early;
	unsigned released = SWAP_LAYERS;
	if (canMix && !fSingleLayer && fGraphics && flip.pending) {
		released = fbStagePendingVideo(early, swap, surfaces, source_tl);
	}
	bool staged = released != SWAP_LAYERS;
	if (staged) fBufferSeq[2] = 0;
	uint8_t * target = flip_target(fBase, rgb, fBufferSeq, &fRowBytes);
	if (target == NULL) {
		releaseDisplayReads(surfaces, released);
		failDisplaySwap(swap_id);
		return false;
	}
	fBase = target;
	report = fSwapsShown < 8;
	if (!fSingleLayer) {
		fRowHashRows = 0;       /* the panel is drawn some other way: the next single frame draws whole */
	}
	if (report) {
		IOLog("MiniIOMobileFramebuffer: swap %u (#%u): surfaces %u %u %u %u, layers set 0x%x cleared 0x%x\n",
		    swapWord(swap, SWAP_ID), fSwapsShown, swapWord(swap, SWAP_SURFACE(0)), swapWord(swap, SWAP_SURFACE(1)),
		    swapWord(swap, SWAP_SURFACE(2)), swapWord(swap, SWAP_SURFACE(3)), set, swapWord(swap, SWAP_LAYERS_CLEARED));
	}
	fLastBy0 = fLastBy1 = -1;
	fLastBufSeqBefore = fLastBufSeqAfter = fBufferSeq[flip_next_slot()];
	fLastAllDirty = false;
	if (!flip.pending || flip_retire(0)) noteLatch(copy_began);
	uint64_t prior_latch = 0;
	RowTiming row_timing = {};
	uint64_t ui_begin = source_tl ? mach_absolute_time() : 0;
	source_begin = source_tl && staged ? early.begin : ui_begin;
	showLayers(swap, surfaces, set, report, &layers, &recorded, &cleared_black, source_tl ? &row_timing : NULL,
	    canMix, staged ? &early.job : nullptr);
	source_end = source_tl ? mach_absolute_time() : 0;
	if (source_tl && staged) row_timing.draw += early.end - early.begin;
	drew_panel = flip.ready ? flip.drew : (layers != 0 || cleared_black);
	/*
	 * What a black window is made of, for the batch 8 evidence gap: a surface is on the panel
	 * whose pixels are all zero, or that no submission has ever named (drawn == 0). One line at
	 * most in five seconds -- a black window is seconds of the same surfaces in turn. ZERO is the
	 * sparse probe's answer: with it the surface holds zeros whatever drawn says, without it the
	 * line is for drawn == 0 alone. The empty-layer clear-black path and the no-swap case are told
	 * apart from this by the "tl: s" lines and this line's absence, the masks are in the line for
	 * the same telling. The probe runs with fLock held; it is some sixty words of the surface.
	 */
	if (gTouchLat && source_end >= fZeroSwapSilentUntil && surfaces[0] != NULL &&
	    surfaces[0]->info.bytesPerElement == 4 && surfaces[0]->info.planeCount == 0) {
		MiniIOSurface * s0 = surfaces[0];
		bool zero = surfacePixelsZero(s0);

		if (zero || shownDrawn[0] == 0) {
			uint64_t silence;

			nanoseconds_to_absolutetime(5 * NSEC_PER_SEC, &silence);
			fZeroSwapSilentUntil = source_end + silence;
			annibale_tl("mfb: zero-swap surface %u drawn %u layers 0x%x/0x%x zero %u at %llu\n",
			    swapWord(swap, SWAP_SURFACE(0)), shownDrawn[0], set, swapWord(swap, SWAP_LAYERS_CLEARED),
			    zero ? 1u : 0u, (unsigned long long) micros(source_end));
		}
	}
	/* The DPU reads its own scanout buffers. GPU reuse need not wait for
	 * CTL retirement, capture or statistics. Only raw recording reads again. */
	bool record_source = fGraphics && recorded && fRecBase && !fRecDone && fRecDurationNs &&
	    !fRecScanout && fSingleLayer;
	if (!record_source) releaseDisplayReads(surfaces, released);
	if (flip.pending) {
		/* Slot C allows preparation alongside scanout. Do not overwrite
		 * the CTL shadow registers until the previous flip has latched. */
		if (!flip_finish_prepare()) {
			if (record_source) releaseDisplayReads(surfaces, released);
			failDisplaySwap(swap_id);
			return false;
		}
		noteLatch(copy_began);
		prior_latch = flip.taken;
	}
	flip_present(swap_id);
	uint64_t programmed = gTouchLat && flip.pending && flip.pending_swap == swap_id ? mach_absolute_time() : 0;
    auto capture = [&] {
        if (!gDirectCapture || !drew_panel) return;
        const uint64_t nowUs = micros(mach_absolute_time());
        if (gDirectDelivery && directCaptureAtUs && nowUs - directCaptureAtUs < 100000) return;
        directCaptureAtUs = nowUs;
        DesktopSurfaceStamp stamps[SWAP_LAYERS] = {};
        for (unsigned i = 0; i < SWAP_LAYERS; i++) {
            if (surfaces[i]) stamps[i].token = shownDrawn[i];
        }
        captureDesktopFrame(fBase, dpuScale.active ? dpuScale.src_w : fPanelWidth,
            dpuScale.active ? dpuScale.src_h : fPanelHeight, dpuScale.active ? dpuScale.stride : fRowBytes, swap_id,
            layers, layers & set & ~swapWord(swap, SWAP_LAYERS_CLEARED),
            4u | (cleared_black ? 1u : 0u) | (flip.ready ? 2u : 0u),
            dpuScale.active && dpuScale.fmt == FLIP_FOURCC_L10R, 0, (uint32_t)flip.late, surfaces, stamps);
    };
    if (gDirectDelivery != 2) capture();
	drawn = mach_absolute_time();
	if (fGraphics) recordFrame(swap, recorded, cleared_black, drew_panel, drawn);
	if (record_source) releaseDisplayReads(surfaces, released);
	/* its pixels copied (and recorded): the swap after it may be handed over */
	IOLockLock(fSwapLock);
	finishSwapLocked();
    IOLockUnlock(fSwapLock);
    // The just-presented pixels are still stable under fLock. Let
    // SwapEnd enqueue the next frame before the diagnostic scanout reads.
    if (gDirectDelivery == 2) capture();
    fSwapsShown++;
	annibale_frames_shown = fSwapsShown;      /* (kern.annibale.frames: what a control run watches) */
	if (fSwapsShown == 1) {
		uint64_t first_ns = 0;

		absolutetime_to_nanoseconds(drawn, &first_ns);
		annibale_tl("milestone: first_frame at %llu.%03llu s (swap %u)\n",
		    (unsigned long long)(first_ns / NSEC_PER_SEC),
		    (unsigned long long)((first_ns / NSEC_PER_MSEC) % 1000),
		    swapWord(swap, SWAP_ID));
	}
	if (gTouchLat) {
		annibale_tl("tl: v %u ready %llu shown %llu done %llu queued %llu capacity %u\n",
		    swap_id, micros(ready), micros(copy_began), micros(drawn), micros(timing.queued), swapQueue());
		annibale_tl("tl: pq %u %llu %llu %llu %u %u %llu %llu %llu end\n", swap_id,
		    micros(timing.lockStart), micros(timing.locked), micros(timing.queued), timing.occupied,
		    timing.replacements, micros(timing.consumed), micros(checkStarted), micros(programmed));
	}
	if (layers != fLayersShown) {
		IOLog("MiniIOMobileFramebuffer: swap #%u: surfaces in layers 0x%x now (0x%x before): %u %u %u %u\n", fSwapsShown, layers,
		    fLayersShown, swapWord(swap, SWAP_SURFACE(0)), swapWord(swap, SWAP_SURFACE(1)), swapWord(swap, SWAP_SURFACE(2)),
		    swapWord(swap, SWAP_SURFACE(3)));
		fLayersShown = layers;
	}

	/* every five seconds in which something was drawn: how many frames, and what each cost here */
	fStatFrames++;
	/* One presenter owns the totals. Count logical writes and covered
	 * layer areas, without instrumenting any worker or pixel loop. */
	if (row_timing.path != RowTiming::Unmeasured) {
		auto &stage = fStage[row_timing.path];
		stage.frames++;
		stage.partial += (layers & ~set) != 0;
		stage.matched += row_timing.matchedPitch;
		stage.inset += row_timing.insetVideo;
		stage.bytes += row_timing.stagedBytes;
		stage.dpu += row_timing.dpuPixels;
		stage.cpu += row_timing.cpuPixels;
	}
	fStatDrawing += mach_absolute_time() - began;
	if (fStatSince == 0) {
		fStatSince = began;
	}
	absolutetime_to_nanoseconds(mach_absolute_time() - fStatSince, &nanos);
	if (nanos >= 5 * NSEC_PER_SEC) {
		uint64_t drawing, waiting, beat;
		unsigned different;
		uint32_t queue_full, coalesced, lost, late;
		IOLockLock(fSwapLock);
		queue_full = fStatQueueFull;
		coalesced = fStatCoalesced;
		lost = fStatLost;
		late = fStatSwapsLate;
		fStatQueueFull = fStatCoalesced = fStatLost = fStatSwapsLate = 0;
		IOLockUnlock(fSwapLock);
		if (gTouchLat) {
			annibale_tl("tl: display at %llu ticks %llu sent %llu missed %llu late %llu lost %u mix %u\n",
			    micros(drawn), __atomic_load_n(&gFBVSyncTicks, __ATOMIC_RELAXED),
			    __atomic_load_n(&gFBVSyncNotifications, __ATOMIC_RELAXED), __atomic_load_n(&gFBVSyncMissed, __ATOMIC_RELAXED),
			    flip.late, lost, (unsigned)dpuMix.capable);
			static const char *const paths[] = {"", "native", "dpu_video", "rgb_dpu", "rgb_hybrid"};
			for (unsigned i = 1; i < RowTiming::PathCount; ++i) {
				auto &stage = fStage[i];
				if (!stage.frames) continue;
				annibale_tl("tl: stage at %llu mode %s frames %u partial %u matched %u bytes %llu dpu %llu cpu %llu inset %u end\n",
				    micros(drawn), paths[i], stage.frames, stage.partial, stage.matched, stage.bytes, stage.dpu, stage.cpu, stage.inset);
				stage = {};
			}
		}

		absolutetime_to_nanoseconds(fStatDrawing, &drawing);
		absolutetime_to_nanoseconds(fStatWaiting, &waiting);
		absolutetime_to_nanoseconds(fStatBeatWait, &beat);
		direct_stats("MiniIOMobileFramebuffer: %u frames in %llu ms (%llu a second), %llu us each in the driver, after %llu us "
		    "waiting for the GPU and, %u of them, %llu us for the next refresh; %u swaps arrived to a full queue, "
		    "%u queued frames were replaced before display, %u frames were lost; %u swaps came a refresh late themselves\n",
		    fStatFrames, nanos / NSEC_PER_MSEC,
		    fStatFrames * NSEC_PER_SEC / nanos, drawing / fStatFrames / NSEC_PER_USEC,
		    waiting / fStatFrames / NSEC_PER_USEC, fStatOnBeat, fStatOnBeat ? beat / fStatOnBeat / NSEC_PER_USEC : 0,
		    queue_full, coalesced, lost, late);
		if (gRows) {
			IOLog("MiniIOMobileFramebuffer: %u of the frames had no row changed; %llu panel rows drawn a frame; "
			    "source rows %d to %d changed, %llu source rows a frame; %u drawn whole unhashed\n",
			    fStatUnchanged, fStatBandRows / fStatFrames, fStatRowsFrom, fStatRowsTo,
			    fStatChangedRows / fStatFrames, fStatUnhashed);
		}
		if (gFilter == 2) {
			absolutetime_to_nanoseconds(fStatSettleTime, &beat);
			IOLog("MiniIOMobileFramebuffer: %u frames drawn again filtered, %llu us each; %u reused\n", fStatSettled,
			    fStatSettled ? beat / fStatSettled / NSEC_PER_USEC : 0, fStatSettleReused);
			fStatSettled = 0; fStatSettleReused = 0;
			fStatSettleTime = 0;
		}
		fStatUnchanged = fStatUnhashed = 0;
		fStatBandRows = 0;
		fStatChangedRows = 0;
		fStatRowsFrom = fStatRowsTo = -1;
		for (different = 0; different < 8 && fStatSurfaces[different] != 0; different++) {
		}
		if (different == 8 && fStatFrames > 8) {
			uint32_t made, freed, again;
			uint64_t making, freeing;

			/* (CoreAnimation has made itself a new surface for every frame: see "the frames' surfaces" above) */
			MiniIOSurfaceCost(&made, &making, &freed, &freeing, &again);
			IOLog("MiniIOMobileFramebuffer: the frames came in surfaces %u, %u, %u, %u, %u and on, none twice; in that time "
			    "%u surfaces of all kinds were made, in %llu us each (%u of them of memory kept from one before), and %u "
			    "freed, in %llu us each\n", fStatSurfaces[0], fStatSurfaces[1], fStatSurfaces[2], fStatSurfaces[3],
			    fStatSurfaces[4], made, making, again, freed, freeing);
		}
		bzero(fStatSurfaces, sizeof(fStatSurfaces));
		fStatOnBeat = 0;
		fStatWaiting = fStatBeatWait = 0;
		reportFrameTimes();
		if (fDiff) {
			IOLog("MiniIOMobileFramebuffer: %llu pixels of the panel changed a frame, all within %u,%u to %u,%u\n",
			    fDiffPixels / fStatFrames, fDiffLeft, fDiffTop, fDiffRight, fDiffBottom);
			fDiffPixels = 0;
			fDiffLeft = fDiffTop = ~0u;
			fDiffRight = fDiffBottom = 0;
		}
		fStatFrames = 0;
		fStatDrawing = 0;
		fStatSince = 0;
	}
	IOLockUnlock(fLock);
	if (source_tl && staged) {
		annibale_tl("tl: nv12 %u begin %llu end %llu released %llu ui %llu\n",
		    swap_id, micros(early.begin), micros(early.end), micros(early.released), micros(ui_begin));
	}
	if (source_tl && prior_latch) {
		annibale_tl("tl: dpu %u begin %llu end %llu retired %llu\n",
		    swap_id, micros(source_begin), micros(source_end), micros(prior_latch));
	}
	if (row_timing.mode != NULL) {
		annibale_tl("tl: src %u begin %llu end %llu layers %u dirty %llu draw %llu mode %s band %u surf %u fmt %#x "
		    "p %llu@%u h %llu@%u top %llu/%u clk %u pieces %u/%u/%u\n",
		    swap_id, micros(source_begin), micros(source_end), layers, micros(row_timing.dirty), micros(row_timing.draw),
		    row_timing.mode, row_timing.band, swapWord(swap, SWAP_SURFACE(0)),
		    surfaces[0] != NULL ? surfaces[0]->info.pixelFormat : 0u, micros(row_timing.presenter),
		    row_timing.presenterCpu, micros(row_timing.helper), row_timing.helperCpu, micros(row_timing.top),
		    row_timing.topRows, row_timing.clockMhz, row_timing.presenterPieces,
		    row_timing.helperPieces, row_timing.totalPieces);
	} else if (source_tl) {
		annibale_tl("tl: src %u begin %llu end %llu layers %u\n", swap_id, micros(source_begin), micros(source_end), layers);
	}
	return true;
}

/*
 * The keeper of a pending flip while the queue is empty (FLIP_WATCH_*): the display controller's
 * answer is looked for once, a taken flip is latched as show() would, and one still out after
 * FLIP_WATCH_DUMP_MS gets the interfaces' state on the log once and flip_kick's two writes --
 * the point, then the mixers' flush, the write pattern that ends a stall -- every
 * FLIP_WATCH_KICK_MS, until FLIP_WATCH_CEASE_MS of that -- after which the ctl is left
 * alone and the bit to the next swap's own poll. Runs on the presenter's thread with fLock held
 * around the registers, as show() does; flip_look_intfs is the only part that is not locking's
 * business, being two reads 200 ms apart of a stalled display.
 */
void
IOMobileFramebuffer::flipWatchdog(void)
{
	uint64_t now = mach_absolute_time(), ns;

	if (!flip.ready || !flip.pending) {
		flip.watch_began = 0;
		return;
	}
	IOLockLock(fLock);
	if (flip_retire(0)) {
		noteLatch(now);
		IOLockUnlock(fLock);
		return;
	}
	if (flip.watch_began == 0) {
		flip.watch_began = now;
		flip.watch_dumped = flip.watch_ceased = false;
		flip.watch_kicked = flip.watch_last = 0;
	}
	absolutetime_to_nanoseconds(now - flip.watch_began, &ns);
	ns /= NSEC_PER_MSEC;
	if (ns < FLIP_WATCH_DUMP_MS) {
		IOLockUnlock(fLock);
		return;                         /* late, not stuck yet: looked at again on the next wake */
	}
	if (!flip.watch_dumped) {
		uint32_t c = FLIP_CTL(flip.ctl);

		flip.watch_dumped = true;
		IOLog("MiniIOMobileFramebuffer: flip: swap %u pending %llu ms and ctl%u took no flush: layers "
		    "%08x %08x top %08x flush %08x start %08x intf %08x fetch %08x\n", flip.pending_swap,
		    (unsigned long long) ns, flip.ctl, flip_rd(c + FLIP_CTL_LAYER(0)), flip_rd(c + FLIP_CTL_LAYER(1)),
		    flip_rd(c + FLIP_CTL_TOP), flip_rd(c + FLIP_CTL_FLUSH), flip_rd(c + FLIP_CTL_START),
		    flip_rd(c + FLIP_CTL_INTF_ACTIVE), flip_rd(c + FLIP_CTL_FETCH_ACTIVE));
		IOLockUnlock(fLock);
		flip_look_intfs();
		IOLockLock(fLock);
		if (flip_retire(0)) {
			/* (the 200 ms the dump took was itself enough: latched, and no pointing again needed) */
			noteLatch(mach_absolute_time());
		} else {
			flip.watch_kicked = flip.watch_last = mach_absolute_time();
			flip_kick();
		}
		IOLockUnlock(fLock);
		return;
	}
	absolutetime_to_nanoseconds(now - flip.watch_kicked, &ns);
	ns /= NSEC_PER_MSEC;
	if (ns >= FLIP_WATCH_CEASE_MS) {
		if (!flip.watch_ceased) {
			flip.watch_ceased = true;
			IOLog("MiniIOMobileFramebuffer: flip: swap %u still pending after %llu ms of pointing it "
			    "again; ctl%u is left alone now\n", flip.pending_swap, (unsigned long long) ns, flip.ctl);
		}
		IOLockUnlock(fLock);
		return;
	}
	absolutetime_to_nanoseconds(now - flip.watch_last, &ns);
	ns /= NSEC_PER_MSEC;
	if (ns >= FLIP_WATCH_KICK_MS) {
		flip.watch_last = now;
		flip_kick();
	}
	IOLockUnlock(fLock);
}

void
IOMobileFramebuffer::screenOff(thread_call_param_t self, thread_call_param_t)
{
	auto *owner = static_cast<IOMobileFramebuffer *>(self);
	IOLockLock(owner->fLock);
	uint64_t now = mach_absolute_time();
	if (!owner->fPowerOffRequested || owner->fScreenOffDeadline == 0 || now < owner->fScreenOffDeadline) {
		IOLockUnlock(owner->fLock);
		return;
	}
	owner->fScreenOffDeadline = 0;
	bool sleep = gPanelSleep == 1;
	int error = owner->fLayersShown == 0 ? ENOTSUP : EBUSY;
	if (owner->fLayersShown == 0 && dcs.lock != NULL) {
		IOLockLock(dcs.lock);
		if (!sleep || (!panelPower.handback && dcs.canRead && !panel_power_holds_scanout())) {
			error = flip_probe_autorefresh(0, true);
			if (error == 0 && sleep) {
				/* A transfer begun before the pause can still be leaving DSI. */
				for (unsigned i = 0; i < 20 && (dcs_rd(DSI_STATUS) & DSI_STATUS_MDP_BUSY); i++) {
					IOSleep(1);
				}
				if (dcs_rd(DSI_STATUS) & DSI_STATUS_MDP_BUSY) {
					error = flip_resume_probe_locked("panel-not-idle", true) ? EBUSY : EIO;
				} else {
					panel_power_hold_scanout(true);
					IOLockUnlock(owner->fLock);
					if (!panel_power_sleep_locked()) {
						annibale_tl("fb panel: screen-off transition unconfirmed\n");
					}
					IOLockUnlock(dcs.lock);
					return;
				}
			}
		}
		IOLockUnlock(dcs.lock);
	}
	if (sleep && error == EBUSY && now < owner->fScreenOffLimit) {
		clock_interval_to_deadline(20, kMillisecondScale, &owner->fScreenOffDeadline);
		thread_call_enter_delayed(owner->fScreenOffCall, owner->fScreenOffDeadline);
	} else if (error != 0 && (sleep || owner->fLayersShown == 0)) {
		annibale_tl("fb power: screen-off failed error=%d\n", error);
	}
	IOLockUnlock(owner->fLock);
}

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */

class IOMobileFramebufferUserClient : public IOUserClient
{
	OSDeclareDefaultStructors(IOMobileFramebufferUserClient);

	task_t                  fTask;
	IOMobileFramebuffer *   fOwner;
	MiniFramebufferLayer    fLayers[SWAP_LAYERS] = {};
	IOLock *                fLock;
	mach_port_t             fPorts[kFBNotifyTypes];
	mach_vm_address_t       fCallbacks[kFBNotifyTypes];
	io_user_reference_t     fRefcons[kFBNotifyTypes];
	thread_call_t           fVSyncCall;
	uint64_t                fVSyncCount;
	uint64_t                fVSyncTime;             /* when the refresh being waited for is due */
	bool                    fVSyncRunning;
	bool                    fClosed;
	uint32_t                fDisplayType;

	static void vsyncFired(thread_call_param_t self, thread_call_param_t unused);
	void vsync(void);
	void armVSync(void);

public:
	virtual bool initWithTask(task_t owningTask, void * securityID, UInt32 type, OSDictionary * properties) APPLE_KEXT_OVERRIDE;
	virtual bool start(IOService * provider) APPLE_KEXT_OVERRIDE;
	virtual IOReturn clientClose(void) APPLE_KEXT_OVERRIDE;
	virtual void free(void) APPLE_KEXT_OVERRIDE;
	virtual IOReturn registerNotificationPort(mach_port_t port, UInt32 type, io_user_reference_t refCon) APPLE_KEXT_OVERRIDE;
	virtual IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments * args,
	    IOExternalMethodDispatch * dispatch, OSObject * target, void * reference) APPLE_KEXT_OVERRIDE;
};

#include "MiniFramebufferUserClient.inc"

SYSCTL_DECL(_kern_annibale);

static int
fb_display_activity SYSCTL_HANDLER_ARGS
{
	char text[320];
	uint32_t gdsc = 0, ahb = 0, mdp = 0, frames = 0, tear = 0, autorefresh = 0;
	bool readable = false;
	uint32_t intf = __atomic_load_n(&gFBIdleProbeIntf, __ATOMIC_ACQUIRE);

	if (intf != 0) {
		gdsc = *(volatile uint32_t *)(flip.dispcc + FLIP_DISP_GDSCR);
		ahb = *(volatile uint32_t *)(flip.dispcc + FLIP_DISP_AHB_CBCR);
		mdp = *(volatile uint32_t *)(flip.dispcc + FLIP_DISP_MDP_CBCR);
		/* MDSS register reads require a powered domain and running register clocks. */
		if (flip.mdss != 0 && intf >= 1 && intf <= 2 &&
		    (gdsc >> 31) != 0 && ((ahb | mdp) >> 31) == 0) {
			uint32_t base = FLIP_INTF(intf);
			frames = flip_rd(base + FLIP_INTF_FRAME_COUNT);
			tear = flip_rd(base + FLIP_INTF_TEAR_COUNT);
			autorefresh = flip_rd(base + FLIP_INTF_AUTOREFRESH);
			readable = true;
		}
	}
	int n = snprintf(text, sizeof(text), "vsync_ticks=%llu vsync_sent=%llu dcs_mode=%u brightness_requested=%u brightness_sent=%u",
	    (unsigned long long)__atomic_load_n(&gFBVSyncTicks, __ATOMIC_RELAXED),
	    (unsigned long long)__atomic_load_n(&gFBVSyncNotifications, __ATOMIC_RELAXED), gDcs,
	    MiniIOMobileFramebufferDCSWanted(), __atomic_load_n(&dcs.sent, __ATOMIC_RELAXED));
	if (n < 0 || (size_t)n >= sizeof(text)) {
		return EOVERFLOW;
	}
	int m = snprintf(text + n, sizeof(text) - (size_t)n,
	    " mdss_readable=%u intf=%u gdsc=%u ahb=%u mdp=%u frames=%u tear=%u autorefresh=%u",
	    (unsigned)readable, intf, gdsc, ahb, mdp, frames, tear, autorefresh);
	if (m < 0 || (size_t)m >= sizeof(text) - (size_t)n) {
		return EOVERFLOW;
	}
	return SYSCTL_OUT(req, text, (size_t)n + (size_t)m + 1);
}

SYSCTL_PROC(_kern_annibale, OID_AUTO, display_activity, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL, 0, fb_display_activity, "A", "Framebuffer notifications and DCS brightness values");

static int
fb_autorefresh_probe SYSCTL_HANDLER_ARGS
{
	int value = 0, changed = 0;
	int error = sysctl_io_number(req, value, sizeof(value), &value, &changed);
	if (error != 0 || !changed) {
		return error;
	}
	if (value < 1 || value > 4) {
		return EINVAL;
	}
	IOMobileFramebuffer *owner = gFBInstance;
	if (gFBIdleProbe != 2 || owner == NULL || dcs.lock == NULL) {
		return ENOTSUP;
	}
	IOLockLock(owner->fLock);
	IOLockLock(dcs.lock);
	if (value == 4) {
		error = flip_resume_probe_locked("manual", true) ? 0 : EIO;
	} else {
		static const unsigned pause_seconds[] = {0, 8, 80};
		unsigned seconds = pause_seconds[value - 1];
		error = seconds != 0 && !owner->fPowerOffRequested ? EBUSY : flip_probe_autorefresh(seconds);
	}
	IOLockUnlock(dcs.lock);
	IOLockUnlock(owner->fLock);
	return error;
}

SYSCTL_PROC(_kern_annibale, OID_AUTO, display_autorefresh_probe, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED,
    NULL, 0, fb_autorefresh_probe, "I", "fb_idle_probe=2: 1 samples a short pause; 2 and 3 pause up to 8 and 80 seconds; 4 resumes");
