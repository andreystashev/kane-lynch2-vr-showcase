#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace NativeArcadeEscapeKL2 {
constexpr unsigned Share=1,Hold=2,Mask=Share|Hold;
constexpr std::uint32_t Display=0x7BE9D0,ReadAction=0x1F4310;
constexpr unsigned FormatAction(std::uintptr_t caller){
    return caller==0x1D81A4?Share:caller==0x1D8285?Hold:0;
}
constexpr unsigned InputAction(std::uintptr_t caller){
    return caller==0x1FC439?Share:caller==0x1FC469?Hold:0;
}
inline bool Label(std::string_view source,unsigned action,std::string& output){
    if(action!=Share&&action!=Hold)return false;
    const std::string_view token=action==Share?"{ShareWithDriver}":"{HoldEscape}";
    const auto at=source.find(token);
    if(at==source.npos)return false;
    output=source;
    output.replace(at,token.size(),action==Share?"\xEE\x84\x80" "X" "\xEE\x84\x80":"\xEE\x84\x80" "A" "\xEE\x84\x80");
    return true;
}
}
