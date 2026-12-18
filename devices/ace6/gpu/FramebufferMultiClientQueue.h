/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FRAMEBUFFER_MULTI_CLIENT_QUEUE_H
#define ACE6_FRAMEBUFFER_MULTI_CLIENT_QUEUE_H

#include "FramebufferPresentationState.h"

// The caller holds the framebuffer swap lock for every operation.
class Ace6FramebufferPresentationQueue final {
public:
    static constexpr unsigned RecordCount = 4;
    static constexpr unsigned PendingLimit = 2;
    using Record = Ace6FramebufferPresentationState;

    const Record *find(uint64_t client, uint32_t token) const
    {
        for (const auto &record : records)
            if (record.owns(client, token))
                return &record;
        return nullptr;
    }

    unsigned pending() const
    {
        unsigned count = 0;
        for (const auto &record : records)
            count += record.phase == Record::Queued || record.phase == Record::Abandoned;
        return count;
    }

    // Different live clients may reserve separate records. A pending frame
    // from another owner must still drain before any new reservation.
    bool begin(uint64_t client, uint32_t token)
    {
        Record *available = nullptr;
        for (auto &record : records) {
            if (record.phase == Record::Empty) {
                if (!available)
                    available = &record;
            } else if (record.swap == token || (record.owner != client &&
                       (record.phase == Record::Queued || record.phase == Record::Abandoned))) {
                return false;
            }
        }
        return available && available->begin(client, token);
    }

    bool queue(uint64_t client, uint32_t token, uint32_t surface, bool cpuWritable, bool room)
    {
        auto *record = findMutable(client, token);
        return record && (record->enqueue)(client, token, surface, cpuWritable,
                                           room && pending() < PendingLimit);
    }

    bool cancel(uint64_t client, uint32_t token)
    {
        auto *record = findMutable(client, token);
        return record && record->cancel(client, token);
    }

    void close(uint64_t client)
    {
        for (auto &record : records)
            record.close(client);
    }

    bool complete(uint32_t token, bool wrote, uint32_t checks, uint32_t matched,
                  uint64_t hash, Record::Phase &phase)
    {
        for (auto &record : records) {
            if (record.complete(token, wrote, checks, matched, hash)) {
                phase = record.phase;
                return true;
            }
        }
        return false;
    }

private:
    Record *findMutable(uint64_t client, uint32_t token)
    {
        return const_cast<Record *>(find(client, token));
    }

    Record records[RecordCount]{};
};

#endif
