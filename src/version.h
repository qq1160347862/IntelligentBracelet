#pragma once
#include <cstdint>

namespace ib {
inline constexpr char kVersion[] = "1.5.0";
#if defined(IB_UPDATE_LAB) && defined(IB_LAB_NEXT)
inline constexpr std::uint32_t kBuild = 1500004;
#else
inline constexpr std::uint32_t kBuild = 1500003;
#endif
}
