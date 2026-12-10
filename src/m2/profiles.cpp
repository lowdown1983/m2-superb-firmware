// M2 multi-mode firmware — vehicle profiles (Phase 12). See profiles.h.

#include "profiles.h"
#include "flashstore.h"
#include "isotp.h"
#include "busfilter.h"
#include "capgate.h"
#include "mode_manager.h"  // manager() accessor for staged baud apply
#include "mode_gateway.h"  // gateway table export/import
#include "mm_channel.h"   // vA31.0 (M19): mm::ST_OK for the map-install check
#include "sdlog.h"         // vA6.0: sdIgnoreCd in reserved bit 0
#include "linklog.h"       // vA18.0 (D9): linkLogLevel in reserved bits 1-2
#include "debug.h"
#include <string.h>

namespace profiles {
namespace {

Profile ram;          // working copy (what save() captures / load() applies)
bool ramValid = false;
bool lastLoadMapsFailed = false;  // vA31.0 (F2): see loadMapsFailed()

// Pack the live ISO-TP default into the 15-byte CMD_ISOTP_CFG layout.
// vA21.0 (review MAJOR-1): this legacy layout does NOT carry nAsMs
// or nWftMax. A profile saved after `isotp set nas 25` does not
// contain 25, and loading a profile does not restore it. That is a
// documented limitation of the 15-byte format, not a silent reset:
// applyIsotp() below starts from the live default, so a profile
// load preserves the current nAs/nWftMax instead of resetting
// them to 1000/3. Extending the blob would change the mm wire
// format and is out of scope for this change.
void captureIsotp(uint8_t* out)
{
    isotp::Config c;
    isotp::getDefault(c);
    out[0] = (uint8_t)(c.nBsMs & 0xFF);
    out[1] = (uint8_t)((c.nBsMs >> 8) & 0xFF);
    out[2] = (uint8_t)(c.nCrMs & 0xFF);
    out[3] = (uint8_t)((c.nCrMs >> 8) & 0xFF);
    out[4] = (uint8_t)(c.p2InfoMs & 0xFF);
    out[5] = (uint8_t)((c.p2InfoMs >> 8) & 0xFF);
    out[6] = (uint8_t)(c.p2StarMs & 0xFF);
    out[7] = (uint8_t)((c.p2StarMs >> 8) & 0xFF);
    out[8] = c.maxBlockSize;
    out[9] = c.stMin;
    out[10] = c.autoFlowControl ? 1 : 0;
    out[11] = (uint8_t)(c.maxPayload & 0xFF);
    out[12] = (uint8_t)((c.maxPayload >> 8) & 0xFF);
    out[13] = (uint8_t)c.addrType;
    out[14] = c.addrExt;
}

// Apply a 15-byte blob as the ISO-TP default (same validation as the mm
// path: reject out-of-range rather than clamping silently).
// vA21.0 (review MAJOR-1): start from the LIVE default, as in
// mmIsotpCfgCb, so a profile load preserves nAsMs/nWftMax (which
// the blob cannot carry) instead of silently resetting them.
bool applyIsotp(const uint8_t* p)
{
    isotp::Config c;
    isotp::getDefault(c);
    c.nBsMs = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
    c.nCrMs = (uint16_t)p[2] | ((uint16_t)p[3] << 8);
    c.p2InfoMs = (uint16_t)p[4] | ((uint16_t)p[5] << 8);
    c.p2StarMs = (uint16_t)p[6] | ((uint16_t)p[7] << 8);
    c.maxBlockSize = p[8];
    c.stMin = p[9];
    if (p[10] > 1) return false;
    c.autoFlowControl = (p[10] != 0);
    c.maxPayload = (uint16_t)p[11] | ((uint16_t)p[12] << 8);
    if (c.maxPayload < 8 || c.maxPayload > isotp::ISOTP_BUF_MAX) return false;
    if (p[13] > 5) return false;
    c.addrType = (isotp::AddrType)p[13];
    c.addrExt = p[14];
    isotp::setDefault(c);
    return true;
}

uint16_t serialize(const Profile& pr, uint8_t* out)
{
    // Fixed layout, no padding surprises (#pragma pack(1) on the struct).
    memcpy(out, &pr, sizeof(Profile));
    return sizeof(Profile);
}

bool deserialize(const uint8_t* in, uint16_t len, Profile& pr)
{
    if (len != sizeof(Profile)) return false;
    memcpy(&pr, in, sizeof(Profile));
    if (pr.version != PROFILE_VERSION) return false;
    pr.name[15] = '\0';
    if (pr.nFilters > MAX_PFILTERS || pr.nGwMaps > MAX_PGWMAPS) return false;
    if (pr.txPerm > 4 || pr.proto > PROTO_SWCAN) return false;
    // NOTE: reserved is deliberately NOT validated — bits 1-2 carry the
    // D9 linkLogLevel on newer builds and must not reject the profile.
    return true;
}

// D9: decode the stored link-log level (reserved bits 1-2; 0 = unset).
uint8_t storedLinkLevel(const Profile& pr)
{
    return (uint8_t)((pr.reserved >> 1) & 0x03);
}

// Fresh "default" profile for the RMW helpers when no valid stored
// profile exists (shared by updateSdIgnoreCd / updateLinkLogLevel).
// Vehicle fields use fixed defaults (NOT live capture — there is no
// stored profile to protect, and live values post-reboot are defaults
// anyway); ISO-TP uses the live default so the blob is valid (a zeroed
// blob would be skipped on a later load).
void makeDefaultProfile(Profile& pr)
{
    memset(&pr, 0, sizeof(pr));
    pr.version = PROFILE_VERSION;
    strncpy(pr.name, "default", 15);
    pr.name[15] = '\0';
    pr.can0Baud = 500000;
    pr.can1Baud = 500000;
    pr.swcanSpeed = 33333;
    pr.proto = PROTO_CAN;
    pr.frameFmt = 0;
    pr.diagAddr = 0;
    captureIsotp(pr.isotpCfg);
    pr.nFilters = 0;
    pr.nGwMaps = 0;
    pr.txPerm = (uint8_t)capgate::current();
    pr.logMode = 1;
    pr.retryLim = 3;
    pr.reserved = 0;
}

} // namespace (anonymous)

void init()
{
    flashstore::init();
    uint8_t buf[sizeof(Profile)];
    uint16_t n = flashstore::load(buf, sizeof(buf));
    ramValid = (n > 0) && deserialize(buf, n, ram);
    // vA6.0 (adversarial-review Blocker 1): apply ONLY the persisted
    // sdIgnoreCd flag at boot. Do NOT call full load() here — that would
    // silently apply stored CAN bauds / filters / gateway / txPerm,
    // which is forbidden (profile apply is explicit-only). sdlog needs
    // its flag before any mount attempt; everything else stays staged
    // until an explicit `profile load`.
    // vA18.0 (D9): the persisted linkLogLevel rides along — it is also
    // an always-on logging setting, not a vehicle setting. Bits 1-2 = 0
    // means unset: linklog keeps its compiled-in default (2).
    if (ramValid) {
        sdlog::setIgnoreCd((ram.reserved & 0x01) != 0);
        uint8_t lvl = storedLinkLevel(ram);
        if (lvl >= 1 && lvl <= 3) linklog::setLevel(lvl, "boot");
    }
}

bool has() { return ramValid; }

const char* name()
{
    return ramValid ? ram.name : "";
}

bool save(const char* pname)
{
    if (!pname || !pname[0]) return false;
    Profile pr;
    memset(&pr, 0, sizeof(pr));
    pr.version = PROFILE_VERSION;
    strncpy(pr.name, pname, 15);
    pr.name[15] = '\0';

    // Capture live settings.
    modes::ModeManager* mgr = modes::manager();
    uint8_t mode;
    uint32_t c0, c1, sw;
    uint8_t feat;
    if (mgr) {
        mgr->mmGetStatus(mode, c0, c1, sw, feat);
        pr.can0Baud = c0;
        pr.can1Baud = c1;
        pr.swcanSpeed = sw;
    } else {
        pr.can0Baud = 500000;
        pr.can1Baud = 500000;
        pr.swcanSpeed = 33333;
    }
    pr.proto = PROTO_CAN;
    pr.frameFmt = 0;
    pr.diagAddr = 0;
    captureIsotp(pr.isotpCfg);

    pr.nFilters = 0;
    for (uint8_t i = 0; i < busfilter::count() && pr.nFilters < MAX_PFILTERS;
         i++) {
        if (busfilter::pack(i, pr.filters[pr.nFilters]))
            pr.nFilters++;
    }

    pr.nGwMaps = 0;
    {
        uint8_t nTotal = 0, nRet = 0;
        uint16_t version = 0;
        // mmMapList packs 22B entries: [idx][21B payload]. Walk the table.
        for (uint8_t s = 0; s < 8 && pr.nGwMaps < MAX_PGWMAPS; s++) {
            uint8_t out[22];
            if (gateway::mmMapList(s, out, nTotal, nRet, version) != 0 ||
                nRet == 0)
                break;
            memcpy(pr.gwMaps[pr.nGwMaps], out + 1, 21);
            pr.nGwMaps++;
            if (s + 1 >= nTotal) break;
        }
    }

    pr.txPerm = (uint8_t)capgate::current();
    pr.logMode = 1;   // on-demand (logrec default)
    pr.retryLim = 3;
    // vA6.0: reserved bit 0 = sdIgnoreCd (live sdlog setting).
    // vA18.0 (D9): bits 1-2 = linkLogLevel (live linklog level) — save()
    // must carry them too, or an explicit profile save would silently
    // reset the persisted level to unset.
    pr.reserved = (uint8_t)((sdlog::ignoreCd() ? 0x01 : 0x00) |
                            (uint8_t)(linklog::level() << 1));

    uint8_t buf[sizeof(Profile)];
    uint16_t n = serialize(pr, buf);
    if (!flashstore::save(buf, n)) {
        dbg::println(F("[profiles] save: flashstore FAILED"));
        return false;
    }
    ram = pr;
    ramValid = true;
    dbg::print(F("[profiles] saved '"));
    dbg::print(pr.name);
    dbg::println(F("'"));
    return true;
}

bool updateSdIgnoreCd(bool ignore)
{
    // Apply live first so the running firmware matches the stored value
    // even if the flash write below fails (the caller reports that).
    sdlog::setIgnoreCd(ignore);
    Profile pr;
    if (ramValid) {
        // Read-modify-write: start from the STORED profile, not live
        // settings. Only reserved bit 0 changes; everything else is
        // preserved verbatim (name, CAN bauds, filters, gateway, txPerm).
        pr = ram;
    } else {
        // No valid stored profile: build a fresh "default" profile.
        makeDefaultProfile(pr);
    }
    pr.reserved = (uint8_t)((pr.reserved & 0xFE) | (ignore ? 0x01 : 0x00));
    uint8_t buf[sizeof(Profile)];
    uint16_t n = serialize(pr, buf);
    // Counter handling lives in flashstore::save (monotonic saveCounter,
    // inactive-slot write, read-back + CRC verify) — same call save()
    // makes. No manual counter work here.
    if (!flashstore::save(buf, n)) {
        dbg::println(F("[profiles] updateSdIgnoreCd: flashstore FAILED"));
        return false;
    }
    ram = pr;
    ramValid = true;
    dbg::print(F("[profiles] sdIgnoreCd persisted: "));
    dbg::println(ignore ? F("on") : F("off"));
    return true;
}

bool updateLinkLogLevel(uint8_t level)
{
    if (level < 1 || level > 3) return false;
    // Apply live first so the running firmware matches the stored value
    // even if the flash write below fails (the caller reports that).
    linklog::setLevel(level, "persist");
    Profile pr;
    if (ramValid) {
        // Read-modify-write: start from the STORED profile. Only
        // reserved bits 1-2 change; everything else preserved verbatim.
        pr = ram;
    } else {
        makeDefaultProfile(pr);
    }
    pr.reserved = (uint8_t)((pr.reserved & 0xF9) | (uint8_t)(level << 1));
    uint8_t buf[sizeof(Profile)];
    uint16_t n = serialize(pr, buf);
    if (!flashstore::save(buf, n)) {
        dbg::println(F("[profiles] updateLinkLogLevel: flashstore FAILED"));
        return false;
    }
    ram = pr;
    ramValid = true;
    dbg::print(F("[profiles] linkLogLevel persisted: "));
    dbg::println((uint32_t)level);
    return true;
}

bool loadMapsFailed() { return lastLoadMapsFailed; }

bool load()
{
    lastLoadMapsFailed = false;
    if (!ramValid) return false;
    modes::ModeManager* mgr = modes::manager();
    uint8_t applied = 0;
    if (mgr) {
        // Staged: applied=0 path just records; modes pick it up on entry.
        // If a mode currently owns the bus, mmSetCanBaud applies live —
        // same semantics as the web GUI path (documented, not special).
        mgr->mmSetCanBaud(0, ram.can0Baud, applied);
        mgr->mmSetCanBaud(1, ram.can1Baud, applied);
        mgr->mmSetSwcanSpeed(ram.swcanSpeed, applied);
    }
    if (!applyIsotp(ram.isotpCfg)) {
        dbg::println(F("[profiles] load: bad ISO-TP blob, skipped"));
    }

    busfilter::clear();
    for (uint8_t i = 0; i < ram.nFilters; i++) {
        busfilter::Filter f;
        const uint8_t* p = ram.filters[i];
        f.used = true;
        f.bus = (busfilter::Bus)p[1];
        f.proto = (busfilter::Proto)p[2];
        f.addr = (uint32_t)p[3] | ((uint32_t)p[4] << 8) |
                 ((uint32_t)p[5] << 16) | ((uint32_t)p[6] << 24);
        f.id = (uint32_t)p[7] | ((uint32_t)p[8] << 8) |
               ((uint32_t)p[9] << 16) | ((uint32_t)p[10] << 24);
        f.mask = (uint32_t)p[11] | ((uint32_t)p[12] << 8) |
                 ((uint32_t)p[13] << 16) | ((uint32_t)p[14] << 24);
        f.dir = (busfilter::Dir)p[15];
        f.payOff = p[16];
        f.payMask = p[17];
        f.payVal = p[18];
        f.invert = p[19] != 0;
        uint8_t idx = 0;
        // Reuse the mm add path shape: build a Filter and add directly.
        (void)idx;
        busfilter::add(f);
    }

    // vA31.0 (vA27 Tier A M19 port): escalate BEFORE the gateway map
    // loop, not after. The old order cleared (disarming) then staged
    // each MODIFY map with a single call, and only escalated the grant
    // afterwards — so a MODIFY map could never install (the grant it
    // needs was not yet held at add time, and clear-all disarms before
    // every load, so a second identical load staged but never
    // installed either), yet load() still reported success.
    // Transmit permissions: escalate toward the stored ceiling through the
    // normal upward-only path (never silently, never downward).
    if (ram.txPerm > (uint8_t)capgate::current())
        capgate::escalate((capgate::Grant)ram.txPerm);

    gateway::mmMapDel(0xFF, applied);  // clear all first
    bool gwOk = true;
    for (uint8_t i = 0; i < ram.nGwMaps; i++) {
        uint8_t idx = 0;
        uint8_t st = gateway::mmMapAdd(ram.gwMaps[i], idx);
        // MODIFY maps (payload byte 16 == ACT_MODIFY) stage on the
        // first call (idx 0xFE, arm-confirm pending) and install only
        // on an identical second call with no clear between — so call
        // twice in immediate succession and require a real index.
        // PASS entries install on the first call; the second call for
        // a PASS entry would duplicate it, so only MODIFY gets two.
        if (st == mm::ST_OK && idx == 0xFE &&
            ram.gwMaps[i][16] == gateway::ACT_MODIFY) {
            st = gateway::mmMapAdd(ram.gwMaps[i], idx);
        }
        if (st != mm::ST_OK || idx == 0xFE) {
            dbg::print(F("[profiles] load: gateway map "));
            dbg::print((uint32_t)i);
            dbg::println(F(" failed to install"));
            gwOk = false;
        }
    }
    // vA6.0: apply the persisted ignore-CD setting (reserved bit 0).
    // vA18.0 (D9): apply the persisted linkLogLevel too (bits 1-2;
    // 0 = unset, keep the live level). These apply even when a gateway
    // map failed below — the failure withholds only the success claim,
    // it must not silently drop unrelated profile settings.
    sdlog::setIgnoreCd((ram.reserved & 0x01) != 0);
    {
        uint8_t lvl = storedLinkLevel(ram);
        if (lvl >= 1 && lvl <= 3) linklog::setLevel(lvl, "profile");
    }

    if (!gwOk) {
        // A load that reports success while a mapping silently did not
        // install is the bug this port fixes — report failure instead.
        // Note: earlier maps in this loop stay installed; only the
        // success claim is withheld, so the caller can inspect and
        // retry rather than drive on a half-installed table.
        // vA31.0 review fix F2: the WARNING must be console-visible,
        // not dbg-only, and the caller must be able to tell this
        // failure apart from "no stored profile" (see loadMapsFailed).
        lastLoadMapsFailed = true;
        SerialUSB.println(F("WARNING: profile loaded, but one or more gateway maps failed to install."));
        dbg::print(F("[profiles] loaded '"));
        dbg::print(ram.name);
        dbg::println(F("' — WARNING: one or more gateway maps failed to install"));
        return false;
    }

    dbg::print(F("[profiles] loaded '"));
    dbg::print(ram.name);
    dbg::println(F("'"));
    return true;
}

void clearProfile()
{
    ramValid = false;
    memset(&ram, 0, sizeof(ram));
    // Tombstone: save a zero-version record so a stale profile can't
    // resurrect after a power cycle.
    uint8_t buf[sizeof(Profile)];
    memset(buf, 0, sizeof(buf));
    flashstore::save(buf, sizeof(buf));
}

void show()
{
    SerialUSB.println(F("--- vehicle profile ---"));
    if (!ramValid) {
        SerialUSB.println(F("no stored profile"));
        return;
    }
    SerialUSB.print(F("name: "));
    SerialUSB.println(ram.name);
    SerialUSB.print(F("CAN0/CAN1/SWCAN: "));
    SerialUSB.print(ram.can0Baud);
    SerialUSB.print(F(" / "));
    SerialUSB.print(ram.can1Baud);
    SerialUSB.print(F(" / "));
    SerialUSB.println(ram.swcanSpeed);
    SerialUSB.print(F("proto: "));
    SerialUSB.print(ram.proto);
    SerialUSB.print(F(" diagAddr: 0x"));
    SerialUSB.println(ram.diagAddr, HEX);
    SerialUSB.print(F("filters: "));
    SerialUSB.print(ram.nFilters);
    SerialUSB.print(F(" gwMaps: "));
    SerialUSB.println(ram.nGwMaps);
    SerialUSB.print(F("txPerm: "));
    SerialUSB.print(capgate::name((capgate::Grant)ram.txPerm));
    SerialUSB.print(F(" logMode: "));
    SerialUSB.print(ram.logMode);
    SerialUSB.print(F(" retryLim: "));
    SerialUSB.print(ram.retryLim);
    SerialUSB.print(F(" sdIgnoreCd: "));
    SerialUSB.println((ram.reserved & 0x01) ? F("on") : F("off"));
    SerialUSB.print(F("linkLogLevel: "));
    {
        uint8_t lvl = storedLinkLevel(ram);
        if (lvl == 0) SerialUSB.println(F("unset (default 2)"));
        else SerialUSB.println(lvl);
    }
    SerialUSB.print(F("flash writes: "));
    SerialUSB.println(flashstore::writes());
}

bool info(char* outName, uint8_t& version, uint32_t& writes)
{
    if (!ramValid) return false;
    strncpy(outName, ram.name, 16);
    version = ram.version;
    writes = flashstore::writes();
    return true;
}

} // namespace profiles
