#pragma once
// Included inside the adapter namespace. Render callbacks only publish fixed
// records. The existing settings worker formats/logs them; no render I/O.
LogCallback reloadLog=nullptr;
std::atomic<bool> partProbeEnabled{false},partProbeFull{false};
std::atomic<std::uint64_t> partAttempts{0},partUnbound{0},partUnowned{0},partUnknown{0},partMatched{0};
struct PartProbe {std::uintptr_t entry=0,geometry=0,root=0,item=0;std::uint32_t rootResource=0;bool matched=false;ReloadPartsKL2::Trace trace{};};
PartProbe partProbes[24]{};SRWLOCK partProbeLock=SRWLOCK_INIT;unsigned partProbeCount=0,partProbeLogged=0,partSummaryCount=0;
DWORD partSummaryTick=0;std::uint64_t partSummaryAttempts=0;
std::uint64_t actionPickedLogged=0;
std::uint64_t mechanismExtractedLogged=0,mechanismDryLogged=0;
#include "reload_weapon_trace_kl2.hpp"
void CapturePartProbe(std::uintptr_t entry,std::uintptr_t geometry,std::uintptr_t root,std::uintptr_t item,bool matched,const ReloadPartsKL2::Trace& trace){
    if(!partProbeEnabled.load(std::memory_order_relaxed)||partProbeFull.load(std::memory_order_relaxed)||!TryAcquireSRWLockExclusive(&partProbeLock))return;
    for(unsigned i=0;i<partProbeCount;++i)if(partProbes[i].entry==entry&&partProbes[i].trace.primitiveId==trace.primitiveId){ReleaseSRWLockExclusive(&partProbeLock);return;}
    if(partProbeCount<24){auto& row=partProbes[partProbeCount++];row={entry,geometry,root,item,0,matched,trace};Value(root+0x68,row.rootResource);}
    partProbeFull=partProbeCount==24;ReleaseSRWLockExclusive(&partProbeLock);
}
void FlushPartProbes(){
    if(!reloadLog)return;
    FlushWeaponTrace();
    const auto extracted=mechanismExtracted.load(),dry=mechanismDryClicks.load();
    if(extracted!=mechanismExtractedLogged||dry!=mechanismDryLogged){mechanismExtractedLogged=extracted;mechanismDryLogged=dry;
        char text[288];std::snprintf(text,sizeof(text),"KL2 manual mechanism: extracted=%llu countBefore=%d countAfter=%d emptyClicks=%llu nativeCases=%llu caseRejected=%llu blockedAmmoWrites=%llu",
            (unsigned long long)extracted,extractionBefore.load(),extractionAfter.load(),(unsigned long long)dry,
            (unsigned long long)cartridgeEmitted.load(),(unsigned long long)cartridgeDeclined.load(),(unsigned long long)blockedCountWrites.load());reloadLog(text);}
    const auto picked=actionPicked.load();if(picked!=actionPickedLogged){actionPickedLogged=picked;AcquireSRWLockShared(&lock);const auto held=view;const auto feedback=pickupFeedback;ReleaseSRWLockShared(&lock);
        char text[192];std::snprintf(text,sizeof(text),"KL2 magazine inventory pickup: count=%llu recoveredRounds=%u selectedItem=%08lx phase=%u (destination in magazine recovery trace)",(unsigned long long)picked,feedback.pickedRounds,(unsigned long)held.item,unsigned(held.phase));reloadLog(text);}
    for(;;){PartProbe row;bool have=false;AcquireSRWLockShared(&partProbeLock);
        if(partProbeLogged<partProbeCount){row=partProbes[partProbeLogged];have=true;}ReleaseSRWLockShared(&partProbeLock);if(!have)break;++partProbeLogged;
        // Limit bytes from native names to printable ASCII in this log line.
        char name[37]{};for(unsigned i=0;i<36&&row.trace.name[i];++i){const unsigned char c=row.trace.name[i];name[i]=c>=32&&c<127?char(c):'?';}
        char text[640];std::snprintf(text,sizeof(text),"KL2 reload part: entry=%08lx geom=%08lx root=%08lx item=%08lx matched=%u stage=%s vt=%08lx bone=%lu primitive=%08lx resourceId=%08lx rootResourceId=%08lx resource=%08lx type=%u count=%lu definitionsId=%08lx definitions=%08lx bindId=%08lx bind=%08lx name=%s",
            (unsigned long)row.entry,(unsigned long)row.geometry,(unsigned long)row.root,(unsigned long)row.item,unsigned(row.matched),ReloadPartsKL2::StageName(row.trace.stage),
            (unsigned long)row.trace.entryVt,(unsigned long)row.trace.bone,(unsigned long)row.trace.primitiveId,(unsigned long)row.trace.resourceId,(unsigned long)row.rootResource,
            (unsigned long)row.trace.resource,unsigned(row.trace.type),(unsigned long)row.trace.count,(unsigned long)row.trace.namesId,(unsigned long)row.trace.names,(unsigned long)row.trace.bindId,(unsigned long)row.trace.bind,name);
        reloadLog(text);
    }
    const auto now=GetTickCount();const auto attempts=partAttempts.load();
    if(partSummaryCount<16&&attempts!=partSummaryAttempts&&now-partSummaryTick>=2000){partSummaryTick=now;partSummaryAttempts=attempts;++partSummaryCount;
        char text[280];std::snprintf(text,sizeof(text),"KL2 reload part decisions: attempts=%llu unbound=%llu unowned=%llu unrecognized=%llu matched=%llu nativeClipDraw=%lu fingerContacts=%llu",
            (unsigned long long)attempts,(unsigned long long)partUnbound.load(),(unsigned long long)partUnowned.load(),(unsigned long long)partUnknown.load(),(unsigned long long)partMatched.load(),(unsigned long)renderedClipTick.load(),(unsigned long long)fingerMeasured.load());reloadLog(text);
    }
}
