#ifndef ACE6_FRAMEBUFFER_PRESENT_SEQUENCE_H
#define ACE6_FRAMEBUFFER_PRESENT_SEQUENCE_H

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOReturn.h>
#include <IOSurface/IOSurfaceRef.h>
#include <cstdio>
#include <cstdint>
#include <cstring>

constexpr unsigned Ace6PresentFrames = 4;
constexpr unsigned Ace6PresentWidth = 1272;
constexpr unsigned Ace6PresentHeight = 2800;
constexpr size_t Ace6PresentWords = Ace6PresentWidth * Ace6PresentHeight;
constexpr size_t Ace6PresentAllocation = 14270464;

struct Ace6PresentSequence {
    uint32_t surfaces[Ace6PresentFrames]{};
};

inline IOSurfaceRef Ace6SnapshotPresentSurface(IOSurfaceRef rendered, CFDictionaryRef properties,
    unsigned frame)
{
    IOSurfaceRef snapshot = IOSurfaceCreate(properties);
    if (!snapshot) {
        std::printf("ACE6 FRAMEBUFFER SNAPSHOT FAILED frame=%u stage=create rendered=%u alloc=%zu row=%u\n",
            frame, IOSurfaceGetID(rendered), Ace6PresentAllocation,
            Ace6PresentWidth * uint32_t(sizeof(uint32_t)));
        return nullptr;
    }

    const size_t renderedSize = IOSurfaceGetAllocSize(rendered);
    const size_t snapshotSize = IOSurfaceGetAllocSize(snapshot);
    const size_t snapshotRow = IOSurfaceGetBytesPerRow(snapshot);
    if (renderedSize != Ace6PresentAllocation || snapshotSize != Ace6PresentAllocation ||
        snapshotRow != Ace6PresentWidth * sizeof(uint32_t)) {
        std::printf("ACE6 FRAMEBUFFER SNAPSHOT FAILED frame=%u stage=geometry rendered=%zu snapshot=%zu row=%zu\n",
            frame, renderedSize, snapshotSize, snapshotRow);
        CFRelease(snapshot);
        return nullptr;
    }

    const IOReturn renderedLock = IOSurfaceLock(rendered, kIOSurfaceLockReadOnly, nullptr);
    if (renderedLock) {
        std::printf("ACE6 FRAMEBUFFER SNAPSHOT FAILED frame=%u stage=source-lock status=%08x\n",
            frame, unsigned(renderedLock));
        CFRelease(snapshot);
        return nullptr;
    }

    const IOReturn snapshotLock = IOSurfaceLock(snapshot, 0, nullptr);
    if (snapshotLock) {
        const IOReturn unlock = IOSurfaceUnlock(rendered, kIOSurfaceLockReadOnly, nullptr);
        std::printf("ACE6 FRAMEBUFFER SNAPSHOT FAILED frame=%u stage=destination-lock status=%08x source-unlock=%08x\n",
            frame, unsigned(snapshotLock), unsigned(unlock));
        CFRelease(snapshot);
        return nullptr;
    }

    const void *source = IOSurfaceGetBaseAddress(rendered);
    void *destination = IOSurfaceGetBaseAddress(snapshot);
    if (source && destination)
        std::memcpy(destination, source, Ace6PresentAllocation);

    const IOReturn destinationUnlock = IOSurfaceUnlock(snapshot, 0, nullptr);
    const IOReturn sourceUnlock = IOSurfaceUnlock(rendered, kIOSurfaceLockReadOnly, nullptr);
    if (source && destination && !destinationUnlock && !sourceUnlock)
        return snapshot;

    std::printf("ACE6 FRAMEBUFFER SNAPSHOT FAILED frame=%u stage=copy source=%u destination=%u destination-unlock=%08x source-unlock=%08x\n",
        frame, source != nullptr, destination != nullptr, unsigned(destinationUnlock), unsigned(sourceUnlock));
    CFRelease(snapshot);
    return nullptr;
}

#endif
