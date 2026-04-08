/**
 * @file secure_util.hpp
 * @brief Secure memory erasure utilities shared across simcm modules.
 *
 * Provides secureErase() overloads for std::string and std::vector<uint8_t>
 * using explicit_bzero() so that the write cannot be elided by the compiler
 * as a "dead store" optimisation.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <string.h>    // explicit_bzero (glibc, requires _DEFAULT_SOURCE + <string.h>)

namespace simcm {

/**
 * @brief Zero a std::string's content in-place.
 *
 * Uses explicit_bzero() so the write cannot be elided by the compiler as a
 * dead store.  The string is then cleared so its length is zero.
 *
 * @param s  String to erase.
 */
inline void secureErase(std::string& s) noexcept
{
    if (!s.empty())
    {
        explicit_bzero(s.data(), s.size());
        s.clear();
    }
}

/**
 * @brief Zero a std::vector<uint8_t>'s content in-place.
 *
 * Uses explicit_bzero() so the write cannot be elided by the compiler as a
 * dead store.  The vector is then cleared so its size is zero.
 *
 * @param v  Vector to erase.
 */
inline void secureErase(std::vector<uint8_t>& v) noexcept
{
    if (!v.empty())
    {
        explicit_bzero(v.data(), v.size());
        v.clear();
    }
}

} // namespace simcm
