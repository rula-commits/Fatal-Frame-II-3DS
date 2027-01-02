/* std::unordered_map with as many boxes as a power of two.  The usual one finds a key's box
 * by a division, which the 3DS's processor has no instruction for: some eighty cycles, several
 * times for every mesh drawn.  Same calls, and entries stay where they are; only the order of
 * going through them differs. */
#pragma once
#include <cstdint>
#include <unordered_map>

struct FastHash
{
    static std::size_t Mix(uint32_t h) { h *= 0x9E3779B1u; return h ^ h >> 15; }
    std::size_t operator()(uint32_t k) const noexcept { return Mix(k); }
    std::size_t operator()(unsigned long k) const noexcept { return Mix((uint32_t)k); }
    std::size_t operator()(unsigned long long k) const noexcept { return Mix((uint32_t)k ^ (uint32_t)(k >> 32) * 31u); }
    std::size_t operator()(const void *k) const noexcept { return Mix((uint32_t)(uintptr_t)k >> 2); }
};
template <class K, class V>
using FastMap = std::_Hashtable<K, std::pair<const K, V>, std::allocator<std::pair<const K, V>>, std::__detail::_Select1st,
                                std::equal_to<K>, FastHash, std::__detail::_Mask_range_hashing, std::__detail::_Default_ranged_hash,
                                std::__detail::_Power2_rehash_policy, std::__detail::_Hashtable_traits<false, false, true>>;
