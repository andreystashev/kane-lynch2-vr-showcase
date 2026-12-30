#include "vr_inventory_kl2.hpp"
#include "controller_input.hpp"
#include "weapon_hands/physical_strike.hpp"
#include <cstdio>
#include <cstdlib>
using namespace VrInventoryKL2;
static int checks;
static void Check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", message);
        std::exit(1);
    }
    ++checks;
}
static void CheckHandActions() {
    const Item a{101, 1}, b{102, 2}, c{103, 3};
    Check(SamePair(a,b,a,b,true,true,true,false)&&SamePair(b,a,b,a,true,true,false,true),
          "same-model siblings can recover in either hand");
    Check(!SamePair(a,b,b,a,true,true,true,true)&&!SamePair(a,b,{101,17},b,true,true,true,true)&&
          !SamePair(a,b,a,c,true,true,true,true)&&!SamePair(a,b,a,b,false,true,true,true)&&
          !SamePair(a,b,a,b,true,false,true,true)&&!SamePair(a,b,a,b,true,true,false,false),
          "reject changed references, swapped instances, different rows and distant world pickups");
    Check(CabinGun(a,1,43,true)&&!CabinGun(a,2,43,true)&&!CabinGun(a,1,40,true)&&
          !CabinGun(a,1,43,false)&&!CabinGun({},0,43,true),"only the current passenger gun in a verified cabin");
    for(unsigned hand=0;hand<2;++hand)for(unsigned pocket=0;pocket<2;++pocket){
        Slots passenger;
        Check(passenger.Store(a,pocket)&&passenger.Draw(hand,pocket)&&passenger.Return(hand)&&
              passenger.pocket[pocket]==a&&!passenger.hand[hand],"L09 release retains the original instance after cross draw");
        Check(passenger.Draw(hand,pocket)&&passenger.Store(b,pocket)&&passenger.Return(hand)&&
              passenger.pocket[1-pocket]==a&&passenger.pocket[pocket]==b,"L09 return leaves an occupied pocket alone");
        Check(passenger.Draw(hand,1-pocket)&&passenger.Store(c,1-pocket)&&!passenger.Return(hand)&&
              passenger.hand[hand]==a&&passenger.pocket[pocket]==b&&passenger.pocket[1-pocket]==c,
              "full shoulders never delete or drop the passenger gun");
    }
    {
        Slots single;single.Store(a,1);DrawQueue draws;
        Grip hands[2]{};hands[0].Update(0,{},{},{0,0,1},true);hands[0].held=hands[0].pressed=true;hands[0].pocket=0;
        draws.Update(single,hands,100);
        draws.CabinDraw(single,hands,100,[](Item){return false;});
        Check(!draws.request[0].item,"no mirrored empty shoulder draw outside the cabin");
        draws.CabinDraw(single,hands,100,[&](Item item){return item==a;});
        Check(draws.request[0].Valid(single,hands[0],100)&&draws.request[0].slot==1,"empty shoulder reaches the one real gun");
        draws={};hands[1]=hands[0];hands[1].pocket=1;
        draws.Update(single,hands,150);draws.CabinDraw(single,hands,150,[](Item){return true;});
        Check(!draws.request[0].item&&draws.request[1].item==a,"direct hand wins simultaneous requests");
    }
    Slots s;
    s.Store(a, 0);
    s.Store(b, 1);
    Check(s.Draw(0, 1) && s.Draw(1, 0) && s.Return(0) && s.Return(1) && s.pocket[0] == a && s.pocket[1] == b,
          "both cross draws return to their original shoulders after a pause");
    Check(s.Draw(0, 1) && s.Transfer(0) && s.Return(1) && s.pocket[1] == b,
          "handoff keeps the source shoulder");
    Check(s.Draw(0, 0) && !s.Stow(0, 1) && !s.Stow(0, 1, c) && s.hand[0] == a && s.pocket[1] == b,
          "replacement requires the exact ejected resident even with a spare pocket");
    const PendingStow pending{a, b, 1, 100};
    Check(pending.Valid(s, 0, 930) && !pending.Valid(s, 0, 951), "defer for a short animation only");
    Check(s.Stow(0, 1, b) && s.pocket[1] == a && !s.pocket[0] && !pending.Valid(s, 0, 105),
          "an ejected resident never teleports into the opposite shoulder");
    Check(s.Store(b, 0), "recover ejected item separately");
    s.hand[0] = c;
    Check(!s.Stow(0, 1) && s.hand[0] == c && s.pocket[0] == b && s.pocket[1] == a,
          "full pockets preserve every item");
    Check(s.Stow(0, 1, a) && s.pocket[1] == c && s.pocket[0] == b, "full shoulder swap");
    View view;
    view.slots = s;
    view.player = 42;
    view.tick = 10;
    view.stored[1] = {c, 7, 15, 2, 4};
    Check(view.PocketAmmoFor(1, 42, 30) && !view.PocketAmmoFor(0, 42, 30) &&
              !view.PocketAmmoFor(1, 41, 30) && !view.PocketAmmoFor(1, 42, 150), "same-side shoulder only");
    Check(view.slots.Draw(0, 1) && !view.PocketAmmoFor(1, 42, 30) &&
              view.slots.hand[0] == c, "cross draw clears the original shoulder");
    Handoff contact;
    Check(contact.Reach(a, .01f, true, 100) && contact.Reach(a, .04f, true, 190),
          "moving wrists keep a recent handle grip");
    Check(!contact.Reach(a, .04f, true, 225) && !contact.Reach(b, .04f, true, 110),
          "contact expires and never follows another gun");
    Check(contact.Reach(a, .01f, true, 300) && !contact.Reach(a, .01f, false, 305) &&
              !contact.Reach(a, .04f, true, 310),
          "support hand takes priority and clears contact");

    for (unsigned slot = 0; slot < 2; ++slot) {
        DrawQueue queue;
        Grip g[2]{};
        const Vec3 head{0, 1.7f, 0}, back{0, 0, 1};
        Vec3 shoulder{slot ? .27f : -.27f, 1.56f, .17f};
        for (auto& grip : g) {
            grip.Update(0, head, shoulder, back, true, 1);
            grip.Update(1, head, shoulder, back, true, 10);
        }
        queue.Update(s, g, 10);
        Check(queue.request[slot].item == s.pocket[slot] && !queue.request[1 - slot].item,
              "only one hand reserves a contested draw");
        const auto pending = queue.request[slot];
        Check(pending.Valid(s, g[slot], 660) && !pending.Valid(s, g[slot], 661), "deferred pickup deadline");
        ++s.pocket[slot].reference;
        Check(!pending.Valid(s, g[slot], 60), "delayed press cannot take a recycled object");
        --s.pocket[slot].reference;
        shoulder.z = .025f;
        g[slot].Update(1, head, shoulder, back, true, 110);
        shoulder.z = -.02f;
        g[slot].Update(0, head, shoulder, back, true, 130);
        Check(g[slot].ReleasePocket(head, shoulder, back, 130) == slot,
              "small release overshoot stays in holster");
        Check(g[slot].ReleasePocket(head, shoulder, back, 220) == None &&
                  g[slot].ReleasePocket(head, {0, 1.5f, -.5f}, back, 130) == None,
              "slow exit and throws stay outside");
        g[1 - slot].pressed = false;
        queue.Update(s, g, 130);
        Check(!queue.request[slot].item && !queue.request[1 - slot].item,
              "release cancels pending draw and cannot give it to a stale grip");
    }
}
static void CheckFeedback() {
    InventoryFeedback::SoundEvent sound;
    unsigned attempts = 0;
    auto play = [&]{ return ++attempts != 1; };
    sound.Update(0, 10, play);
    sound.Update(100, 110, play);
    sound.Update(100, 120, play);
    sound.Update(100, 165, play);
    sound.Update(100, 220, play);
    Check(attempts == 2, "retry an unavailable ammo sound once it becomes available");
    sound.Update(240, 260, play);
    sound.Update(300, 900, play);
    Check(attempts == 3, "play a second deposit independently and skip stale events");
    using namespace InventoryFeedback;
    Signals events;
    Reader receiver;
    unsigned taps[2]{};
    auto send = [&](unsigned hand, Pulse pulse) { taps[hand] += pulse.milliseconds; };
    events.Emit(1, Cue::Draw);
    receiver.Update(events.bits, 10, 3, send);
    Check(!taps[0] && !taps[1], "no old haptic replay on focus");
    events.Emit(0, Cue::Shoulder);
    events.Emit(1, Cue::Stow);
    receiver.Update(events.bits, 20, 3, send);
    receiver.Update(events.bits | 0x7ffff, 21, 3, send);
    Check(taps[0] == 20 && taps[1] == 44, "two independent pulses and no repeat on input change");
    events.Emit(0, Cue::Shoulder);
    receiver.Update(events.bits, 100, 3, send);
    events.Emit(1, Cue::Draw);
    receiver.Update(events.bits, 110, 1, send);
    receiver.Update(events.bits, 120, 3, send);
    Check(taps[0] == 20 && taps[1] == 44, "no buzz at pocket boundary or on reconnect");
    for (unsigned i = 0; i < 24; ++i) {
        events.Emit(0, Cue::Draw);
        receiver.Update(events.bits, 130 + i, 3, send);
    }
    Check(taps[0] == 20 + 24 * 32 && taps[1] == 44 && !(events.bits & 0x8007ffffu),
          "sequence wraps without altering control flags");
}
static void CheckStrikes() {
    using namespace PhysicalStrike;
    Sweep line;
    Swing s;
    const Item gun{34, 55};
    Check(!s.Advance(100, {}, {}, {}, 100, line), "first pose is not a punch");
    Check(!s.Advance(125, {}, {10,0,0}, {}, 100, line), "walking does not count");
    Check(!s.Advance(145, {}, {14,0,0}, {.04f,0,0}, 100, line), "short tracking jitter");
    Check(s.Advance(165, {}, {20,0,0}, {.1f,0,0}, 100, line) && line.direction.x > .99f &&
          line.to.x > 30 && line.momentum > 6, "deliberate punch sweeps the knuckles");
    s.Contact(165);
    Check(!s.Advance(185, {}, {28,0,0}, {.18f,0,0}, 100, line), "one contact per swing");
    Check(!s.Advance(505, gun, {40,0,0}, {.3f,0,0}, 100, line), "no stale sweep after pickup or pause");
    Check(s.Advance(535, gun, {49,0,0}, {.39f,0,0}, 100, line) &&
          s.WeaponEnd({49,0,50},100,line.momentum,line) && line.from.x == 49 && line.to.z > 50,
          "weapon sweep uses the actual current muzzle");
    Check(s.WeaponEnd({58,0,50},100,13,line) && line.from.z == 50, "muzzle sweeps between poses");
    Check(!s.Advance(550, gun, {100,0,0}, {.39f,0,0}, 100, line), "snap turn cannot punch");
    Check(!s.Advance(570, gun, {200,0,0}, {1.39f,0,0}, 100, line), "tracking jump cannot punch");
    float fraction = 2;
    Vec3 axis;
    Check(BodyPoint({-30,105,0},{-18,105,0},{},175,fraction,axis) && axis.y == 105, "sweep touches torso");
    Check(!BodyPoint({-30,105,0},{-18,105,0},{40,0,0},175,fraction,axis), "farther actor cannot steal contact");
    fraction = 2;
    Check(BodyPoint({0,200,0},{0,169,0},{},175,fraction,axis), "vertical swing at head");
    fraction = 2;
    Check(!BodyPoint({0,200,0},{0,184,0},{},175,fraction,axis), "no hit over head");
    Check(!BodyPoint({-40,100,30},{40,100,30},{},175,fraction,axis), "off-axis near miss");
    for(unsigned i=0;i<16;++i){
        const float angle=i*.39269908f;
        const Vec3 across{std::cos(angle),0,std::sin(angle)},forward{-across.z,0,across.x};
        const auto point=[&](float x,float z){return Add({0,114,0},Add(Scale(across,x),Scale(forward,z)));};
        Swing punch;
        Check(!punch.Advance(100,{},point(-12,31),{},100,line)&&
              !punch.Advance(120,{},point(-8,31),Scale(across,.04f),100,line)&&
              punch.Advance(140,{},point(-4,31),Scale(across,.08f),100,line),
              "short hook qualifies in every horizontal direction");
        fraction=2;
        Check(BodyPoint(line.from,line.to,{},175,fraction,axis,line.padding)&&
              Length(Subtract(line.from,point(-12,31)))<.001f,"knuckle width and early contact survive arc direction");
        Sweep body;
        Check(Span(point(0,-48),point(0,48),100,line,body)&&Dot(body.direction,across)>.999f,
              "sideways barrel impact follows swing not bore");
        fraction=2;
        Check(BodyPoint(body.from,body.to,{},175,fraction,axis,body.padding),
              "middle of the weapon strikes when both ends miss");
        Arc arc;
        const auto turned=Add(Scale(forward,.98f),Scale(across,.1989975f));
        Check(!arc.Step(1,gun,point(0,-48),forward,forward,100)&&
              arc.Step(21,gun,point(0,-48),turned,turned,100)&&
              arc.Tip(Add(point(0,-48),Scale(turned,50)),100,line)&&Dot(line.direction,across)>.98f,
              "a turning wrist alone can swing a long gun");
        Check(!arc.Step(41,gun,point(0,-48),turned,across,100)&&
              !arc.Step(61,gun,point(0,-48),turned,Scale(across,-1),100),
              "stick turn without physical wrist movement never strikes");
        Check(!arc.Step(81,{36,66},point(0,-48),across,across,100)&&
              !arc.Step(300,{36,66},point(0,-48),turned,turned,100),
              "new item and tracking gaps reset the arc");
    }
    Landing fall{gun,10,10,100,100};
    Check(!fall.Advance(40,{0,94,0})&&!fall.Advance(55,{0,94,0}), "no sound on a repeated physics sample");
    Check(fall.Advance(90,{0,94,0})&&!fall.gun&&!fall.Advance(160,{0,94,0}), "one sound for a resting body");
    fall={gun,10,10,100,100};
    Check(!fall.Advance(40,{0,85,0})&&fall.Advance(65,{0,90,0}), "first bounce has one landing sound");
    fall={gun,10,10,100,100};
    Check(!fall.Advance(40,{0,112,0})&&!fall.Advance(70,{0,113,0})&&!fall.Advance(350,{})&&!fall.gun,
          "no sound at an apex or after a tracking gap");
    Flight f;
    Check(!f.Start(gun, {}, {}, 42, 100) && !f.Start(gun, {}, {0,1,0}, 42, 100), "no hit for stow or drop");
    Check(f.Start(gun, {}, {0,0,4}, 50, 100) && !f.Advance(53, {}, line), "wait for a real physics step");
    Check(f.Advance(70, {0,0,8}, line) && line.momentum > 15 && line.direction.z > .99f,
          "flight follows the current body");
    Check(!f.Advance(90, {0,0,10}, line) && !f.gun, "slow roll cannot hit");
    Check(f.Start(gun, {}, {3,0,0}, 100, 100) && !f.Advance(260, {50,0,0}, line) && !f.gun,
          "stale throw expires");
}
int main() {
    CheckStrikes();
    CheckHandActions();
    CheckFeedback();
    PickupWindow squeeze{100};
    const Vec3 point{1,0,0};
    Check(squeeze.Scan(100,{},point,100)&&!squeeze.Scan(120,{8,0,0},point,100),"bound pickup scan rate");
    Check(squeeze.Scan(140,{},point,100)&&squeeze.Scan(166,{7,0,0},point,100),"stationary catch and quick wrist retarget");
    Check(squeeze.Scan(190,{7,0,0},{0,-1,0},100)&&squeeze.Scan(230,{},point,100)&&
          squeeze.Scan(270,{},point,100)&&squeeze.Scan(310,{},point,100)&&!squeeze.Scan(350,{},point,100),"bounded catch attempts");
    squeeze={100};
    Check(!squeeze.Scan(361,{},point,100),"a held squeeze cannot collect a gun later");
    const Vec3 head{0, 1.7f, 0}, back{0, 0, 1}, front{.22f, 1.55f, -.45f};
    for (unsigned side = 0; side < 2; ++side) {
        const float sign = side ? 1.f : -1.f;
        const Vec3 shoulder{.27f * sign, 1.55f, .18f};
        Check(Shoulder(head, shoulder, back, side, false), "correct side behind head");
        Check(!Shoulder(head, shoulder, back, 1 - side, false), "wrong side");
        Check(!Shoulder(head, front, back, side, false), "in front");
        Check(Shoulder(head, {.18f, 1.55f, -.27f * sign}, {1, 0, 0}, side, false), "yaw");
        Check(Shoulder(head, {.27f * sign, 1.55f, .03f}, back, side, true), "release hysteresis");
        Check(!Shoulder(head, {.27f * sign, 1.55f, .03f}, back, side, false), "no accidental ear draw");
        Check(!Shoulder(head, shoulder, {0, 1, 0}, side, true), "invalid heading");
        Grip grip;
        grip.Update(1, head, shoulder, back, true);
        Check(!grip.pressed && !grip.ready, "held across loading is blocked");
        grip.Update(0, head, shoulder, back, true);
        Check(grip.ready && !grip.released, "boundary does not drop");
        grip.Update(.6f, head, shoulder, back, true);
        Check(grip.pressed && grip.pocket == side, "fresh draw");
        grip.Update(.45f, head, front, back, true);
        Check(grip.held && !grip.pressed && grip.pocket == None, "steady grip");
        auto centred = grip;
        centred.lastPocket = centred.pocket = side;
        Check(centred.ResumeInRoom(true,1.f,true,187,false)&&centred.pocket==None&&centred.lastPocket==None,
              "recenter keeps the live grip and clears prior shoulder coordinates");
        centred.Update(1,head,front,back,true);
        Check(centred.held&&!centred.pressed&&!centred.released&&
              !centred.ResumeInRoom(false,1,true,20,false)&&!centred.ResumeInRoom(true,0,true,20,false),
              "recenter and unverified room transitions cannot invent a squeeze");
        Check(centred.ResumeInRoom(false,1,true,3100,false,true,false),
              "verified streamed weapon keeps its current wrist through native stow");
        Check(!centred.ResumeInRoom(false,1,true,3100,false,true,true)&&
              !centred.ResumeInRoom(false,1,false,55,false,true,false)&&
              !centred.ResumeInRoom(false,0,true,55,false,true,false)&&
              !centred.ResumeInRoom(false,1,true,6501,false,true,false),
              "release, tracking loss and timeout veto a verified transfer");
        Check(grip.CanResume(.45f, true, 25) && !grip.CanResume(.35f, true, 25) &&
                  !grip.CanResume(.9f, false, 25) && !grip.CanResume(1, true, 2000),
              "short sample gap versus real interruption");
        Check(grip.CanResume(1, true, 1563, true) && !grip.CanResume(0, true, 1563, true) &&
                  !grip.CanResume(1, false, 1563, true) && !grip.CanResume(1, true, 6501, true),
              "cold attachment can resume only with the same live grip");
        Check(centred.ResumeInRoom(false,1,true,12500,false,true,false,91,91)&&
              !centred.ResumeInRoom(false,1,true,100,false,true,false,91,92)&&
              !centred.ResumeInRoom(false,1,true,100,false,true,false,91,0)&&
              !centred.ResumeInRoom(false,0,true,12500,false,true,false,91,91),
              "only the same live squeeze crosses a long cinematic");
        Check(Grip::FirstDrawGap(95896375,95896375) && !Grip::FirstDrawGap(95896900,95896375) &&
                  !Grip::FirstDrawGap(200,0) && Grip::FirstDrawGap(70,UINT32_MAX-40),
              "eligibility is evaluated before the frame stall, including tick wrap");
        Check(grip.CanResume(1,true,4968,true) && !grip.CanResume(1,true,4968,false) &&
                  !grip.CanResume(1,false,4968,true) && !grip.CanResume(0,true,4968,true),
              "recorded 4968ms first draw gap must not cause a drop or restore a released grip");
        Check(grip.CanResume(1, true, 875) && !grip.CanResume(.1f, true, 875) &&
                  !grip.CanResume(1, true, 1300),
              "slow frame in continuous gameplay requires fresh live grip");
        grip.Update(0, head, front, back, false);
        Check(!grip.ready && !grip.released, "missing tracking never throws");
        grip.Update(0, head, front, back, true);
        grip.Update(1, head, front, back, true);
        grip.Update(.35f, head, front, back, true);
        Check(grip.released && !grip.held, "release in world");
    }
    Slots slots;
    Item a{101, 1001}, b{102, 1002}, c{103, 1003}, d{104, 1004};
    Check(slots.Store(a, 0) && slots.Store(b, 1) && !slots.Store(c, 0), "only two pockets");
    Check(slots.Draw(1, 0) && slots.Draw(0, 1) && slots.hand[0] == b && slots.hand[1] == a, "cross draw");
    Check(!slots.Store(a, 0) && slots.Store(c, 1) && slots.Store(d, 0), "four independent instances");
    Check(!slots.Holster(0, 0) && !slots.Draw(0, 0) && slots.pocket[0] == d,
          "occupied pocket cannot overwrite");
    Check(!slots.Contains({101, 1101}), "pool reuse needs same generation");
    Grip full[2]{};
    for (unsigned h = 0; h < 2; ++h) {
        full[h].Update(0, head, front, back, true);
        full[h].Update(1, head, front, back, true);
    }
    Check(slots.HeldMask(full) == 3, "both hands live with full pockets");
    for (unsigned h = 0; h < 2; ++h) {
        full[h].Update(0, head, front, back, false);
        Check(slots.HeldMask(full) == (1u << (1 - h)) && Slots::Leader(slots.HeldMask(full), h) == 1 - h,
              "other hand survives tracking gap");
        full[h].Update(1, head, front, back, true);
        Check(slots.HeldMask(full) == (1u << (1 - h)), "stale squeeze cannot reacquire");
        full[h].Update(0, head, front, back, true);
        full[h].Update(1, head, front, back, true);
        Check(slots.HeldMask(full) == 3 && slots.hand[h] == (h ? a : b), "new grip recovers reserved gun");
    }
    enabled = true;
    View v;
    v.player = 100;
    v.primary = 0;
    v.slots = slots;
    v.held = 3;
    Publish(v);
    unsigned primary = 1;
    bool dual = false;
    Check(HeldHands(100, b.address, primary, dual) && !primary && dual, "left leader");
    Check(!Visible(200, b.address) && !Visible(100, c.address), "foreign and hidden");
    for(unsigned from:{0u,1u}){
        View change;
        change.player=100;change.held=1u<<from;change.slots.hand[from]=a;
        Check(change.MatchesWrist(100,a.address,from)&&change.slots.Transfer(from),"handoff begins on solved wrist");
        change.held=1u<<(1-from);
        Check(change.Visible(100,a.address)&&!change.MatchesWrist(100,a.address,from)&&
              change.MatchesWrist(100,a.address,1-from)&&!change.MatchesWrist(100,b.address,1-from),
              "old solved wrist rejected after physical transfer despite unchanged native slot");
    }
    {
        View pick;
        pick.slots.hand[0]=a;
        pick.target[0]=pick.target[1]={a,{25,0,45},3,200};
        pick.Picked(0,pick.target[0],220);
        Check(!pick.target[0].item&&!pick.target[1].item&&pick.RetiredMarker({25,15,45},221),
              "pickup retires the old world marker for either targeting hand");
        Check(pick.slots.Transfer(0)&&pick.RetiredMarker({27,12,45},248)&&
              !pick.RetiredMarker({37,15,45},246)&&!pick.RetiredMarker({25,15,45},401),
              "transfer keeps only the stale pickup marker hidden for the short transition");
        pick.slots.Remove(1);
        Check(!pick.RetiredMarker({25,15,45},250),"dropping again restores marker eligibility");
    }
    View cross;
    cross.player = 100;
    cross.tick = 100;
    cross.primary = 0;
    cross.slots.pocket[1] = a;
    Check(cross.slots.Draw(0, 1), "left hand takes the right shoulder weapon");
    cross.slots.pocket[0] = b;
    Check(cross.slots.Draw(1, 0), "right hand takes the left shoulder weapon");
    cross.held = 3;
    cross.ammo[0] = {a, 5, 60, 4, 29};
    cross.ammo[1] = {b, 20, 21, 4, 32};
    HeldAmmo left;
    Publish(cross);
    Check(HeldHands(100, a.address, primary, dual, &left) && left.item == a && left.selection == 29,
          "left primary gets the compact rifle fit from the same inventory frame");
    Check(cross.AmmoFor(0, 100, 102) && cross.AmmoFor(0, 100, 102)->item == a && cross.AmmoFor(1, 100, 102) &&
              cross.AmmoFor(1, 100, 102)->magazine == 20,
          "two HUD readouts follow the physical hands");
    cross.primary = 1;
    Publish(cross);
    Check(HeldHands(100, b.address, primary, dual, &left) && left.item == a && left.selection == 29,
          "offhand keeps the compact fit when the right hand leads");
    Check(!HeldHands(101, b.address, primary, dual, &left) && !left.item, "no stale grip fit on actor change");
    Check(cross.AmmoFor(0, 100, 102)->magazine == 5, "changing the reload leader does not swap readouts");
    Check(cross.slots.Holster(0, 1), "left hand returns gun to the right shoulder");
    Check(!cross.AmmoFor(0, 100, 102) && cross.AmmoFor(1, 100, 102) && !cross.AmmoFor(1, 100, 230) &&
              !cross.AmmoFor(1, 99, 102),
          "stored, stale and foreign guns cannot occupy the live hand row");
    Suspend();
    Check(!Visible(100, a.address) && !Visible(100, b.address), "both hidden immediately on cutscene");
    using namespace ControllerInput;
    Settings settings;
    settings.kaneLynch2 = true;
    settings.directVault = true;
    settings.movementHeadRelative = false;
    Input in;
    in.physicalInventory = true;
    Mapper mapper;
    auto step = [&](unsigned t) { return mapper.Step(in, settings, Context::Game, t); };
    step(1);
    in.leftGrip = in.rightGrip = 1;
    in.pickupMask = 3;
    auto out = step(20);
    Check(!out.keys['E'] && !out.keys['F'] && !out.keys['Q'], "grips use no surrogate key");
    in.buttons = Y;
    out = step(40);
    Check(out.keys['E'] && !out.keys['F'] && !out.keys['Q'], "Y interacts without grabbing an NPC");
    {
        auto held=mapper;
        auto state=in;
        for(unsigned tick=60;tick<1200;tick+=20){
            const auto result=held.Step(state,settings,Context::Game,tick);
            Check(!result.keys['F']&&result.keys['E'],"holding Y cannot start native close combat");
            if(tick>=1000)Check(result.gameplayHud,"holding Y still shows HUD");
        }
    }
    in.weaponPrompt = true;
    out = step(60);
    Check(!out.keys['E'] && !out.keys['F'], "Y cannot pick up weapons");
    in.propUse=true;
    out=step(65);
    Check(out.keys['E']&&!out.keys['F'],"native prop use comes from grip without melee");
    in.propUse=false;
    out=step(70);
    Check(!out.keys['E']&&!out.keys['F'],"holding Y does not repeat a prop release");
    in.buttons = 0;
    in.weaponPrompt = false;
    out = step(80);
    Check(!out.keys['Q'], "no cycle");
    in.leftTrigger = in.rightTrigger = 1;
    out = step(100);
    Check(!out.leftMouse && !out.secondaryFire, "empty hands cannot shoot");
    for(unsigned hand:{0u,1u}){
        Input reload;
        reload.physicalInventory=true;reload.manualEject=true;
        reload.leftGrip=reload.rightGrip=1;reload.heldWeapons=3;reload.weaponLeft=hand==0;
        Mapper m;
        m.Step(reload,settings,Context::Game,100);
        reload.buttons=hand?A:X;
        auto direct=m.Step(reload,settings,Context::Game,120);
        Check(!direct.keys['R']&&direct.ejectHand==hand&&direct.pickupHand==2,"manual eject bypasses native pose");
        reload.manualEject=false;
        direct=m.Step(reload,settings,Context::Game,150);
        Check(!direct.keys['R']&&direct.ejectHand==hand,"no mid-pulse fallback to native R");
        reload.weaponLeft=!reload.weaponLeft;
        direct=m.Step(reload,settings,Context::Game,160);
        Check(!direct.keys['R']&&direct.ejectHand==2,"promoted gun cannot inherit ejection");
        direct=m.Step(reload,settings,Context::Menu,170);
        Check(!direct.keys['R']&&direct.ejectHand==2,"menu cancels physical ejection");
    }
    in.heldWeapons = 3;
    out = step(120);
    Check(!out.leftMouse && !out.secondaryFire, "held triggers require release on draw");
    in.leftTrigger = in.rightTrigger = 0;
    step(130);
    in.leftTrigger = 1;
    out = step(140);
    Check(!out.leftMouse && out.secondaryFire, "independent left");
    in.rightTrigger = 1;
    out = step(160);
    Check(out.leftMouse && out.secondaryFire, "both triggers");
    in.leftGrip = 0;
    out = step(170);
    Check(out.leftMouse && !out.secondaryFire, "release left immediately stops left");
    in.leftTrigger = in.rightTrigger = 0;
    in.leftGrip = 1;
    in.leftY = 1;
    in.buttons = X;
    out = step(200);
    Check(!out.keys['R'] && out.pickupHand == 0, "dual reload waits for left promotion");
    in.weaponLeft = true;
    out = step(220);
    Check(out.keys['R'] && out.pickupHand == 2, "reload promoted left");
    for(unsigned side:{0u,1u}){
        Mapper swap;Input pair;pair.physicalInventory=true;pair.heldWeapons=3;
        pair.leftGrip=pair.rightGrip=1;pair.weaponLeft=side==1;
        swap.Step(pair,settings,Context::Game,1000);
        pair.buttons=side?A:X;
        auto request=swap.Step(pair,settings,Context::Game,1010);
        Check(request.pickupHand==side&&!request.keys['R'],"offhand request starts on the intended gun");
        Mapper separate;auto physicalPair=pair;
        physicalPair.buttons=0;physicalPair.manualEject=true;
        separate.Step(physicalPair,settings,Context::Game,1000);
        physicalPair.buttons=side?A:X;
        const auto independent=separate.Step(physicalPair,settings,Context::Game,1010);
        Check(independent.pickupHand==side&&!independent.keys['R']&&independent.ejectHand==2,
              "dual physical request stays on the exact secondary");
        physicalPair.weaponLeft=!physicalPair.weaponLeft;
        physicalPair.manualEject=false;
        const auto swapped=separate.Step(physicalPair,settings,Context::Game,1020);
        Check(swapped.pickupHand==2&&!swapped.keys['R']&&swapped.ejectHand==2,
              "physical request cannot become native reload after a role change");
        auto lagged=swap;
        auto release=pair;
        if(side)release.leftGrip=ThrowMotion::Release;else release.rightGrip=ThrowMotion::Release;
        release.weaponLeft=side==0;
        const auto delayed=lagged.Step(release,settings,Context::Game,1020);
        Check(!delayed.keys['R']&&delayed.ejectHand==2&&delayed.pickupHand==2,
              "grip release cancels pending promotion even before inventory catches up");
        pair.heldWeapons=1u<<side;pair.weaponLeft=side==0;
        if(side)pair.leftGrip=0;else pair.rightGrip=0;
        for(unsigned now:{1104u,1150u,1300u}){
            const auto after=swap.Step(pair,settings,Context::Game,now);
            Check(!after.keys['R']&&after.ejectHand==2&&after.pickupHand==2,"no deferred reload after dropping the leader");
        }
        pair.buttons=0;swap.Step(pair,settings,Context::Game,1350);
        pair.buttons=side?A:X;
        Check(swap.Step(pair,settings,Context::Game,1400).keys['R'],"fresh press on remaining gun still works");
    }
    in.buttons = 0;
    in.heldWeapons = 1;
    step(330);
    in.buttons = A;
    out = step(350);
    Check(out.keys['R'] && !out.keys[Shift], "A reloads during movement");
    for (unsigned h : {0u, 1u}) {
        Input mixed;
        Mapper both;
        mixed.physicalInventory = mixed.carryingProp = true;
        mixed.heldWeapons = 1u << h;
        mixed.weaponLeft = !h;
        mixed.leftGrip = mixed.rightGrip = 1;
        both.Step(mixed,settings,Context::Game,100);
        (h ? mixed.rightTrigger : mixed.leftTrigger) = 1;
        auto fired = both.Step(mixed,settings,Context::Game,130);
        Check(!fired.leftMouse && fired.secondaryFire, "prop cannot hijack a firearm trigger");
        mixed.leftTrigger = mixed.rightTrigger = 0;
        both.Step(mixed,settings,Context::Game,150);
        (h ? mixed.leftTrigger : mixed.rightTrigger) = 1;
        fired = both.Step(mixed,settings,Context::Game,170);
        Check(!fired.leftMouse && !fired.secondaryFire, "portable trigger is inert");
    }
    in.buttons = 0;
    step(460);
    in.buttons = X;
    out = step(480);
    Check(out.keys['R'] && !out.keys['E'], "X reloads single");
    in.buttons = 0;
    step(600);
    in.buttons = LThumb;
    out = step(620);
    Check(out.keys[Shift] && !out.keys['R'], "sprint independent of reload");
    in.buttons = Y;
    mapper.Step(in, settings, Context::Menu, 650);
    out = step(710);
    Check(!out.keys['E'] && !out.keys['F'] && !out.keys['R'], "menu resume");
    in.buttons = 0;
    in.heldWeapons = 3;
    in.weaponLeft = true;
    in.leftTrigger = in.rightTrigger = 0;
    step(720);
    in.rightTrigger = 1;
    out = step(740);
    Check(!out.leftMouse && out.secondaryFire, "right secondary with left leading");
    in.leftTrigger = 1;
    out = step(750);
    Check(out.leftMouse && out.secondaryFire, "left leading simultaneous shots");
    in.rightGrip = 0;
    out = step(760);
    Check(out.leftMouse && !out.secondaryFire, "right release leaves left shooting");
    in.weaponLeft = false;
    in.rightGrip = 1;
    out = step(780);
    Check(!out.leftMouse && !out.secondaryFire, "promotion cannot inherit pressed triggers");
    std::printf("Physical inventory: %d passed\n", checks);
}