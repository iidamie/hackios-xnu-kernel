/* SPDX-License-Identifier: MIT */
/* Read-only subset of UniXNU-Adreno830 platform/sm8750 at 1a1321056ffc5428ae925f4680093718b46ca7c2. */
#include "Sm8750CmdDb.h"
#include <stddef.h>

static uint32_t le16(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | le16(p + 2) << 16;
}

int Sm8750CmdDbCopy(const Sm8750CmdDbIo *db, Sm8750CmdDb *out)
{
    if (!db || !db->read || !out)
        return Sm8750RpmhArgument;
    out->bytes = 0;
    if (db->read(db->context, 4) != (uint32_t)Sm8750CmdDbMagic)
        return Sm8750RpmhNotFound;
    for (uint32_t at = 0; at < Sm8750CmdDbBytes; at += 4) {
        uint32_t word = db->read(db->context, at);
        out->snapshot[at] = (uint8_t)word;
        out->snapshot[at + 1] = (uint8_t)(word >> 8);
        out->snapshot[at + 2] = (uint8_t)(word >> 16);
        out->snapshot[at + 3] = (uint8_t)(word >> 24);
    }
    if (le32(out->snapshot + 4) != (uint32_t)Sm8750CmdDbMagic)
        return Sm8750RpmhCorrupt;
    out->bytes = Sm8750CmdDbBytes;
    return Sm8750RpmhOk;
}

static int same_id(const uint8_t *id, const uint8_t key[8])
{
    for (unsigned i = 0; i < 8; i++)
        if (id[i] != key[i])
            return 0;
    return 1;
}

int Sm8750CmdDbFind(const Sm8750CmdDb *db, const char *name, unsigned slave, Sm8750CmdDbEntry *entry)
{
    uint8_t key[8] = {0};
    unsigned length = 0, matches = 0;
    Sm8750CmdDbEntry found = {0, 0, 0, 0};
    if (!db || !name || !entry || !slave || slave > 7 || db->bytes != Sm8750CmdDbBytes)
        return Sm8750RpmhArgument;
    while (length < 8 && name[length]) {
        key[length] = (uint8_t)name[length];
        length++;
    }
    if (!length || name[length])
        return Sm8750RpmhArgument;
    if (le32(db->snapshot + 4) != (uint32_t)Sm8750CmdDbMagic)
        return Sm8750RpmhNotFound;
    for (unsigned i = 0; i < Sm8750CmdDbSlaves; i++) {
        const uint8_t *h = db->snapshot + 8 + 16 * i;
        uint32_t id = le16(h), table = Sm8750CmdDbDataOffset + le16(h + 2);
        uint32_t data = Sm8750CmdDbDataOffset + le16(h + 4), count = le16(h + 6);
        if (!id)
            break;
        if (table > db->bytes || count > (db->bytes - table) / Sm8750CmdDbEntryBytes || data > db->bytes)
            return Sm8750RpmhCorrupt;
        for (uint32_t n = 0; n < count; n++) {
            const uint8_t *e = db->snapshot + table + Sm8750CmdDbEntryBytes * n;
            if (!same_id(e, key))
                continue;
            matches++;
            found.slave = id;
            found.addr = le32(e + 16);
            found.aux_len = le16(e + 20);
            found.aux_offset = data + le16(e + 22);
        }
    }
    if (!matches)
        return Sm8750RpmhNotFound;
    if (matches != 1 || found.slave != slave || (found.addr >> 16) != slave || (found.addr & 3) ||
        found.aux_offset > db->bytes || found.aux_len > db->bytes - found.aux_offset)
        return Sm8750RpmhCorrupt;
    *entry = found;
    return Sm8750RpmhOk;
}

int Sm8750CmdDbArc(const Sm8750CmdDb *db, const char *name, uint32_t *addr,
    uint16_t vlvl[Sm8750RpmhArcMaxLevels], unsigned *count)
{
    Sm8750CmdDbEntry e;
    if (!addr || !vlvl || !count)
        return Sm8750RpmhArgument;
    int rc = Sm8750CmdDbFind(db, name, Sm8750CmdDbSlaveArc, &e);
    if (rc)
        return rc;
    const uint8_t *aux = db->snapshot + e.aux_offset;
    uint32_t entries = e.aux_len / 2, num;
    int dummy = 1;
    /* KGSL adreno_rpmh_arc_cmds: count up to the zero padding; dummy if nothing after entry 0. */
    for (num = 1; num < entries; num++) {
        uint32_t level = le16(aux + 2 * num);
        if (level)
            dummy = 0;
        if (le16(aux + 2 * (num - 1)) && !level)
            break;
    }
    if (!dummy && num > Sm8750RpmhArcMaxLevels)
        return Sm8750RpmhCorrupt;
    for (uint32_t i = 0; i < Sm8750RpmhArcMaxLevels; i++)
        vlvl[i] = (uint16_t)(i < entries ? le16(aux + 2 * i) : 0);
    *addr = e.addr;
    *count = dummy ? 0 : num;
    return dummy ? Sm8750RpmhNoData : Sm8750RpmhOk;
}

/* BCM aux {le32 unit, le16 width, u8 vcd, u8 reserved} of an entry Sm8750CmdDbFind returned. */
static int bcm_aux(const Sm8750CmdDb *db, const Sm8750CmdDbEntry *e, uint32_t *unit, uint16_t *width, uint8_t *vcd)
{
    if (e->aux_len < 8)
        return Sm8750RpmhCorrupt;
    const uint8_t *aux = db->snapshot + e->aux_offset;
    *unit = le32(aux);
    *width = (uint16_t)le16(aux + 4);
    *vcd = aux[6];
    return Sm8750RpmhOk;
}

int Sm8750CmdDbBcm(const Sm8750CmdDb *db, const char *name, uint32_t *addr, uint32_t *unit,
    uint16_t *width, uint8_t *vcd)
{
    Sm8750CmdDbEntry e;
    if (!addr || !unit || !width || !vcd)
        return Sm8750RpmhArgument;
    int rc = Sm8750CmdDbFind(db, name, Sm8750CmdDbSlaveBcm, &e);
    if (rc)
        return rc;
    if ((rc = bcm_aux(db, &e, unit, width, vcd)))
        return rc;
    *addr = e.addr;
    return Sm8750RpmhOk;
}

int Sm8750CmdDbVrm(const Sm8750CmdDb *db, const char *name, uint32_t *addr)
{
    Sm8750CmdDbEntry e;
    if (!addr)
        return Sm8750RpmhArgument;
    int rc = Sm8750CmdDbFind(db, name, Sm8750CmdDbSlaveVrm, &e);
    if (rc)
        return rc;
    if (e.addr & 15)
        return Sm8750RpmhCorrupt;
    *addr = e.addr;
    return Sm8750RpmhOk;
}

static int parse_arc(const Sm8750CmdDb *db, const char *name, Sm8750RpmhArc *arc)
{
    unsigned count = 0;
    int rc = Sm8750CmdDbArc(db, name, &arc->addr, arc->vlvl, &count);
    arc->count = (uint8_t)count;
    arc->present = rc == Sm8750RpmhOk;
    if (rc == Sm8750RpmhOk || rc == Sm8750RpmhNoData) {
        Sm8750CmdDbEntry e;
        if (!Sm8750CmdDbFind(db, name, Sm8750CmdDbSlaveArc, &e))
            arc->aux_len = (uint16_t)e.aux_len;
    }
    return rc;
}

/* A BCM of Sm8750RpmhResources. Without `need_aux` (CN0) a short aux leaves unit/width/vcd 0. */
static int parse_bcm(const Sm8750CmdDb *db, const char *name, int need_aux, Sm8750RpmhBcm *bcm)
{
    Sm8750CmdDbEntry e;
    int rc = Sm8750CmdDbFind(db, name, Sm8750CmdDbSlaveBcm, &e);
    if (rc)
        return rc;
    bcm->addr = e.addr;
    bcm->aux_len = (uint16_t)e.aux_len;
    if ((rc = bcm_aux(db, &e, &bcm->unit, &bcm->width, &bcm->vcd)) && need_aux)
        return rc;
    bcm->present = 1;
    return Sm8750RpmhOk;
}

int Sm8750RpmhResourcesParse(const Sm8750CmdDb *db, Sm8750RpmhResources *out)
{
    static const char *const arcs[] = {"gfx.lvl", "mx.lvl", "cx.lvl", "gmxc.lvl", "gbx.lvl"};
    static const char *const bcms[] = {"SH0", "MC0", "ACV", "CN0"};
    if (!db || !out || db->bytes != Sm8750CmdDbBytes)
        return Sm8750RpmhArgument;
    *out = (Sm8750RpmhResources){0};
    out->version = le32(db->snapshot);
    Sm8750RpmhArc *arc[] = {&out->gfx, &out->mx, &out->cx, &out->gmxc, &out->gbx};
    Sm8750RpmhBcm *bcm[] = {&out->sh0, &out->mc0, &out->acv, &out->cn0};
    for (unsigned i = 0; i < 5; i++) {
        int rc = parse_arc(db, arcs[i], arc[i]);
        int optional = i >= 3 && (rc == Sm8750RpmhNotFound || rc == Sm8750RpmhNoData);
        /* One ARC under two names is malformed (the author's PKX110 build refused mx == cx). */
        for (unsigned j = 0; !rc && j < i; j++)
            if (arc[j]->present && arc[j]->addr == arc[i]->addr)
                rc = Sm8750RpmhCorrupt;
        if (rc && !optional) {
            out->failed = Sm8750RpmhResGfx + i;
            return rc;
        }
    }
    for (unsigned i = 0; i < 4; i++) {
        int rc = parse_bcm(db, bcms[i], i != 3, bcm[i]);
        if (!rc && i < 2 && (!bcm[i]->unit || !bcm[i]->width))    /* SH0, MC0: kBps * width / buswidth * 1000 / unit */
            rc = Sm8750RpmhCorrupt;
        for (unsigned j = 0; !rc && j < i; j++)
            if (bcm[j]->addr == bcm[i]->addr)
                rc = Sm8750RpmhCorrupt;
        if (rc) {
            out->failed = Sm8750RpmhResSh0 + i;
            return rc;
        }
    }
    return Sm8750RpmhOk;
}
