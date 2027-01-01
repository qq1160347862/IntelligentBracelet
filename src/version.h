#pragma once
#include <cstdint>

namespace ib {
inline constexpr char kVersion[] = "1.5.2";
#if defined(IB_UPDATE_LAB) && defined(IB_LAB_NEXT)
inline constexpr std::uint32_t kBuild = 1502003;
#else
inline constexpr std::uint32_t kBuild = 1502002;
#endif
}
