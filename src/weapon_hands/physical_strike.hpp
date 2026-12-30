#pragma once
#include "vr_inventory_kl2.hpp"
#include <algorithm>
#include <cmath>

namespace PhysicalStrike {
using namespace NativeCameraMath;
using VrInventoryKL2::Item;
using Tick = std::uint32_t;
inline float Length(Vec3 v) { return std::sqrt(Dot(v, v)); }

struct Sweep {
    Vec3 from{}, to{}, direction{};
    float momentum = 0;
    float padding = 0; // Native world units, actor contact only.
};
inline bool Path(Vec3 from, Vec3 to, float units, float radius, float momentum, Sweep& line) {
    const auto travel = Subtract(to, from);
    const float length = Length(travel);
    if (!Finite(from) || !Finite(to) || !std::isfinite(length) || length < .002f * units ||
        length > 1.3f * units || !std::isfinite(momentum) || momentum <= 6.f)
        return false;
    const auto direction = Scale(travel, 1.f / length);
    line = {from, Add(to, Scale(direction, units * radius)), direction, (std::min)(momentum, 90.f)};
    return true;
}

// Some KL2 rooms only report solid geometry to the laser ray. For actors
// use a vertical capsule in native centimetres, clipped to the clear part
// of the sweep. Check the axis and both rounded ends, including vertical blows.
inline bool BodyPoint(Vec3 from, Vec3 to, Vec3 feet, float height, float& nearest, Vec3& centre, float padding=0) {
    if (!Finite(feet) || !Finite(from) || !Finite(to) || !std::isfinite(padding) || padding<0 || padding>9) return false;
    const auto d = Subtract(to, from);
    const auto delta = Subtract(feet, from);
    const float low = 24.f, high = height - 19.f;
    const float horizontal = d.x*d.x + d.z*d.z;
    const float squared = Dot(d, d);
    if (squared < .01f || high < low || high > 200.f) return false;
    bool found = false;
    for (float t : {horizontal > .001f ? (d.x*delta.x + d.z*delta.z) / horizontal : 0.f,
                    (Dot(delta,d) + low*d.y) / squared, (Dot(delta,d) + high*d.y) / squared}) {
        t = std::clamp(t, 0.f, 1.f);
        const auto point = Add(from, Scale(d, t));
        const float y = std::clamp(point.y - feet.y, low, high);
        const Vec3 axis{feet.x, feet.y + y, feet.z};
        const float radius = ((y > high - 8.f) ? 19.f : 26.f) + padding;
        const auto off = Subtract(point, axis);
        if (t < nearest && Dot(off, off) <= radius*radius) {
            nearest = t;
            centre = axis;
            found = true;
        }
    }
    return found;
}

// Compare controller translation to the headset, never to the player root.
// A snap turn rotates that vector but does not move the physical controller.
struct Swing {
    Tick tick = 0, hit = 0;
    Item gun{};
    Vec3 hand{}, tracking{}, end{}, travel{}, start{};
    bool hasEnd = false, spent = false;

    bool Advance(Tick now, Item held, Vec3 position, Vec3 relative, float units, Sweep& line) {
        if (!now || !Finite(position) || !Finite(relative) || !std::isfinite(units) || units < 1 || units > 1000) {
            *this = {};
            return false;
        }
        const Tick dt = now - tick;
        if (tick && dt < 6 && held == gun) return false;
        const bool continuous = tick && dt <= 85 && held == gun;
        const auto previous = hand;
        const auto step = Subtract(relative, tracking);
        tick = now;
        hand = position;
        tracking = relative;
        gun = held;
        const float distance = Length(step);
        const float speed = dt ? distance * 1000.f / dt : 0;
        if (!continuous || speed < .90f || speed > 13 || distance > .56f ||
            Length(Subtract(position, previous)) / units > distance + .16f) {
            travel = {};
            hasEnd = spent = false;
            return false;
        }
        if (Dot(travel,step)<=0) {
            start=previous;
            travel={};
            hasEnd=spent=false;
        }
        const auto accumulated=Length(travel);
        travel=Add(travel,step);
        if (spent || (hit && now-hit<260) || speed<(held?1.45f:1.65f) || Length(travel)<.058f)
            return false;
        // The first few centimetres are used to reject jitter, but can
        // already contain contact when punching from close quarters.
        const auto from=accumulated<.058f?start:previous;
        if(!Path(from,position,units,held?.105f:.115f,speed*(held?5.f:3.9f),line))return false;
        line.padding=(std::min)(8.f,units*(held?.05f:.065f));
        return true;
    }
    // Use the rendered muzzle on the same physical hand. On the first
    // qualifying sample sweep along the weapon, then sweep its moving tip.
    bool WeaponEnd(Vec3 tip, float units, float momentum, Sweep& line) {
        const auto previous = hasEnd ? end : hand;
        end = tip;
        hasEnd = gun && Finite(tip) && Length(Subtract(tip, hand)) < 1.2f * units;
        if(!hasEnd||!Path(previous,tip,units,.047f,momentum,line))return false;
        line.padding=(std::min)(6.f,.045f*units);
        return true;
    }
    void Contact(Tick now) {
        spent = true;
        hit = now;
        hasEnd = false;
    }
};

// A wrist rotation moves the muzzle even when the grip hardly travels.
// The tracked axis is independent of stick turning. The world axis is
// used only to locate the sweep, after checking both rotations agree.
struct Arc {
    Tick tick=0;
    Item gun{};
    Vec3 tracked{},world{},hand{},turn{},previousHand{},turnStep{};
    float rate=0;
    bool Step(Tick now,Item item,Vec3 position,Vec3 physical,Vec3 axis,float units){
        if(!item||!now||!Finite(position)||!Finite(physical)||!Finite(axis)||
           std::fabs(Dot(physical,physical)-1)>.02f||std::fabs(Dot(axis,axis)-1)>.02f||
           !std::isfinite(units)||units<1||units>1000){*this={};return false;}
        const auto dt=now-tick;
        if(tick&&item==gun&&dt<6)return false;
        const auto step=Subtract(physical,tracked);
        turnStep=Subtract(axis,world);
        const auto d=Length(step);
        previousHand=hand;
        const bool continuous=tick&&item==gun&&dt<=85&&Length(Subtract(position,hand))<.56f*units;
        tick=now;gun=item;tracked=physical;world=axis;hand=position;
        rate=dt?d*1000.f/dt:0;
        if(!continuous||rate<1.9f||rate>23.f||d>.90f||std::fabs(Length(turnStep)-d)>.065f){
            turn={};rate=0;return false;
        }
        if(Dot(step,turn)<0)turn={};
        turn=Add(turn,step);
        return Length(turn)>.06f;
    }
    bool Tip(Vec3 tip,float units,Sweep& line)const{
        const auto arm=Length(Subtract(tip,hand))/units;
        if(!Finite(tip)||!(arm>.08f&&arm<1.2f)||arm*Length(turn)<.065f||arm*rate<1.75f)return false;
        const auto before=Add(previousHand,Subtract(Subtract(tip,hand),Scale(turnStep,arm*units)));
        if(!Path(before,tip,units,.045f,arm*rate*5.f,line))return false;
        line.padding=(std::min)(6.f,.045f*units);
        return true;
    }
};
// The current span catches a lateral strike anywhere between the wrist
// and the tip. Apply the direction of the swing, not the bore direction.
inline bool Span(Vec3 grip,Vec3 tip,float units,const Sweep& motion,Sweep& line){
    if(!Path(grip,tip,units,.035f,motion.momentum,line))return false;
    line.direction=motion.direction;
    line.padding=(std::min)(6.f,.05f*units);
    return true;
}

// Observe native physics separately from damaging sweeps. A gentle
// release may still accelerate into the floor, then stop or bounce.
struct Landing {
    Item gun{};
    Tick start=0, sample=0;
    float units=0, y=0, descent=0;
    bool Advance(Tick now, Vec3 position) {
        const auto elapsed=now-sample;
        if(!gun||!Finite(position)||!(units>=1&&units<=1000)||now-start>3500||elapsed>200){
            *this={};return false;
        }
        if(elapsed<12)return false;
        const float dy=(y-position.y)/units;
        if(std::fabs(dy)>1.5f){*this={};return false;}
        // The same Havok transform can be delivered in consecutive
        // simulation callbacks. Wait at least one physics step at rest.
        if(dy==0&&elapsed<42)return false;
        const float down=1000.f*dy/elapsed;
        if(descent>.85f&&down<descent*.36f){*this={};return true;}
        sample=now;y=position.y;descent=down;
        return false;
    }
};

struct Flight {
    Item gun{};
    Vec3 last{};
    Tick launch = 0, tick = 0;
    float units = 0;

    bool Start(Item item, Vec3 position, Vec3 velocity, Tick now, float scale) {
        if (!item || !Finite(position) || !Finite(velocity) || Length(velocity) < 2.1f ||
            !std::isfinite(scale) || scale < 1 || scale > 1000)
            return false;
        *this = {item, position, now, now, scale};
        return true;
    }
    bool Advance(Tick now, Vec3 position, Sweep& line) {
        if (!gun) return false;
        const auto elapsed = now - tick;
        const auto distance = Length(Subtract(position, last)) / units;
        if (now - launch > 1350 || elapsed > 120 || !Finite(position) || distance > 1.25f) {
            gun = {};
            return false;
        }
        // Simulation may tick several times before Havok publishes a pose.
        if (elapsed < 6 || distance < .006f) return false;
        const float speed = 1000.f * distance / elapsed;
        if (speed < 1.65f || speed > 19) {
            gun = {};
            return false;
        }
        const auto before = last;
        last = position;
        tick = now;
        return Path(before, position, units, .11f, speed * 4.f, line);
    }
};
} // namespace PhysicalStrike
