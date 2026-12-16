#pragma once
#include <SKSE/Version.h>
#include <algorithm>
#include <initializer_list>

#if !defined(ENABLE_SKYRIM_SE) || !defined(ENABLE_SKYRIM_AE) || defined(ENABLE_SKYRIM_VR)
#error Animated Helmets requires the SE + AE build of CommonLibSSE-NG
#endif

namespace helmets {
inline constexpr REL::Version version{1,0,0,0};
inline constexpr std::initializer_list<REL::Version> runtimes{
    SKSE::RUNTIME_SSE_1_5_97,
    SKSE::RUNTIME_SSE_1_6_640, SKSE::RUNTIME_SSE_1_6_659,
    SKSE::RUNTIME_SSE_1_6_1130, SKSE::RUNTIME_SSE_1_6_1170, SKSE::RUNTIME_SSE_1_6_1179,
    SKSE::RUNTIME_SSE_1_7_99, SKSE::RUNTIME_SSE_1_7_104
};

inline constexpr bool supports(const REL::Version& runtime) {
    return std::find(runtimes.begin(), runtimes.end(), runtime) != runtimes.end();
}
}
