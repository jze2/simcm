/**
 * @file transliteration.hpp
 * @brief UTF-8 to ASCII transliteration using GNU libiconv.
 *
 * When the @c --ascii-only option is specified, contact names that contain
 * non-ASCII characters are converted to their closest ASCII equivalents
 * before being written to the SIM card.  This is done via iconv's
 * transliteration extension (@c //TRANSLIT suffix on the target encoding).
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

#include <string>
#include <vector>

namespace simcm {

/**
 * @brief Transliterate a UTF-8 string to plain 7-bit ASCII.
 *
 * Uses GNU libiconv with the @c UTF-8 → @c ASCII//TRANSLIT conversion.
 * Characters that cannot be approximated in ASCII are replaced with '?'.
 *
 * @param utf8_input   Source string in UTF-8 encoding.
 * @return             ASCII-only result string.
 * @throws std::runtime_error  If iconv_open() fails (iconv not available).
 */
[[nodiscard]] std::string transliterateToAscii(const std::string& utf8_input);

/**
 * @brief Transliterate all name fields in a list of strings to ASCII.
 *
 * Convenience wrapper that applies transliterateToAscii() to every element
 * and returns the modified copy.
 *
 * @param utf8_names   Vector of UTF-8 name strings.
 * @return             Vector of ASCII-transliterated strings.
 */
[[nodiscard]] std::vector<std::string> transliterateNamesToAscii(
    const std::vector<std::string>& utf8_names);

} // namespace simcm
