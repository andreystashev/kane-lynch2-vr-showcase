#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>

// Serialized by the owning adapter. Fixed metadata avoids heap allocations
// during recovery. Free decommits pages while keeping the low-VA reservation.
class LowAddressArena {
public:
    struct Block {
        SIZE_T offset=0,committed=0,requested=0;HANDLE heap=nullptr;
        std::uint64_t serial=0,createdTick=0;
    };
    static constexpr unsigned Capacity=128;
private:
    unsigned char* base=nullptr;
    SIZE_T bytes=0,page=4096,used=0,peak=0;
    unsigned count=0;
    std::uint64_t allocations=0,allocatedBytes=0,freedBytes=0,emptyCycles=0;
    Block blocks[Capacity]{};
public:
    bool Open(SIZE_T wanted){
        if(base)return bytes==wanted;
        SYSTEM_INFO info{};GetSystemInfo(&info);page=info.dwPageSize;
        auto* value=static_cast<unsigned char*>(VirtualAlloc(nullptr,wanted,MEM_RESERVE,PAGE_NOACCESS));
        const auto at=reinterpret_cast<std::uintptr_t>(value);
        if(!value||at>=0x80000000ull||wanted>0x80000000ull-at){if(value)VirtualFree(value,0,MEM_RELEASE);return false;}
        base=value;bytes=wanted;return true;
    }
    bool Contains(const void* pointer)const{
        const auto at=reinterpret_cast<std::uintptr_t>(pointer),begin=reinterpret_cast<std::uintptr_t>(base);
        return base&&at>=begin&&at-begin<bytes;
    }
    const Block* Find(const void* pointer)const{
        for(unsigned i=0;i<count;++i)if(base+blocks[i].offset==pointer)return &blocks[i];return nullptr;
    }
    void* Allocate(HANDLE heap,SIZE_T wanted){
        if(!base||!heap||count==Capacity||wanted>bytes||wanted>SIZE_MAX-(page-1))return nullptr;
        const SIZE_T extent=((wanted?wanted:1)+page-1)/page*page;SIZE_T at=0;unsigned index=0;
        for(;index<count;++index){if(blocks[index].offset-at>=extent)break;at=blocks[index].offset+blocks[index].committed;}
        if(extent>bytes-at)return nullptr;
        void* result=VirtualAlloc(base+at,extent,MEM_COMMIT,PAGE_READWRITE);if(!result)return nullptr;
        std::memmove(blocks+index+1,blocks+index,(count-index)*sizeof(Block));
        blocks[index]={at,extent,wanted,heap,++allocations,GetTickCount64()};
        ++count;used+=extent;allocatedBytes+=extent;if(used>peak)peak=used;return result;
    }
    bool Free(HANDLE heap,void* pointer){
        unsigned i=0;for(;i<count&&base+blocks[i].offset!=pointer;++i){}
        if(i==count||blocks[i].heap!=heap)return false;
        if(!VirtualFree(pointer,blocks[i].committed,MEM_DECOMMIT))return false;
        used-=blocks[i].committed;freedBytes+=blocks[i].committed;
        std::memmove(blocks+i,blocks+i+1,(count-i-1)*sizeof(Block));--count;
        if(!count)++emptyCycles;return true;
    }
    bool Close(){
        if(count)return false;
        if(base&&!VirtualFree(base,0,MEM_RELEASE))return false;
        base=nullptr;bytes=used=peak=0;allocations=allocatedBytes=freedBytes=emptyCycles=0;return true;
    }
    SIZE_T Reserved()const{return bytes;}
    SIZE_T Committed()const{return used;}
    SIZE_T Peak()const{return peak;}
    unsigned Count()const{return count;}
    const Block* At(unsigned index)const{return index<count?blocks+index:nullptr;}
    const void* PointerAt(unsigned index)const{return index<count?base+blocks[index].offset:nullptr;}
    std::uint64_t Allocations()const{return allocations;}
    std::uint64_t AllocatedBytes()const{return allocatedBytes;}
    std::uint64_t FreedBytes()const{return freedBytes;}
    std::uint64_t EmptyCycles()const{return emptyCycles;}
    SIZE_T LargestFree()const{
        SIZE_T at=0,largest=0;for(unsigned i=0;i<count;++i){const auto gap=blocks[i].offset-at;if(gap>largest)largest=gap;at=blocks[i].offset+blocks[i].committed;}
        return bytes-at>largest?bytes-at:largest;
    }
};
