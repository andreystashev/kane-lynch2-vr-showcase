#pragma once
#include "kl2_native_start_layout.hpp"
#include "kl2_regional_vr.hpp"

namespace Kl2LowViolencePanel {
#ifdef KL2_LOW_VIOLENCE_PANEL_PREVIEW
inline constexpr bool Enabled=true;
#else
inline constexpr bool Enabled=false;
#endif
inline bool Matches(const ExecutableIdentity& identity){
    return identity.IsLowViolence()&&identity.valveSignatureValid&&
        !std::strcmp(identity.sha256,Kl2NativeStartLayout::LowViolenceSha256);
}
inline bool Accepts(const ExecutableIdentity& identity){
    if constexpr(Enabled)return Matches(identity);
    if constexpr(Kl2RegionalVR::Enabled)return Kl2RegionalVR::Accepts(identity);
    return identity.Supported();
}
}
