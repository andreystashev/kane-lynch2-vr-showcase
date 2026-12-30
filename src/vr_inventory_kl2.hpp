#pragma once
#include "native_camera_math.hpp"
#include "vr_inventory_feedback.hpp"
#include "weapon_hands/throw_motion.hpp"
#include <atomic>
#include <cstdint>
#include <initializer_list>
#include <mutex>

// Physical hands and shoulder pockets are independent of KL2's two native
// attachers. Only the simulation owns the slots. No game pointers are
// dereferenced by readers of the published mapping.
namespace VrInventoryKL2 {
using NativeCameraMath::Vec3;
constexpr unsigned None = 2;
struct Item {
    std::uintptr_t address = 0;
    std::uint32_t reference = 0;
    explicit operator bool() const { return address && reference; }
    bool operator==(Item b) const { return address == b.address && reference == b.reference; }
    bool operator!=(Item b) const { return !(*this == b); }
};
inline bool Shoulder(Vec3 head, Vec3 hand, Vec3 back, unsigned side, bool latched) {
    if (side > 1 || !Finite(head) || !Finite(hand) || !Finite(back))
        return false;
    const float horizontal = std::hypot(back.x, back.z);
    if (horizontal < .2f)
        return false;
    back = {back.x / horizontal, 0, back.z / horizontal};
    const auto delta = Subtract(hand, head);
    const float depth = Dot(delta, back), across = Dot(delta, Cross({0, 1, 0}, back)) * (side ? 1.f : -1.f);
    const float y = (delta.y + .14f) / .30f, x = (across - .30f) / .26f, z = (depth - .19f) / .32f;
    return depth >= (latched ? .015f : .055f) && across >= (latched ? .035f : .075f) &&
           x * x + y * y + z * z <= (latched ? 1.28f : 1.f);
}
struct Grip {
    bool ready = false, held = false, pressed = false, released = false;
    unsigned pocket = None;
    unsigned lastPocket = None;
    std::uint32_t lastContact = 0;
    Vec3 lastOffset{};
    // A release just outside the boundary still belongs to that shoulder.
    // A deliberate throw, a cross-body move or a stale pose must not snap back.
    unsigned ReleasePocket(Vec3 head, Vec3 hand, Vec3 back, std::uint32_t now) const {
        if (!released || !ready)
            return None;
        if (pocket < 2)
            return pocket;
        if (lastPocket > 1 || now - lastContact > 90 || !Finite(back))
            return None;
        const auto offset = Subtract(hand, head);
        const float length = std::hypot(back.x, back.z);
        if (length < .2f)
            return None;
        const Vec3 heading{back.x / length, 0, back.z / length};
        const auto diff = Subtract(offset, lastOffset);
        const float across = Dot(offset, Cross({0, 1, 0}, heading)) * (lastPocket ? 1.f : -1.f);
        return Dot(diff, diff) <= .085f * .085f && across > .035f && Dot(offset, heading) > -.045f
                   ? lastPocket
                   : None;
    }
    // F08 can stop presenting for several seconds on its first draw.
    // Only a gap that began during the initial attachment gets this
    // allowance. The caller verifies tracking space, ownership and slot.
    static bool FirstDrawGap(std::uint32_t previousTick, std::uint32_t equipped) {
        return equipped && previousTick - equipped <= 500;
    }
    bool CanResume(float value, bool tracked, std::uint32_t age, bool equipping = false) const {
        return ready && held && tracked && age <= (equipping ? 6500u : 1200u) &&
               std::isfinite(value) && value > ThrowMotion::Release && value <= 1;
    }
    bool ResumeInRoom(bool sameRoom, float value, bool tracked, std::uint32_t age, bool equipping,
                      bool verifiedTransfer=false, bool opened=false,
                      std::uint64_t previousHold=0, std::uint64_t currentHold=0) {
        // The OpenXR origin can change without changing the game room.
        // Only grip ownership is continuous across that reference change.
        pocket = lastPocket = None;
        lastContact = 0;
        lastOffset = {};
        pressed = released = false;
        if (opened || (!sameRoom && !verifiedTransfer)) return false;
        // A released and squeezed grip can outlive the short throw edge.
        // Only an uninterrupted physical grip can outlive the old timeout.
        if (previousHold && previousHold != currentHold) return false;
        return CanResume(value, tracked, previousHold ? 0 : age, equipping || verifiedTransfer);
    }
    void Update(float value, Vec3 head, Vec3 hand, Vec3 back, bool tracked, std::uint32_t now = 0) {
        if (!tracked || !std::isfinite(value) || value < 0 || value > 1) {
            *this = {};
            return;
        }
        if (!Shoulder(head, hand, back, pocket, true))
            pocket = Shoulder(head, hand, back, 0, false)   ? 0
                     : Shoulder(head, hand, back, 1, false) ? 1
                                                            : None;
        const bool down = value > (held ? ThrowMotion::Release : ThrowMotion::Press);
        pressed = ready && down && !held;
        released = ready && !down && held;
        if (pressed)
            lastPocket = None;
        if (pocket < 2 && (down || released)) {
            lastPocket = pocket;
            lastContact = now;
            lastOffset = Subtract(hand, head);
        }
        if (value <= ThrowMotion::Release)
            ready = true;
        held = down;
    }
};
// MG_GP_Type88_L09_Heli_Player is the scripted 200-round gun.
// Never infer protected status from the weapon family or magazine size.
constexpr unsigned PassengerWeapon=43;
inline bool CabinGun(Item item,std::uint32_t liveReference,unsigned selection,bool inCabin){
    return item&&item.reference==liveReference&&selection==PassengerWeapon&&inCabin;
}
// The native selector has one row per weapon model. Never infer the
// identity of a missing second gun from the model or slot alone.
inline bool SamePair(Item missing, Item sibling, Item candidate, Item resident,
                     bool sameModel, bool sameRow, bool localAttachment, bool nearbyLoose) {
    return missing && sibling && missing.address != sibling.address &&
           missing == candidate && sibling == resident && sameModel && sameRow &&
           (localAttachment || nearbyLoose);
}
struct Slots {
    Item hand[2]{}, pocket[2]{};
    unsigned origin[2]{None, None};
    Item Remove(unsigned h) {
        const Item item = hand[h];
        hand[h] = {};
        origin[h] = None;
        return item;
    }
    bool Transfer(unsigned from) {
        if (from > 1 || !hand[from] || hand[1 - from])
            return false;
        origin[1 - from] = origin[from];
        hand[1 - from] = Remove(from);
        return true;
    }
    // With both pockets full, a tracking interruption may leave an owned
    // object reserved for a hand. It must not suppress the other live grip
    // and cannot become active until a fresh squeeze.
    unsigned HeldMask(const Grip (&grips)[2]) const {
        unsigned mask = 0;
        for (unsigned h = 0; h < 2; ++h)
            if (hand[h] && grips[h].ready && grips[h].held)
                mask |= 1u << h;
        return mask;
    }
    static unsigned Leader(unsigned mask, unsigned preferred) {
        return mask == 1 ? 0 : mask == 2 ? 1 : preferred;
    }
    bool Contains(Item item) const {
        return item && (hand[0] == item || hand[1] == item || pocket[0] == item || pocket[1] == item);
    }
    bool Store(Item item, unsigned preferred) {
        if (!item || preferred > 1 || Contains(item))
            return false;
        if (pocket[preferred])
            preferred ^= 1;
        if (pocket[preferred])
            return false;
        pocket[preferred] = item;
        return true;
    }
    bool Holster(unsigned side, unsigned slot) {
        if (side > 1 || slot > 1 || !hand[side] || pocket[slot])
            return false;
        pocket[slot] = Remove(side);
        return true;
    }
    // Preserve the place the player reached for, including cross draws.
    bool Return(unsigned h) {
        if (h > 1)
            return false;
        const unsigned preferred = origin[h] < 2 ? origin[h] : h;
        return Holster(h, preferred) || Holster(h, 1 - preferred);
    }
    // Commit only after the exact former occupant has left native ownership.
    bool Stow(unsigned h, unsigned slot, Item ejected = {}) {
        if (h > 1 || slot > 1 || !hand[h] || pocket[slot] != ejected || hand[h] == ejected)
            return false;
        pocket[slot] = Remove(h);
        return true;
    }
    bool Draw(unsigned side, unsigned slot) {
        if (side > 1 || slot > 1 || hand[side] || !pocket[slot])
            return false;
        origin[side] = slot;
        hand[side] = pocket[slot];
        pocket[slot] = {};
        return true;
    }
};
// A press during an engine animation reserves the particular weapon, not
// whichever object may occupy the pocket when the game becomes idle.
struct DrawIntent {
    unsigned slot = None;
    Item item{};
    std::uint32_t start = 0;
    bool Valid(const Slots& slots, const Grip& grip, std::uint32_t now) const {
        return slot < 2 && item && grip.ready && grip.held && now - start <= 650 &&
               slots.pocket[slot] == item;
    }
};
struct DrawQueue {
    DrawIntent request[2]{};
    // A single cabin weapon has one real owner. A press at the empty
    // shoulder may request that same item after direct requests win.
    template<class IsPassengerGun>
    void CabinDraw(const Slots& slots,const Grip (&grips)[2],std::uint32_t now,IsPassengerGun verified){
        for(unsigned h=0;h<2;++h){
            const auto& grip=grips[h];
            if(!grip.pressed||grip.pocket>=2||slots.hand[h]||request[h].item||slots.pocket[grip.pocket])continue;
            const unsigned slot=1-grip.pocket;
            const auto gun=slots.pocket[slot];
            if(gun&&request[1-h].slot!=slot&&verified(gun))request[h]={slot,gun,now};
        }
    }
    void Update(const Slots& slots, const Grip (&grips)[2], std::uint32_t now) {
        for (unsigned h = 0; h < 2; ++h)
            if (slots.hand[h] || !request[h].Valid(slots, grips[h], now))
                request[h] = {};
        for (unsigned slot = 0; slot < 2; ++slot) {
            if (!slots.pocket[slot] || request[0].slot == slot || request[1].slot == slot)
                continue;
            // If both reach for the same item on this tick, prefer its near hand.
            for (unsigned h : {slot, 1 - slot}) {
                if (!slots.hand[h] && grips[h].pressed && grips[h].pocket == slot) {
                    request[h] = {slot, slots.pocket[slot], now};
                    break;
                }
            }
        }
    }
};
// A squeeze often starts slightly before the wrist arrives. Retry only
// with a new pose, never once per render frame or after a release.
struct PickupWindow {
    std::uint32_t start = 0, last = 0;
    Vec3 wrist{}, forward{};
    unsigned attempts = 0;
    bool Scan(std::uint32_t now, Vec3 point, Vec3 axis, float units) {
        if (!start || now - start > 260 || attempts >= 7)
            return false;
        if (attempts) {
            // A flying weapon moves even when the catching hand is still.
            const auto delta = Subtract(point, wrist);
            const bool moved=Dot(delta,delta)>.022f*.022f*units*units||Dot(axis,forward)<.99f;
            if (now - last < (moved?24u:40u)) return false;
        }
        last = now;
        wrist = point;
        forward = axis;
        ++attempts;
        return true;
    }
};
struct Handoff {
    Item item{};
    std::uint32_t tick = 0;
    bool Reach(Item gun, float distance2, bool allowed, std::uint32_t now) {
        if (!gun || !allowed || !(distance2 <= .21f * .21f)) {
            *this = {};
            return false;
        }
        if (distance2 <= .14f * .14f) {
            item = gun;
            tick = now;
        }
        return item == gun && now - tick <= 120;
    }
};
struct PendingStow {
    Item source{}, resident{};
    unsigned slot = None;
    std::uint32_t tick = 0;
    bool Valid(const Slots& slots, unsigned h, std::uint32_t now) const {
        return h < 2 && slot < 2 && source && resident && now - tick <= 850 &&
               slots.hand[h] == source && slots.pocket[slot] == resident;
    }
};
struct PickupTarget {
    Item item{};
    Vec3 position{};
    unsigned selection = 0;
    std::uint32_t tick = 0;
    bool portable = false;
    bool MatchesMarker(Vec3 world) const {
        // Native ActionMarker lifts its anchor above the floor object.
        const auto d = Subtract(world,position);
        return item && d.x*d.x+d.z*d.z<=121.f && d.y>=-8.f && d.y<=55.f;
    }
};
struct HeldAmmo {
    Item item{};
    unsigned magazine = 0, reserve = 0, category = 0, selection = 0, capacity = 0;
};
struct View {
    std::uintptr_t player = 0;
    Slots slots{};
    InventoryFeedback::Signals feedback{}, holsterSounds{};
    PickupTarget target[2]{}, picked[2]{};
    bool RetiredMarker(Vec3 world, std::uint32_t now) const {
        for(const auto& t:picked)
            if(now-t.tick<=180&&t.MatchesMarker(world)&&
               (slots.hand[0]==t.item||slots.hand[1]==t.item))return true;
        return false;
    }
    void Picked(unsigned h, PickupTarget t, std::uint32_t now) {
        if(h>1||!t.item)return;
        t.tick=now;
        picked[h]=t;
        for(auto& other:target)if(other.item==t.item)other={};
    }
    Item beltClaim[2]{};
    std::uint32_t beltPress[2]{};
    float controllerGrip[2]{};
    std::uint32_t controllerTick=0;
    Vec3 beltLocal[2]{};
    HeldAmmo ammo[2]{}, stored[2]{};
    const HeldAmmo* PocketAmmoFor(unsigned side, std::uintptr_t actor, std::uint32_t now) const {
        if (side > 1 || player != actor || !actor || !tick || now - tick > 120)
            return nullptr;
        const auto& data = stored[side];
        return data.item && data.item == slots.pocket[side] ? &data : nullptr;
    }
    unsigned primary = 1, held = 0, freeHands = 0;
    std::uint32_t tick = 0;
    unsigned resetFlags = 0, gapMs = 0, action = 0, delayed = 0;
    unsigned draws = 0, stows = 0, drops = 0, pickups = 0, failed = 0, reason = 0, transitions = 0;
    unsigned cabinReturns = 0;
    unsigned ammoStacks = 0, roundsStacked = 0, landings = 0, alignedDrops = 0;
    std::uint32_t ammoSoundTick = 0, impactTick = 0, landingTick = 0, ownershipTick = 0;
    bool metalImpact = false;
    unsigned portableHand = None;
    unsigned propChecks = 0, propHits = 0;
    unsigned swingChecks = 0, flightChecks = 0, fistHits = 0, gunHits = 0, thrownHits = 0;
    const HeldAmmo* AmmoFor(unsigned hand, std::uintptr_t actor, std::uint32_t now) const {
        if (hand > 1 || player != actor || !actor || !tick || now - tick > 120 || !(held & (1u << hand)))
            return nullptr;
        const auto& data = ammo[hand];
        return data.item && data.item == slots.hand[hand] ? &data : nullptr;
    }
    // The native primary attacher stays on the right even when transferred
    // to the left controller. A solved wrist from before the swap is stale.
    bool MatchesWrist(std::uintptr_t actor, std::uintptr_t item, unsigned hand) const {
        return hand < 2 && item && actor == player && (held & (1u << hand)) &&
               slots.hand[hand].address == item;
    }
    bool Visible(std::uintptr_t actor, std::uintptr_t item) const {
        return MatchesWrist(actor,item,0) || MatchesWrist(actor,item,1);
    }
};
inline std::atomic<bool> enabled{false};
inline std::mutex viewLock;
inline View view;
inline bool Enabled() {
    return enabled.load(std::memory_order_acquire);
}
inline void Publish(const View& value) {
    std::lock_guard<std::mutex> guard(viewLock);
    view = value;
}
inline View Snapshot() {
    std::lock_guard<std::mutex> guard(viewLock);
    return view;
}
inline void Suspend() {
    std::lock_guard<std::mutex> guard(viewLock);
    view.held = view.freeHands = 0;
    view.portableHand = None;
    view.tick = 0;
}
inline bool Visible(std::uintptr_t player, std::uintptr_t item) {
    if (!Enabled())
        return true;
    const auto current = Snapshot();
    return current.Visible(player, item);
}
inline bool HeldHands(std::uintptr_t player, std::uintptr_t right, unsigned& primary, bool& dual,
                      HeldAmmo* left = nullptr, View* sample = nullptr) {
    const auto current = Snapshot();
    if(sample)*sample=current;
    if (left)
        *left = {};
    dual = false;
    primary = 1;
    if (current.primary > 1 || !current.Visible(player, right) ||
        current.slots.hand[current.primary].address != right)
        return false;
    primary = current.primary;
    dual = current.held == 3;
    if (left && (current.held & 1) && current.ammo[0].item == current.slots.hand[0])
        *left = current.ammo[0];
    return true;
}
inline unsigned PickupMask(std::uintptr_t player) {
    const auto current = Snapshot();
    return current.player == player ? current.freeHands : 0;
}
} // namespace VrInventoryKL2
