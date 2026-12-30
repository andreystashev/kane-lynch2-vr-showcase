#pragma once
#include "profile.hpp"

namespace Kl2RegionalVR {
#ifdef KL2_LOW_VIOLENCE_VR_BETA
inline constexpr bool Enabled=true;
#else
inline constexpr bool Enabled=false;
#endif

inline bool Matches(const ExecutableIdentity& identity){
    return identity.IsLowViolence()&&identity.valveSignatureValid&&identity.lowViolenceLayoutMatched;
}
inline bool Accepts(const ExecutableIdentity& identity){
    return Enabled&&Matches(identity);
}
inline std::wstring Report(const ExecutableIdentity& identity){
    if(!Accepts(identity)){
        auto report=ExecutableCheckReport(identity);
        if(Enabled)report+=L"\r\nThis VR test requires the signed Steam Low Violence executable layout.";
        return report;
    }
    return L"Steam Low Violence\r\nThe signed executable matches this first-person VR test build. "
           L"Launch it from the Steam installation with the Original renderer.\r\n"
           L"SHA256: "+std::wstring(identity.sha256,identity.sha256+64);
}
}
