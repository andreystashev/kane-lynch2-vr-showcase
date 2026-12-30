// Included in the owned ControlWeapons simulation adapter. No extra equip,
// getter, pickup or change-weapon detours. Re-read after every engine call.
namespace Inventory {
namespace V = VrInventoryKL2;
namespace World = VrInventoryWorldKL2;
using InventoryFeedback::Cue;
using V::Item;
using namespace NativeCameraMath;
using Retire = void(__thiscall*)(void*, void*);
struct Runtime {
    V::View view{};
    World::AmmoGroups ammoGroups{};
    bool reserveDirty=false;
    V::Grip grip[2]{};
    ReloadBodyPocketKL2::Belt belt{};
    ReloadBodyPocketKL2::ReachWindow beltReach[2]{};
    std::uint32_t epoch = 0, ack = UINT32_MAX, lastScan = 0, lastTick = 0, scene = 0;
    std::uintptr_t inventory = 0, room = 0;
    Item trigger{},offhandButton{},bodyCandidate[2]{},bodyRebind[2]{};
    std::uint32_t lastRebind[2]{}, settleSince=0;
    std::uint64_t hold[2]{};
    Item restore[2]{}, live[2]{}, lastNative[2]{}, repaired[2]{};
    struct Missing {
        Item gun{},peer{};
        std::uint64_t hold=0,otherHold=0;
        std::uint32_t since=0;
    } missing[2]{};
    unsigned triggerSide = 0;
    NativeDualKL2Trigger::State secondary{};
    unsigned mode = 0;
    bool suspended = true, dirty = false;
    std::uint32_t retryAt = 0;
    V::DrawQueue draws{};
    V::Handoff handoff[2]{};
    Item confirm[2]{}, fromPocket[2]{};
    V::PendingStow pending[2]{};
    V::PickupWindow pickup[2]{};
    std::uint32_t previewTime[2]{};
    Item lastDrop[2]{};
    std::uint32_t dropTime[2]{};
    PhysicalStrike::Swing swings[2]{};
    PhysicalStrike::Arc arcs[2]{};
    PhysicalStrike::Flight flights[4]{};
    unsigned flightIndex = 0, landingIndex = 0;
    PhysicalStrike::Landing landings[8]{};
    std::uintptr_t lastActor = 0;
    std::uint32_t lastImpact = 0;
    std::uint32_t storedTick[2]{}, lastEquip[2]{};
    void CueAtPocket(unsigned hand, Cue cue) {
        view.feedback.Emit(hand, cue);
        view.holsterSounds.Emit(hand, cue);
    }
};
thread_local Runtime state;
thread_local HandsIPC::Consumer tracking;
bool Qualified(std::uintptr_t player, Item item) {
    std::uint32_t reference = 0, selection = 0;
    return item && World::Owned(player, item.address, reference, selection) && reference == item.reference;
}
// Only inspect a live passenger on an actual release. This is the same
// seat and owner proof used by the helicopter camera and reload supply.
bool InCabin(std::uintptr_t player, Item gun) {
    std::uint32_t reference=0,selection=0;
    if(nativeLayout!=&Kl2NativeStartLayout::Standard||!gun||
       !World::Owned(player,gun.address,reference,selection)||selection!=V::PassengerWeapon)return false;
    NativeHelicopterKL2::Cabin cabin;
    return V::CabinGun(gun,reference,selection,NativeHelicopterKL2::Capture(image,player,ReadBytes,cabin));
}
Item Identify(std::uintptr_t player, std::uintptr_t item) {
    std::uint32_t reference = 0, selection = 0;
    if (!item || !World::Owned(player, item, reference, selection))
        return {};
    return {item, reference};
}
bool Raw(std::uintptr_t player, unsigned side, std::uint32_t& item) {
    return Read(player + W::kHandOffset[side] + 0x60, item);
}
bool Attached(std::uintptr_t player, unsigned side, Item item) {
    return Qualified(player, item) && W::HeldBy(image, player, item.address, side, ReadBytes);
}
void Release() {
    auto& s = state;
    if (s.trigger && Attached(s.view.player, s.triggerSide, s.trigger)) {
        D::Item item;
        item.item = s.trigger.address;
        Trigger fn = nullptr;
        if (TriggerFunction(item, fn)) {
            fn(reinterpret_cast<void*>(item.item), 0);
            AcquireSRWLockExclusive(&statsLock);
            ++stats.leftTriggerReleases;
            ReleaseSRWLockExclusive(&statsLock);
        }
    }
    s.trigger = {};
    s.mode = 0;
}
bool Active(std::uintptr_t player) {
    const auto g = ReadGameplay();
    return g.valid && g.active && g.epoch == state.epoch && GetTickCount() - g.tick <= 100 &&
           NativeWeaponKL2::RecoilSceneActive() && NativeWeaponKL2::RecoilSceneGeneration() == state.scene &&
           NativeDualKL2::SimulationCallbackActive(player) && NativeAimKL2::SceneToken(player) == state.room;
}
namespace Body = NativeStowedWeaponKL2Ownership;
bool OnBack(const Body::CarryBodySnapshot& body, Item gun) {
    for (unsigned i = 0; i < body.count; ++i)
        if (body.guns[i].item == gun.address) return true;
    return false;
}
bool SetHands(std::uintptr_t player, Item right, Item left) {
    if (!right || left == right || !Active(player) || !Qualified(player, right) ||
        (left && !Qualified(player, left)))
        return false;
    std::uint32_t raw[2]{};
    if (!Raw(player, 0, raw[0]) || !Raw(player, 1, raw[1]))
        return false;
    const Item requested[2] = {left, right};
    // A native slot can retain a live pointer to the exact loose duplicate
    // after the selector loses it. Retire that link only, never a recycled
    // address, a different actor's item or an unverified native hand.
    for (unsigned side=0;side<2;++side) {
        const auto prior=state.lastNative[side];
        if (!raw[side] || raw[side]!=prior.address || raw[side]==raw[1-side] ||
            !(World::LooseAttachment(player,side,prior)||
              (requested[side]==prior&&Qualified(player,prior)&&World::DisabledLink(player,side,prior)))) continue;
        if(!Active(player))return false;
        reinterpret_cast<Retire>(image+0x41BD0)(reinterpret_cast<void*>(player),
            reinterpret_cast<void*>(player+W::kHandOffset[side]));
        NativeHandsKL2::NativeOwnershipChanged();
        if(!D::EmptyReceiver(image,player,side,ReadBytes) || !Active(player) ||
           !Raw(player,0,raw[0]) || !Raw(player,1,raw[1]))return false;
        state.lastNative[side]={};
    }
    const Item before[2] = {Identify(player, raw[0]), Identify(player, raw[1])};
    // A stale offhand left by the script cannot authorize a detach. It
    // must not prevent a valid, unrelated primary from being attached.
    bool skipOffhand=false;
    for (unsigned side = 0; side < 2; ++side) {
        if (!raw[side] || (before[side] && Attached(player, side, before[side]))) continue;
        if (side || raw[side]==right.address) return false;
        skipOffhand=true;
    }
    // The raw slot can still name the requested gun even though its only
    // live model is on the back. Rebind only after two scans and a fresh
    // ownership check, using the same idle-only native swap as a draw.
    bool rebind[2]{};
    Body::CarryBodySnapshot body;
    if ((state.bodyRebind[0] || state.bodyRebind[1]) &&
        Body::CaptureCarryBody(image, player, ReadBytes, body, true) && body.inventoryBody) {
        for (unsigned side = 0; side < 2; ++side)
            rebind[side] = before[side] && before[side] == requested[side] &&
                before[side] == state.bodyRebind[side] && OnBack(body, before[side]);
    }
    // Native hand pointers can survive streaming while the render
    // attachment was discarded. Rebuild the verified attachment once.
    for (unsigned side = 0; side < 2; ++side) {
        if (!side && skipOffhand) continue;
        const unsigned h = side ? state.view.primary : 1 - state.view.primary;
        if (requested[side] && state.restore[h] == requested[side] && before[side] == requested[side])
            rebind[side] = true;
    }
    if ((skipOffhand || before[0] == left) && before[1] == right && !rebind[0] && !rebind[1])
        return !skipOffhand || !left;
    Release();
    state.secondary = {};
    auto* actor = reinterpret_cast<void*>(player);
    bool changed = false;
    const auto finish = [&](bool success) {
        if (changed) {
            NativeHandsKL2::NativeOwnershipChanged();
            if (!Active(player) || !World::Refresh(player))
                return false;
        }
        return success && Attached(player, 1, right) && (!left || Attached(player, 0, left));
    };
    for (unsigned side = 0; side < 2; ++side) {
        if ((!side && skipOffhand) || !before[side] || (before[side] == requested[side] && !rebind[side]))
            continue;
        if (!Active(player) || !Attached(player, side, before[side]))
            return finish(false);
        if (rebind[side]) {
            state.lastRebind[side] = state.view.tick;
            state.bodyRebind[side] = {};
        }
        reinterpret_cast<Retire>(image + 0x41BD0)(actor,
                                                  reinterpret_cast<void*>(player + W::kHandOffset[side]));
        changed = true;
        if (!D::EmptyReceiver(image, player, side, ReadBytes))
            return finish(false);
    }
    for (unsigned side : {1u, 0u}) {
        const auto item = requested[side];
        if ((!side && skipOffhand) || !item || (item == before[side] && !rebind[side]))
            continue;
        if (!Active(player) || !Qualified(player, item) || !World::Select(player, item.address, side ? Item{} : right) ||
            !D::EmptyReceiver(image, player, side, ReadBytes) || !Qualified(player, item))
            return finish(false);
        reinterpret_cast<HandAttach>(image + 0x4C4E40)(actor,
                                                       reinterpret_cast<void*>(player + W::kHandOffset[side]),
                                                       reinterpret_cast<void*>(item.address));
        changed = true;
        if (!Attached(player, side, item))
            return finish(false);
    }
    return finish(true);
}
// Native ControlWeapons does not drive the primary while carrying a
// throwable. Reuse the independent trigger path for that one attacher.
void IndependentFire(std::uintptr_t player, const NativeHandsKL2::VisualFrame& visual,
                     bool canFire, const NativeThrowableKL2::Pair& props) {
    auto& s = state;
    const auto& v = s.view;
    const bool mixed = props.hand[1-v.primary].item && v.held == (1u << v.primary);
    const unsigned side = mixed ? 1 : 0;
    const Item main = v.slots.hand[v.primary];
    const Item driven = mixed ? main : v.slots.hand[1 - v.primary];
    const auto now = GetTickCount();
    const auto input = FilteredLeftFire();
    NativeDualKL2Trigger::Key key;
    W::ShotSource source;
    const bool eligible = canFire && (v.held == 3 || mixed) && visual.weaponHand == v.primary && Active(player) &&
                          W::CaptureShotSource(image, driven.address, ReadBytes, source) &&
                          W::HeldBy(image, player, driven.address, side, ReadBytes) &&
                          W::HeldBy(image, player, main.address, 1, ReadBytes);
    if (eligible)
        key = {player,        driven.address, source.root, source.model, source.marker, source.markerGeometry,
               driven.reference, s.scene,     s.ack};
    const auto command = s.secondary.Step(key, NativeDualKL2Trigger::Value(input, now), eligible, now);
    AcquireSRWLockExclusive(&statsLock);
    stats.filteredLeftFire = input.pressed;
    stats.filteredInputFresh = NativeDualKL2Trigger::Fresh(input, now);
    stats.filteredInputTick = input.tick;
    stats.leftInputTick = visual.inputTick;
    stats.leftFireEligible = eligible;
    stats.gameplayReleaseRequired = s.secondary.blocked;
    stats.gameplayObservedEpoch = s.epoch;
    ReleaseSRWLockExclusive(&statsLock);
    if (command.release)
        Release();
    if (!eligible ||
        !NativeDualKL2Trigger::UpdateRequested(command, s.secondary.nativeDown, s.secondary.blocked,
                                               s.trigger == driven, s.mode ? s.mode : 1))
        return;
    AcquireSRWLockExclusive(&statsLock);
    ++stats.leftFireAttempts;
    ReleaseSRWLockExclusive(&statsLock);
    const auto reject = [](Reason reason) {
        AcquireSRWLockExclusive(&statsLock);
        ++stats.leftFireRejected;
        stats.leftFireReason = reason;
        ReleaseSRWLockExclusive(&statsLock);
    };
    D::Item item;
    item.item = driven.address;
    Trigger fn = nullptr;
    std::uint32_t mode = 0, status = 0, vt = 0, ammo = 0, update = 0, set = 0;
    float rate = 0;
    if (!TriggerFunction(item, fn) || !Read(driven.address, vt) || !Read(vt + 0x2FC, ammo) ||
        ammo != image + 0x111F50 || !Read(vt + 0x15C, update) || update != image + 0x88AD0 ||
        !Read(vt + 0x25C, set) || set != image + 0x4A3510)
        return reject(Reason::Ownership);
    const bool haveMode = Read(driven.address + 0x104, mode), haveStatus = Read(driven.address + 0x50, status);
    const bool haveRate = Read(source.model + 0xEC, rate) && std::isfinite(rate);
    AcquireSRWLockExclusive(&statsLock);
    stats.leftFireMode = haveMode ? mode : UINT32_MAX;
    stats.leftItemState = haveStatus ? status : UINT32_MAX;
    stats.leftFireRateSeconds = haveRate ? rate : 0;
    ReleaseSRWLockExclusive(&statsLock);
    if (!haveMode || !NativeDualKL2Trigger::SupportedMode(mode))
        return reject(Reason::FireMode);
    if (!haveStatus || status != 1)
        return reject(Reason::Context);
    if (!haveRate || rate <= 0 || rate > 60)
        return reject(Reason::Rate);
    auto* weapon = reinterpret_cast<void*>(driven.address);
    const auto before = reinterpret_cast<Ammo>(ammo)(weapon);
    if (before < 1 || before > 1000000) {
        Release();
        return reject(Reason::Ammo);
    }
    if (!NativeWeaponKL2::RenderedShotReady(player, driven.address, side, s.ack, s.scene))
        return reject(Reason::RenderedShot);
    if (!Active(player) || !Attached(player, side, driven) ||
        !NativeDualKL2Trigger::SamePressed(input, FilteredLeftFire(), GetTickCount()))
        return reject(Reason::SourceChanged);
    if (command.press) {
        fn(weapon, 1);
        s.trigger = driven;
        s.triggerSide = side;
        s.mode = mode;
    }
    if (!Active(player) || !Attached(player, side, driven) || !Attached(player, 1, main) ||
        !NativeWeaponKL2::RenderedShotReady(player, driven.address, side, s.ack, s.scene)) {
        Release();
        return reject(Reason::SourceChanged);
    }
    reinterpret_cast<ItemUpdate>(image + 0xBF140)(weapon);
    const auto after = Attached(player, side, driven) ? reinterpret_cast<Ammo>(ammo)(weapon) : -1;
    // Pulse the native latch too. A normal actor update can run after us.
    // The physical edge remains down until the controller is released.
    if(mode!=4)Release();
    AcquireSRWLockExclusive(&statsLock);
    ++stats.leftFireRequests;
    stats.leftFireTick = now;
    stats.leftAmmoBefore = before;
    stats.leftAmmoAfter = after;
    stats.leftFireRateSeconds = rate;
    stats.leftFireMode = mode;
    stats.leftFireReason = Reason::None;
    ReleaseSRWLockExclusive(&statsLock);
}
void Publish() {
    auto& s = state;
    auto& v = s.view;
    if (!GameplayEpochIs(s.epoch) || !NativeWeaponKL2::RecoilSceneActive())
        v.held = v.freeHands = 0;
    for (unsigned h = 0; h < 2; ++h) {
        auto& ammo = v.ammo[h];
        auto& stored = v.stored[h];
        const auto before = ammo;
        ammo = {};
        if ((v.held & (1u << h)) &&
            World::ReadHeldAmmo(v.player, h == v.primary ? 1 : 0, v.slots.hand[h], ammo)) {
            if (before.item == ammo.item && before.selection && before.capacity) {
                ammo.selection = before.selection;
                ammo.capacity = before.capacity;
            } else {
                std::uint32_t ref = 0;
                if (!World::Owned(v.player, ammo.item.address, ref, ammo.selection) || ref != ammo.item.reference)
                    ammo = {};
                else if (World::Detail::ammoSetters) {
                    using Capacity = int(__thiscall*)(void*);
                    const int size = World::Detail::Native<Capacity>(World::Detail::L::Standard.reload.capacity)(
                        World::Detail::Ptr(ammo.item.address));
                    if (size > 0 && size <= 10000)
                        ammo.capacity = unsigned(size);
                }
            }
        }
        const auto item = v.slots.pocket[h];
        if (item != stored.item || v.tick - s.storedTick[h] >= 100) {
            stored = {};
            if (item)
                World::ReadStoredAmmo(v.player, item, stored);
            s.storedTick[h] = v.tick;
        }
    }
    auto display=v;
    s.ammoGroups.Display(display);
    V::Publish(display);
    AcquireSRWLockExclusive(&statsLock);
    stats.reason = Reason::None;
    stats.player = v.player;
    stats.pinned = stats.dualEquipped = v.held == 3;
    stats.left = v.held == 3 ? v.slots.hand[1 - v.primary].address : 0;
    stats.right = v.held ? v.slots.hand[v.primary].address : 0;
    stats.recenterAck = s.ack;
    stats.scene = s.scene;
    stats.tick = v.tick;
    stats.leftTriggerHeld = bool(s.trigger);
    stats.leftTriggerBlocked = s.secondary.blocked;
    ReleaseSRWLockExclusive(&statsLock);
}
void Scan(std::uintptr_t player) {
    auto& s = state;
    auto& slots = s.view.slots;
    D::Inventory inv;
    if (!D::CaptureInventory(image, player, ReadBytes, inv))
        return;
    const Item previous[] = {slots.pocket[0], slots.pocket[1]};
    // A stale generation cannot become the new resident of a VR pocket.
    for (unsigned h = 0; h < 2; ++h)
        if (slots.hand[h] && !Qualified(player, slots.hand[h])) {
            slots.Remove(h);
            s.confirm[h] = {};
            s.dirty = true;
        }
    for (auto& item : slots.pocket)
        if (item && !Qualified(player, item))
            item = {};
    std::uint32_t current = 0;
    if (Raw(player, 1, current))
        slots.Store(Identify(player, current), 1);
    std::uint32_t second = 0;
    if (Raw(player, 0, second) && second)
        slots.Store(Identify(player, second), 0);
    Body::CarryBodySnapshot body;
    // KL2 may attach a separate visual copy of the rifle to the actor.
    // It can share the model and owner with the genuine inventory gun.
    // Body records authorize suppression and recovery of an existing grip
    // only. New pocket residents come from raw hands and exact rows below.
    Body::CaptureCarryBody(image, player, ReadBytes, body, true);
    for (unsigned side = 0; side < 2; ++side) {
        const auto hand = s.view.primary < 2 ? (side ? s.view.primary : 1 - s.view.primary) : side;
        auto gun = slots.hand[hand];
        if (!gun || !body.inventoryBody || !OnBack(body, gun)) gun = {};
        const bool stable = gun && gun == s.bodyCandidate[side] &&
            (!s.lastRebind[side] || s.view.tick - s.lastRebind[side] >= 1000);
        s.bodyRebind[side] = stable ? gun : Item{};
        if (stable) s.dirty = true;
        s.bodyCandidate[side] = gun;
    }
    for (unsigned i = 0; i < inv.count; ++i) {
        const auto address = inv.slots[i][2];
        if (!address || current == address)
            continue;
        if (slots.pocket[0] && slots.pocket[1])
            break;
        slots.Store(Identify(player, address), 0);
    }
    if (previous[0] != slots.pocket[0] || previous[1] != slots.pocket[1])
        s.reserveDirty = true;
}
// Return true for a solid obstacle too. A swing or a throw must stop at
// the first blocking surface, even when the surface cannot receive damage.
bool Contact(const PhysicalStrike::Sweep& line, float units, unsigned hand, Item flying = {}, std::uintptr_t portable = 0,
             bool* clear = nullptr) {
    if (clear) *clear = false;
    auto& s = state;
    auto& v = s.view;
    NativeAimKL2::StrikeContact contact;
    if (!NativeAimKL2::TraceStrike(v.player, line.from, line.to, units, portable ? portable : flying.address, contact))
        return bool(flying);
    if (!contact.actor) {
        Vec3 axis, point;
        const auto end = contact.blocked ? contact.point : line.to;
        const auto candidate = World::SweptActor(v.player, line.from, end, point, axis, line.padding);
        if (!candidate) {
            if(clear)*clear=!contact.blocked;
            if (contact.blocked && (!v.impactTick || v.tick - v.impactTick > 125)) {
                if (flying) v.landingTick = v.tick;
                else {
                    v.impactTick = v.tick;
                    v.metalImpact = portable || (hand < 2 && v.slots.hand[hand]);
                }
            }
            return contact.blocked;
        }
        // A capsule can extend through thin geometry. Require a clear path
        // into the body, even when only its outer edge touched the weapon.
        NativeAimKL2::StrikeContact cover;
        if (!NativeAimKL2::TraceStrike(v.player, line.from, axis, units, portable ? portable : flying.address, cover) ||
            (cover.blocked && cover.actor != candidate))
            return bool(flying)||contact.blocked;
        contact.actor = candidate;
        contact.point = point;
    }
    const auto actor = contact.actor;
    if (!actor || (s.lastActor == actor && v.tick - s.lastImpact < 260) || !Active(v.player))
        return true;
    if (World::Impact(v.player, actor, contact.point, line.direction, line.momentum)) {
        s.lastActor = actor;
        s.lastImpact = v.tick;
        v.impactTick = v.tick;
        v.metalImpact = portable || flying || (hand < 2 && v.slots.hand[hand]);
        if (flying) {
            ++v.thrownHits;
        } else {
            if (portable) ++v.propHits;
            else if (v.slots.hand[hand]) ++v.gunHits;
            else ++v.fistHits;
            v.feedback.Emit(hand, Cue::Stow);
        }
    }
    return true;
}

void PortableStrike(const NativeHandsKL2::VisualFrame& visual, const NativeThrowableKL2::Portable& prop,
                    PhysicalStrike::Swing& swing) {
    const unsigned h = prop.hand;
    const auto sampleTick = visual.inputTick;
    PhysicalStrike::Sweep line;
    const float units = visual.unitsPerMetre;
    if (!swing.Advance(sampleTick, {prop.item,prop.component}, visual.controllerWrist[h].position,
                       visual.trackingOffset[h], units, line)) return;
    ++state.view.propChecks;
    // Check the hand and the far rim of the held cylinder. Both paths
    // ignore only the held object and stop at the first obstruction.
    const auto centre = NativeHandTransfer::Item(visual.finalWrist[h], prop.socket, h, 1).position;
    const auto arm = Subtract(centre, visual.finalWrist[h].position);
    const float length = PhysicalStrike::Length(arm);
    const auto rim = length > .02f * units ? Add(centre, Scale(arm, .14f * units / length)) : centre;
    if (Contact(line, units, h, {}, prop.item) ||
        (swing.WeaponEnd(rim, units, line.momentum, line) && Contact(line, units, h, {}, prop.item)))
        swing.Contact(sampleTick);
}

void Strikes(const NativeHandsKL2::VisualFrame& visual, bool ready, const NativeThrowableKL2::Pair& props) {
    const auto sampleTick = visual.inputTick;
    auto& s = state;
    auto& v = s.view;
    World::EndPortableContact();
    for (auto& landing : s.landings) {
        if (!landing.gun) continue;
        Vec3 position;
        if (!World::FlightPosition(landing.gun, position)) { landing = {}; continue; }
        const auto dropped = landing.gun;
        if (landing.Advance(v.tick, position)) {
            World::EndPortableContact(dropped);
            ++v.landings;
            if ((!v.impactTick || v.tick - v.impactTick > 120) && (!v.landingTick || v.tick - v.landingTick > 160)) v.landingTick = v.tick;
        }
    }
    if (!World::Detail::physicsHits) return;
    PhysicalStrike::Sweep line;
    for (auto& flight : s.flights) {
        if (!flight.gun) continue;
        Vec3 position;
        if (!World::FlightPosition(flight.gun, position)) {
            flight = {};
            continue;
        }
        if (!flight.Advance(v.tick, position, line)) continue;
        ++v.flightChecks;
        if (Contact(line, flight.units, V::None, flight.gun)) flight = {};
    }
    for (unsigned h = 0; h < 2; ++h) {
        auto& swing = s.swings[h];
        auto& arc = s.arcs[h];
        const auto& grip = s.grip[h];
        const auto gun = v.slots.hand[h];
        if (props.hand[h].item) {
            arc={};
            if (!ready || !visual.controllerValid[h] || !grip.ready || !grip.held || gun) {
                swing = {};
                continue;
            }
            PortableStrike(visual, props.hand[h], swing);
            continue;
        }
        if (!ready || !visual.controllerValid[h] || !grip.ready || grip.pocket != V::None ||
            grip.released || (s.pickup[h].start && !s.pickup[h].attempts) || (gun ? !(v.held & (1u << h)) : !(v.freeHands & (1u << h))) ||
            (!gun && v.held && (v.beltClaim[h] || NativeHandsKL2::ForegripInReach(v.player,h) ||
                               NativeReloadKL2::HandGripActive(v.player,h)))) {
            swing = {};
            arc = {};
            continue;
        }
        const float units = visual.unitsPerMetre;
        const auto& wrist=visual.controllerWrist[h];
        const bool translating=swing.Advance(sampleTick,gun,wrist.position,visual.trackingOffset[h],units,line);
        bool rotating=false;
        if(gun){
            const auto axis=wrist.basis.right;
            const auto& base=visual.centre.basis;
            const auto tracked=Rotate(visual.trackingOrientation,{Dot(axis,base.right),Dot(axis,base.up),-Dot(axis,base.forward)});
            rotating=arc.Step(sampleTick,gun,wrist.position,tracked,axis,units);
        }else arc={};
        if((!translating&&!rotating)||swing.spent||(swing.hit&&sampleTick-swing.hit<260))continue;
        if(translating){
            ++v.swingChecks;
            if(Contact(line,units,h)){swing.Contact(sampleTick);continue;}
        }
        if(!gun)continue;
        NativeWeaponKL2::VisualSample sample;
        if(!NativeWeaponKL2::CaptureLaserMuzzle(visual,h==v.primary?1:0,sample)||
           sample.physicalHand!=h||sample.weapon!=gun.address)continue;
        const Vec3 tip{sample.muzzle[0],sample.muzzle[1],sample.muzzle[2]};
        PhysicalStrike::Sweep tipLine,span;
        bool moved=rotating&&arc.Tip(tip,units,tipLine);
        if(!translating&&!moved)continue;
        if(!translating)++v.swingChecks;
        const auto motion=moved?tipLine:line;
        const bool hadTip=swing.hasEnd;
        PhysicalStrike::Sweep travel;
        if(swing.WeaponEnd(tip,units,motion.momentum,travel)&&hadTip){tipLine=travel;moved=true;}
        if(!PhysicalStrike::Span(wrist.position,tip,units,motion,span))continue;
        bool clear=false;
        if(Contact(span,units,h,{},0,&clear)||(clear&&moved&&Contact(tipLine,units,h)))
            swing.Contact(sampleTick);
    }
}

void Tick(std::uintptr_t player) {
    auto& s = state;
    auto& v = s.view;
    const auto now = GetTickCount();
    const auto game = ReadGameplay();
    HandsIPC::Frame input;
    HandsIPC::Releases releases;
    const auto room = NativeAimKL2::SceneToken(player);
    std::uint32_t inv = 0, carry = 0;
    const bool active = game.valid && game.active && now - game.tick <= 100 && room && Read(player + 0xCEC, inv) && inv &&
        Read(player + 0x2D48, carry) && tracking.Open(GetCurrentProcessId()) &&
        tracking.Read(input, now, &releases) && input.present && input.mounted && HandsMath::ValidHeadReference(input.head);
    if (active && !carry)
        NativeThrowableKL2::CarryTick(player, input, releases);
    auto props = NativeThrowableKL2::CurrentCarry(player);
    // An actor-level carry belongs to a native script, never a VR hand.
    if (!active || carry) {
        if (!s.suspended) {
            Release();
            s.suspended = true;
            s.secondary = {};
            V::Suspend();
        }
        return;
    }
    if (v.player != player) {
        s = {};
        v.player = player;
    }
    const bool sameRoom = s.room == room && s.inventory == inv;
    // If native use/door animations outlast the initial settling period,
    // keep only an identity ticket. The working hand remains playable. A
    // release, transfer, different pool generation or timeout cancels it.
    for(unsigned h=0;h<2;++h){
        auto& ticket=s.missing[h];
        if(!ticket.gun)continue;
        const unsigned other=1-h;
        if(now-ticket.since>5000||v.slots.hand[h]||v.slots.hand[other]!=ticket.peer||
           ticket.hold!=releases.hold[h]||ticket.otherHold!=releases.hold[other]||
           props.hand[h].item||!HandsMath::ValidPose(input.hands[h])||
           !(input.grip[h]>ThrowMotion::Release)||!(input.grip[other]>ThrowMotion::Release)){
            ticket={};continue;
        }
        std::uintptr_t task=0;
        if(!HandsMath::ValidPose(input.hands[other])||!NativeWeaponKL2::RecoilSceneActive()||
           !D::GameAction(image,player,false,ReadBytes,task)||
           NativeReloadKL2::Active(player)||!Qualified(player,ticket.peer))continue;
        if(!Qualified(player,ticket.gun)&&!World::RecoverPair(player,ticket.gun,ticket.peer))continue;
        s.draws.request[h]={};s.pickup[h]={};s.handoff[h]={};
        for(auto& pocket:v.slots.pocket)if(pocket==ticket.gun)pocket={};
        v.slots.hand[h]=s.restore[h]=s.live[h]=ticket.gun;
        s.grip[h].ready=s.grip[h].held=true;s.hold[h]=ticket.hold;
        s.dirty=true;s.retryAt=now;v.ownershipTick=now;
        ticket={};
    }
    const bool previousPair=s.live[0]&&s.live[1]&&s.live[0]==v.slots.hand[0]&&s.live[1]==v.slots.hand[1];
    const bool returning = s.suspended || s.epoch != game.epoch ||
        s.scene != NativeWeaponKL2::RecoilSceneGeneration() || !sameRoom || now - s.lastTick > 180;
    // Allow the local controller and inventory to finish loading before
    // Scan discards an exact held reference. Never keep old draw permission.
    if ((returning || (previousPair && now-s.lastScan>=200)) && (s.live[0] || s.live[1])) {
        bool waiting=false;
        for(unsigned h=0;h<2;++h){
            const auto gun=v.slots.hand[h];
            if(!gun||gun!=s.live[h]||!s.hold[h]||s.hold[h]!=releases.hold[h]||
               !HandsMath::ValidPose(input.hands[h])||input.grip[h]<=ThrowMotion::Release||
               Qualified(player,gun))continue;
            std::uintptr_t task=0;
            if(previousPair&&NativeWeaponKL2::RecoilSceneActive()&&
               D::GameAction(image,player,false,ReadBytes,task)&&!NativeReloadKL2::Active(player)&&
               World::RecoverPair(player,gun,v.slots.hand[1-h])){
                s.restore[h]=gun;s.dirty=true;s.retryAt=now;
                continue;
            }
            waiting=true;
        }
        if(waiting){
            if(!s.settleSince)s.settleSince=now;
            if(now-s.settleSince<450){
                Release();s.suspended=true;V::Suspend();return;
            }
            if(previousPair)for(unsigned h=0;h<2;++h){
                const unsigned other=1-h;
                const auto gun=s.live[h],peer=s.live[other];
                if(!s.hold[h]||!s.hold[other]||s.hold[h]!=releases.hold[h]||
                   s.hold[other]!=releases.hold[other]||!HandsMath::ValidPose(input.hands[h])||
                   !(input.grip[h]>ThrowMotion::Release)||Qualified(player,gun)||!Qualified(player,peer))continue;
                s.missing[h]={gun,peer,s.hold[h],s.hold[other],now};
            }
        }
    }
    s.settleSince=0;
    if (s.inventory != inv) {
        s.inventory = inv;
        s.ammoGroups = {};
        s.reserveDirty = true;
    }
    const bool sameSpace = sameRoom && s.ack == input.recenterAck;
    s.room = room;
    const auto age = now - s.lastTick;
    const auto scene = NativeWeaponKL2::RecoilSceneGeneration();
    const unsigned resetFlags = (s.suspended ? 1u : 0u) | (s.epoch != game.epoch ? 2u : 0u) |
                                (s.scene != scene ? 4u : 0u) | (!sameSpace ? 8u : 0u) |
                                (age > 180 ? 16u : 0u);
    const bool reset = resetFlags != 0;
    s.epoch = game.epoch;
    s.scene = scene;
    s.ack = input.recenterAck;
    s.lastTick = now;
    s.suspended = false;
    v.tick = now;
    v.held = v.freeHands = 0;
    auto& slots = v.slots;
    if (reset) {
        s.ammoGroups.CaptureLive();
        for (auto& flight : s.flights) flight = {};
        for (auto& swing : s.swings) swing = {};
        for (auto& arc : s.arcs) arc = {};
        s.lastActor = 0;
        s.pickup[0] = s.pickup[1] = {};
        s.lastDrop[0] = s.lastDrop[1] = {};
        v.picked[0] = v.picked[1] = {};
        v.gapMs = s.lastScan ? age : 0;
        v.resetFlags = resetFlags;
        ++v.transitions;
        Release();
        s.secondary = {};
        for (unsigned h = 0; h < 2; ++h) {
            s.draws.request[h] = {};
            s.bodyCandidate[h] = s.bodyRebind[h] = {};
            s.repaired[h]={};
            s.handoff[h] = {};
            s.pending[h] = {};
            s.fromPocket[h] = {};
            s.confirm[h] = {};
            s.storedTick[h] = 0;
            v.target[h] = {};
            s.restore[h] = {};
            // A stream can retire the native hand before the inventory changes.
            // Resume only the same pool generation on the same local actor.
            const auto release = releases.side[h].tick;
            const bool opened = release && now - release < age;
            if (Qualified(player, slots.hand[h]) &&
                s.grip[h].ResumeInRoom(sameRoom, input.grip[h], HandsMath::ValidPose(input.hands[h]), age,
                                       V::Grip::FirstDrawGap(now - age, s.lastEquip[h]),
                                       !sameRoom || (resetFlags & 6u), opened, s.hold[h], releases.hold[h])) {
                if (returning && (!sameRoom || (resetFlags & 6u) || age > 1200)) s.restore[h] = slots.hand[h];
                continue;
            }
            s.grip[h] = {};
            slots.Return(h);
        }
    }
    if (reset || now - s.lastScan >= 200) {
        Scan(player);
        s.lastScan = now;
    }
    const auto position = [](const HandsIPC::Pose& p) -> Vec3 {
        return {p.position[0], p.position[1], p.position[2]};
    };
    NativeHandsKL2::VisualFrame visual;
    const bool visualReady = NativeHandsKL2::SnapshotVisual(visual) && visual.player == player &&
                             visual.recenterAck == s.ack && HandsIPC::Fresh(now, visual.tick) &&
                             HandsIPC::Fresh(now, visual.inputTick);
    std::uintptr_t action = 0;
    const bool idle =
        D::GameAction(image, player, false, ReadBytes, action) && !NativeReloadKL2::Active(player);
    v.action = 0;
    if (!idle) {
        std::uint32_t manager = 0, task = 0;
        if (Read(player + 0x19C, manager) && manager && Read(manager + 4, task) && task)
            Read(task + 4, v.action);
        if (!v.action)
            v.action = UINT32_MAX;
    }
    bool changed = reset;
    Vec3 wrist[2] = {position(input.hands[0]), position(input.hands[1])};
    bool opening[2]{};
    for (unsigned h = 0; h < 2; ++h) {
        opening[h] = !reset && s.grip[h].held && GripPose::Captured(input, h, releases.side[h]);
        if (opening[h]) wrist[h] = position(releases.side[h].hand);
    }
    const auto offset = Subtract(wrist[0], wrist[1]);
    const float distance2 = Dot(offset, offset);
    unsigned releasePocket[2]{};
    for (unsigned h = 0; h < 2; ++h) {
        auto& grip = s.grip[h];
        const auto& reference = opening[h] ? releases.side[h].head : input.head;
        const auto& q = reference.orientation;
        const auto back = Rotate({q[0], q[1], q[2], q[3]}, {0, 0, 1});
        const auto head = position(reference);
        const unsigned previous = grip.pocket;
        grip.Update(input.grip[h], head, wrist[h], back, HandsMath::ValidPose(input.hands[h]), now);
        if (props.hand[h].item) {
            grip.pressed = false;
            grip.pocket = grip.lastPocket = V::None;
            s.pickup[h] = {};
            s.draws.request[h] = {};
            s.handoff[1 - h] = {};
            continue;
        }
        releasePocket[h] = grip.ReleasePocket(head, wrist[h], back, now);
        if (s.pending[h].source && (!grip.ready || grip.held || !s.pending[h].Valid(slots, h, now))) {
            if (!grip.held && slots.hand[h] == s.pending[h].source) {
                slots.Return(h);
                changed = true;
            }
            s.pending[h] = {};
        }
        if (!grip.ready && slots.hand[h]) {
            // Tracking loss is never interpreted as a throw.
            if (slots.Return(h))
                changed = true;
            s.confirm[h] = {};
        }
        if (!reset && grip.ready && grip.pocket < 2 && previous != grip.pocket && !grip.released &&
            (slots.hand[h] || slots.pocket[grip.pocket]))
            s.CueAtPocket(h, Cue::Shoulder);
        if (!slots.hand[h] && grip.pocket == V::None && grip.ready)
            v.freeHands |= 1u << h;
    }
    // This callback precedes SimulationTick. Reserve the squeeze for the
    // magazine before a distant weapon or a throwable can take the free hand.
    bool magazine[2]{};
    const auto& q=input.head.orientation;
    const Vec3* reaching=nullptr;
    for(unsigned h=0;h<2;++h)
        if(!slots.hand[h]&&slots.hand[1-h]&&!props.hand[h].item&&HandsMath::ValidPose(input.hands[h]))
            reaching=&wrist[h];
    const auto beltAxis=Rotate({q[0],q[1],q[2],q[3]},{1,0,0});
    s.belt.Update(position(input.head),beltAxis,reset,reaching);
    v.controllerTick=input.tick;
    for (unsigned h=0;h<2;++h) {
        const auto local=s.belt.Reach(wrist[h],position(input.head),beltAxis);
        const auto gun=slots.hand[1-h];
        const auto& grip=s.grip[h];
        auto& claim=v.beltClaim[h];
        v.controllerGrip[h]=input.grip[h];
        v.beltLocal[h]=local;
        const bool available=!reset&&!slots.hand[h]&&gun&&!props.hand[h].item&&grip.ready&&
            grip.held&&grip.pocket==V::None&&HandsMath::ValidPose(input.hands[h]);
        // Non-idle actions (including being down) block native attachment
        // edits, but handling a spare changes no native hand attachment.
        if(!available||claim!=gun)claim={};
        const auto& target=v.target[h];
        const bool aimed=target.item&&now-target.tick<=130;
        bool nearObject=false;
        if(aimed&&visualReady&&visual.controllerValid[h]){
            const auto d=Subtract(target.position,visual.controllerWrist[h].position);
            const auto reach=.34f*visual.unitsPerMetre;
            nearObject=Dot(d,d)<=reach*reach;
        }
        if(s.beltReach[h].Try(local,grip.pressed,available&&!claim,nearObject,now)&&
           NativeReloadKL2::ReserveBeltGrip(player,gun.address,gun.reference,h,local,grip.pressed,aimed,nearObject)){
            claim=gun;
            v.beltPress[h]=now;
            s.pickup[h]={};
        }
        magazine[h]=bool(claim);
    }
    s.draws.Update(slots, s.grip, now);
    s.draws.CabinDraw(slots,s.grip,now,[&](Item gun){return InCabin(player,gun);});
    // Reserve contact at the handle before world pickup. A support grip
    // or a hand holding a magazine must not take ownership of the weapon.
    bool transfer[2]{};
    for (unsigned h = 0; h < 2; ++h) {
        const unsigned other = 1 - h;
        const bool available = !props.Mask() && slots.hand[h] && !slots.hand[other] && s.grip[h].ready &&
                               (s.grip[h].held || s.grip[h].released) && s.grip[other].ready &&
                               s.grip[other].held && s.grip[other].pocket == V::None &&
                               s.draws.request[other].slot == V::None && distance2 <= .21f * .21f &&
                               !magazine[other] && !NativeReloadKL2::HandGripActive(player, other) &&
                               !NativeHandsKL2::ForegripInReach(player, other);
        transfer[h] = s.handoff[h].Reach(slots.hand[h], distance2, available, now);
    }
    const auto failed = [&](unsigned reason) {
        v.reason = reason;
        ++v.failed;
    };
    const auto drop = [&](unsigned hand, Item leaving, Vec3 origin, Vec3 speed, Item resident = {}, const Basis* basis = nullptr) {
        if (World::RouteReserve(player, slots, leaving, s.ammoGroups, true))
            v.stored[0] = v.stored[1] = {};
        if (!World::Drop(player, hand, leaving.address, origin, speed, visual.unitsPerMetre, resident, basis))
            return false;
        s.landings[s.landingIndex++ % std::size(s.landings)] = {leaving, now, now, visual.unitsPerMetre, origin.y};
        return true;
    };
    // Process releases first. A fresh press at the other wrist can transfer
    // the gun in the same sample without dropping an intermediate world item.
    for (unsigned h = 0; h < 2; ++h) {
        const auto& grip = s.grip[h];
        const auto item = slots.hand[h];
        auto& pending = s.pending[h];
        if (!item || (!grip.released && !pending.source))
            continue;
        Release();
        s.confirm[h] = {};
        s.fromPocket[h] = {};
        const auto release = GripPose::Resolve(visual, h, input,
            opening[h] ? releases.side[h] : HandsIPC::ReleaseSample{});
        const auto pos = release.controller.position;
        const unsigned pocket = pending.source ? pending.slot : releasePocket[h];
        // A free throw has no moving collision body in the scripted cabin.
        // Keep the original instance, chamber, magazine and shared reserve.
        // Intentional handoffs and explicit empty shoulder stows run normally.
        const auto returnSafely = [&](){
            pending={};
            if(slots.Return(h)){
                ++v.stows;
                ++v.cabinReturns;
                s.CueAtPocket(h,Cue::Stow);
            }
            // If both pockets filled, the ungripped hand is a hidden
            // reservation until a fresh squeeze, just as on tracking loss.
            changed=true;
        };
        if (pocket < 2) {
            const auto resident = slots.pocket[pocket];
            if(resident&&(InCabin(player,resident)||InCabin(player,item))){
                returnSafely();
                continue;
            }
            if (resident) {
                // A reload or a missing rendered wrist must never turn a
                // shoulder release into a throw of the incoming gun.
                if (!idle || !visualReady || !visual.controllerValid[h] || !Active(player)) {
                    if (!pending.source) {
                        pending = {item, resident, pocket, now};
                        ++v.delayed;
                    }
                    continue;
                }
                pending = {};
                unsigned moved = 0;
                const auto result = World::StackAmmo(player, item, resident, moved);
                if (result == World::StackResult::Stacked || result == World::StackResult::Consumed) {
                    slots.Remove(h);
                    if (result == World::StackResult::Stacked) {
                        if (moved) {
                            ++v.ammoStacks;
                            v.roundsStacked += moved;
                            v.ammoSoundTick = now;
                        }
                        v.stored[pocket] = {};
                        v.feedback.Emit(h, Cue::Stow); // The worker handles the ammo cue separately.
                    } else {
                        failed(8);
                    }
                    changed = true;
                    NativeHandsKL2::NativeOwnershipChanged();
                    continue;
                }
                if (result != World::StackResult::Different || !Active(player) || !Qualified(player, item) ||
                    !drop(h, resident, pos, {}, resident)) {
                    failed(9);
                    slots.Return(h);
                    changed = true;
                    continue;
                }
                s.lastDrop[h] = resident;
                s.dropTime[h] = now;
                ++v.drops;
                NativeHandsKL2::NativeOwnershipChanged();
            }
            if (slots.Stow(h, pocket, resident)) {
                ++v.stows;
                s.CueAtPocket(h, Cue::Stow);
            }
            changed = true;
            continue;
        }
        if (pocket == V::None && transfer[h] && slots.Transfer(h)) {
            s.lastEquip[1-h] = now;
            s.pickup[1-h] = {};
            v.primary = 1 - h;
            s.confirm[1 - h] = item;
            changed = true;
            continue;
        }
        if(InCabin(player,item)){
            returnSafely();
            continue;
        }
        const bool pose = visualReady && visual.controllerValid[h];
        CameraPose gunPose{};
        bool aligned = false;
        if (pose) {
            const auto last = NativeWeaponKL2::SnapshotVisualDiagnostics();
            for (const auto& gun : last.latest) {
                if (!gun.valid || gun.player != player || gun.weapon != item.address || gun.physicalHand != h ||
                    gun.recenterAck != visual.recenterAck || gun.rigModel != visual.model || gun.rigRest != visual.rest ||
                    now - gun.tick > 140) continue;
                const auto axis = [&](unsigned i) {
                    return Vec3{gun.gripBasisFUR[i],gun.gripBasisFUR[i+1],gun.gripBasisFUR[i+2]};
                };
                const auto& p = gun.gripPositionMetres;
                const CameraPose socket{{axis(0),axis(3),axis(6)}, Scale({p[0],p[1],p[2]}, visual.unitsPerMetre)};
                if (!ValidatePose(socket,.05f) || Dot(socket.position,socket.position) >
                    .45f*.45f*visual.unitsPerMetre*visual.unitsPerMetre) continue;
                gunPose = NativeWeaponKL2Math::ToWorld(release.wrist,socket);
                aligned = ValidatePose(gunPose,.05f);
                break;
            }
        }
        const auto origin = aligned ? gunPose.position : pos;
        if (pose && idle && Active(player) && Qualified(player, item) &&
            drop(h, item, origin, release.velocity, {}, aligned ? &gunPose.basis : nullptr)) {
            if (aligned) ++v.alignedDrops;
            if (s.flights[s.flightIndex].Start(item, origin, release.velocity, now, visual.unitsPerMetre))
                s.flightIndex = (s.flightIndex + 1) % std::size(s.flights);
            s.lastDrop[h] = item;
            s.dropTime[h] = now;
            slots.Remove(h);
            ++v.drops;
            NativeHandsKL2::NativeOwnershipChanged();
        } else {
            failed(!pose ? 1 : !idle ? 2 : 3);
            // Leave an object recoverable when a scripted action has taken
            // the attacher. Never substitute the occupied pocket's object.
            slots.Return(h);
        }
        changed = true;
    }
    const auto pickupAim = [&](const CameraPose& controller) {
        World::PickupAim aim;
        aim.scene=s.scene;
        for(unsigned h=0;h<2;++h)aim.reserved[h]=slots.hand[h]?slots.hand[h]:s.missing[h].gun;
        aim.forward = controller.basis.right;
        for (unsigned i = 0; i < 2; ++i)
            if (now - s.dropTime[i] <= 1600)
                aim.recent[i] = s.lastDrop[i];
        aim.clear = [](std::uintptr_t actor, Vec3 from, Vec3 to, float units, std::uintptr_t gun) {
            NativeAimKL2::StrikeContact hit;
            if (!NativeAimKL2::TraceStrike(actor, from, to, units, gun, hit))
                return false;
            const auto remaining = Subtract(to, hit.point);
            return !hit.blocked || Dot(remaining, remaining) <= .12f * .12f * units * units;
        };
        return aim;
    };
    for (unsigned h = 0; h < 2; ++h) {
        const auto& grip = s.grip[h];
        auto& target = v.target[h];
        if (slots.hand[h] || props.hand[h].item || !visualReady || !visual.controllerValid[h] ||
            !idle || !grip.ready || magazine[h] || grip.pocket != V::None || transfer[1-h]) target = {};
        else if (!grip.held && now - s.previewTime[h] >= 56 && now - s.previewTime[1-h] >= 16) {
            s.previewTime[h] = now;
            target = {};
            const auto pose = GripPose::Resolve(visual, h, input);
            const auto& controller = pose.controller;
            if (Active(player)&&!NativeReloadKL2::HandGripActive(player,h)&&
                !(slots.hand[1-h]&&NativeHandsKL2::SupportGripHeld(player,slots.hand[1-h].address,h))) {
                auto aim = pickupAim(controller);
                aim.preview = &target;
                std::uintptr_t ignored = 0;
                World::Pickup(player, h, controller.position, visual.unitsPerMetre,
                              NativeHudKL2::WeaponPickupAvailable(player), ignored, aim);
                V::PickupTarget prop;
                if (World::PortableTarget(player,controller.position,aim.forward,visual.unitsPerMetre,prop,aim) &&
                    prop.item.address!=props.hand[1-h].item) {
                    if(World::PreferPortable(target,prop,controller.position))target=prop;
                }
                // Suppress only the preview, never the actual catch.
                for(unsigned i=0;i<2;++i)
                    if(target.item==s.lastDrop[i]&&now-s.dropTime[i]<500)target={};
                if(target.item)target.tick=now;
            }
        }
        if (props.hand[h].item) continue;
        auto& intent = s.draws.request[h];
        auto& pickup = s.pickup[h];
        if(magazine[h]){pickup={};continue;}
        auto& press = pickup.start;
        if (grip.pressed && grip.pocket == V::None && !intent.item)
            pickup = {now};
        if (!grip.ready || !grip.held || grip.pocket != V::None || intent.item || slots.hand[h] ||
            transfer[1 - h] || now - press > 260 || (press && NativeReloadKL2::HandGripActive(player, h)))
            press = 0;
        if (!grip.pressed && !press && !intent.item)
            continue;
        if (slots.hand[h]) {
            changed = true;
            intent = {};
            continue;
        }
        if (!idle || !Active(player)) {
            if (grip.pressed && intent.item)
                ++v.delayed;
            continue;
        }
        const unsigned other = 1 - h;
        if (intent.item) {
            const auto draw = intent;
            intent = {};
            if (!draw.Valid(slots, grip, now) || !Qualified(player, draw.item) || !slots.Draw(h, draw.slot))
                continue;
            s.fromPocket[h] = draw.item;
            ++v.draws;
        } else {
            // The camera and socket need a valid solve, but the current Grip
            // edge need not wait for the next rendered stereo pair.
            if (!press || !visualReady || !visual.controllerValid[h])
                continue;
            const auto take = GripPose::Resolve(visual, h, input);
            // Waiting for a replacement magazine leaves the free hand usable.
            // A grip already taken by the fore-end or slide stays reserved.
            const auto& controller = take.controller;
            auto aim = pickupAim(controller);
            if (!pickup.Scan(now, controller.position, aim.forward, visual.unitsPerMetre)) continue;
            if (NativeReloadKL2::HandGripActive(player,h)||
                (slots.hand[other]&&NativeHandsKL2::SupportGripHeld(player,slots.hand[other].address,h))){
                pickup={};
                continue;
            }
            const bool shown=target.item&&now-target.tick<=130;
            const auto distance2To=[&](const V::PickupTarget& t){
                const auto d=Subtract(t.position,controller.position);
                return Dot(d,d)/(visual.unitsPerMetre*visual.unitsPerMetre);
            };
            V::PickupTarget prop;
            const bool portable=World::PortableTarget(player,controller.position,aim.forward,visual.unitsPerMetre,prop,aim)&&
                prop.item.address!=props.hand[other].item;
            const bool foregrip=slots.hand[other]&&NativeHandsKL2::ForegripInReach(player,h);
            // A close hand contact supersedes an old remote preview. Never
            // let the distant ray take an object while grabbing the fore-end.
            bool preferProp=portable&&(!foregrip||distance2To(prop)<=.30f*.30f);
            if(preferProp){
                auto probe=aim;
                V::PickupTarget gun;
                probe.preview=&gun;
                probe.contactOnly=foregrip;
                std::uintptr_t ignored=0;
                World::Pickup(player,h,controller.position,visual.unitsPerMetre,
                              NativeHudKL2::WeaponPickupAvailable(player),ignored,probe);
                preferProp=World::PreferPortable(gun,prop,controller.position);
                if(!preferProp){target=gun;target.tick=now;}
            }
            if(preferProp){
                if(NativeThrowableKL2::TryTake(player,h,visual,take.wrist,prop.item.address,prop.item.reference)){
                    pickup={};
                    v.freeHands&=~(1u<<h);
                    s.handoff[other]={};
                    v.Picked(h,prop,now);
                    target={};
                    props=NativeThrowableKL2::CurrentCarry(player);
                    continue;
                }
                if(shown&&target.portable)continue;
            }
            aim.contactOnly=foregrip||(shown&&target.portable);
            aim.preferTouch=true;
            if(shown&&!target.portable)aim.displayed=target.item;
            V::PickupTarget taken;
            aim.taken=&taken;
            std::uintptr_t found = 0;
            if (!World::Pickup(player, h, controller.position, visual.unitsPerMetre,
                               NativeHudKL2::WeaponPickupAvailable(player), found, aim)) {
                if (aim.displayed) target = {};
                continue;
            }
            target = {};
            press = 0;
            const auto item = Identify(player, found);
            if (!item || slots.Contains(item)) {
                failed(5);
                continue;
            }
            slots.hand[h] = item;
            if(taken.item==item)v.Picked(h,taken,now);
            ++v.pickups;
        }
        s.confirm[h] = slots.hand[h];
        s.lastEquip[h] = now;
        if (!slots.hand[other])
            v.primary = h;
        changed = true;
    }
    const auto mask = slots.HeldMask(s.grip);
    const unsigned preferred = V::Slots::Leader(mask, v.primary);
    if (v.primary != preferred) {
        v.primary = preferred;
        changed = true;
    }
    const auto reload = VRBridge::ReadPickup();
    if (!reload.valid || reload.hand >= 2) s.offhandButton = {};
    if (idle && reload.valid && reload.hand < 2 && (mask & (1u << reload.hand)) && v.primary != reload.hand) {
        const auto gun = slots.hand[reload.hand];
        if (!s.offhandButton && !changed && mask == 3 && std::int32_t(reload.tick - v.ownershipTick) >= 0 &&
            NativeReloadKL2::EjectOffhand(player, gun.address, gun.reference, reload.hand))
            s.offhandButton = gun;
        if (!s.offhandButton && !NativeReloadKL2::IndependentEject()) {
            // Only stock reloads require promotion. A missing wrist or
            // loader in physical mode must not detach both guns.
            v.primary = reload.hand;
            changed = true;
        }
    }
    const auto main = mask ? slots.hand[v.primary] : Item{},
               off = mask == 3 ? slots.hand[1 - v.primary] : Item{};
    if (changed) {
        v.ownershipTick = now;
        s.dirty = true;
        s.retryAt = now;
    }
    // A successful native attach does not prove a visible eye mesh. If
    // both tracked wrists are in front and only one twin has drawn for
    // several scans, repair just the missing link once per disappearance.
    if(!changed&&!s.dirty&&idle&&mask==3&&visualReady&&s.lastScan==now&&
       v.ammo[0].item==slots.hand[0]&&v.ammo[1].item==slots.hand[1]&&
       v.ammo[0].selection&&v.ammo[0].selection==v.ammo[1].selection&&
       now-v.ownershipTick>=700){
        const auto seen=VrWeaponDrawsKL2::Drawn(player,s.scene,now,slots.hand);
        for(unsigned h=0;h<2;++h){
            if(seen&(1u<<h)){s.repaired[h]={};continue;}
            const unsigned side=h==v.primary?1:0;
            if(!seen||s.repaired[h]==slots.hand[h]||!visual.controllerValid[h]||
               !visual.availableForMesh[h]||!Attached(player,side,slots.hand[h])||
               (s.lastRebind[side]&&now-s.lastRebind[side]<1200))continue;
            const auto d=Subtract(visual.finalWrist[h].position,visual.centre.position);
            const float forward=Dot(d,visual.centre.basis.forward);
            if(!(forward>.10f*visual.unitsPerMetre&&forward*forward>.55f*Dot(d,d)))continue;
            s.repaired[h]=s.restore[h]=slots.hand[h];
            s.dirty=true;s.retryAt=now;
        }
    }
    const bool sync = s.dirty && idle && static_cast<std::int32_t>(now - s.retryAt) >= 0 && Active(player);
    if (sync) {
        s.dirty = false;
        s.retryAt = now + 200;
    }
    if (!main && sync) {
        // Keep the original primary available for the game's action logic.
        // Retire a second attacher so it cannot interfere with cutscenes or
        // become the engine's fallback "current weapon" during a later swap.
        std::uint32_t right = 0, left = 0;
        if (Raw(player, 0, left) && left && Raw(player, 1, right) && slots.Contains(Identify(player, left))) {
            const auto fallback = Identify(player, right ? right : left);
            if (slots.Contains(fallback) && !SetHands(player, fallback, {})) {
                failed(7);
                s.dirty = true;
            }
        }
    }
    if (main) {
        if (sync) {
            const bool ok=SetHands(player,main,off);
            if (!ok) {
                failed(6);
                s.dirty=true;
            }
            // A partial native attach is retried by the normal sync. Do
            // not repeatedly detach the other, already working weapon.
            for(unsigned side=0;side<2;++side){
                const unsigned h=side?v.primary:1-v.primary;
                if(ok||!s.restore[h]||s.lastRebind[side]==now)s.restore[h]={};
            }
        }
        if (slots.hand[v.primary] == main && Attached(player, 1, main)) {
            v.held = 1u << v.primary;
            if (off && slots.hand[1 - v.primary] == off && s.grip[1 - v.primary].ready &&
                s.grip[1 - v.primary].held && Attached(player, 0, off))
                v.held = 3;
        }
        // A native action may finish after a release, or take an attacher
        // between ticks. Retry only while a tracked grip still requests it.
        if (v.held != mask && !s.dirty) {
            s.dirty = true;
            s.retryAt = now + 200;
        }
    }
    // Both stock and physical reloads see this balance before SimulationTick.
    s.reserveDirty |= changed || sync;
    if (s.reserveDirty && idle && main && (v.held & (1u << v.primary)) && !s.dirty) {
        World::RouteReserve(player, slots, main, s.ammoGroups, false);
        v.stored[0] = v.stored[1] = {};
        s.reserveDirty = false;
    }
    // Confirm only after the engine has attached the requested item.
    for (unsigned h = 0; h < 2; ++h) {
        if ((v.held & (1u << h)) && s.confirm[h] && s.confirm[h] == slots.hand[h]) {
            if (s.fromPocket[h] == s.confirm[h])
                s.CueAtPocket(h, Cue::Draw);
            else
                v.feedback.Emit(h, Cue::Draw);
            s.fromPocket[h] = {};
            s.confirm[h] = {};
        }
        if (slots.hand[h] || s.draws.request[h].item || transfer[1 - h])
            v.freeHands &= ~(1u << h);
    }
    for (unsigned h=0;h<2;++h) {
        s.hold[h]=slots.hand[h] && s.grip[h].held ? releases.hold[h] : 0;
        if(!s.hold[h] || slots.hand[h]!=s.restore[h])s.restore[h]={};
        if(!s.hold[h] || slots.hand[h]!=s.live[h])s.live[h]={};
        if(v.held&(1u<<h)){
            s.live[h]=slots.hand[h];
            s.lastNative[h==v.primary?1:0]=slots.hand[h];
        }
    }
    v.portableHand = props.hand[0].item ? 0u : props.hand[1].hand;
    // An open well or a loaded magazine awaiting a rack is not a
    // captured hand. Only the actual mechanism grip blocks that hand.
    Strikes(visual, visualReady && idle && !reset, props);
    Publish();
    // A stow/draw can reuse the same native attachment. Invalidate the
    // old solve only when the published hand assignment actually changed.
    if (changed) NativeHandsKL2::NativeOwnershipChanged();
    // The main gun can be in a verified reload while the other gun is
    // independent. Do not switch attachers or touch the reloading item.
    const bool mainReload = v.held == 3 && v.action == 13 && NativeReloadKL2::Active(player);
    IndependentFire(player, visual, visualReady && (idle || mainReload), props);
}
} // namespace Inventory
