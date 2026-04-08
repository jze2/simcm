/**
 * @file sim_encoding_ucs2.cpp
 * @brief UCS-2 name encoding and decoding for EF_ADN alpha identifiers.
 *
 * Implements the three UCS-2 encoding variants defined in
 * ETSI TS 102 221 Annex A (clause 13.1):
 *   0x80 - Raw UCS-2 big-endian.
 *   0x81 - Compact form 1: base pointer (8-bit) + mixed GSM-7 / UCS-2 bytes.
 *   0x82 - Compact form 2: base pointer (16-bit) + mixed GSM-7 / UCS-2 bytes.
 *
 * Encoding strategy (encodeUcs2Name):
 *   1. Try 0x81 - applicable when all non-GSM-7 code points fit inside a
 *      contiguous 128-codepoint window whose base fits in 8 bits (≤ 0xFE80).
 *   2. Try 0x82 - applicable when all non-GSM-7 code points fit inside a
 *      contiguous 128-codepoint window anywhere in the BMP.
 *   3. Fall back to 0x80 - always applicable (2 bytes per code point).
 *   The shortest result that fits within max_bytes is returned.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "sim_phonebook.hpp"
#include "gsm7_table.hpp"

#include <optional>
#include <string>

namespace simcm {

namespace {

// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------

/**
 * @brief Decode a UTF-8 string to a vector of BMP code points.
 *
 * Supplementary-plane characters (> U+FFFF) are replaced with U+FFFD.
 * Invalid UTF-8 bytes are each treated as a single Latin-1 code point.
 *
 * @param utf8  Input UTF-8 string.
 * @return      Vector of 16-bit BMP code points.
 */
static std::vector<uint16_t> utf8ToCodepoints(const std::string& utf8)
{
    std::vector<uint16_t> codepoints;
    codepoints.reserve(utf8.size());

    const std::size_t len = utf8.size();
    std::size_t       pos = 0;

    while (pos < len)
    {
        const unsigned char b0 = static_cast<unsigned char>(utf8[pos]);
        uint32_t            cp = 0;
        std::size_t         seq_len = 1;

        if ((b0 & 0x80) == 0x00)
        {
            cp      = b0;
            seq_len = 1;
        }
        else if ((b0 & 0xE0) == 0xC0)
        {
            cp      = b0 & 0x1F;
            seq_len = 2;
        }
        else if ((b0 & 0xF0) == 0xE0)
        {
            cp      = b0 & 0x0F;
            seq_len = 3;
        }
        else if ((b0 & 0xF8) == 0xF0)
        {
            cp      = b0 & 0x07;
            seq_len = 4;
        }
        else
        {
            // Invalid lead byte - treat as Latin-1
            codepoints.push_back(static_cast<uint16_t>(b0));
            ++pos;
            continue;
        }

        bool seq_ok = true;
        for (std::size_t i = 1; i < seq_len && (pos + i) < len; ++i)
        {
            const unsigned char cont = static_cast<unsigned char>(utf8[pos + i]);
            if ((cont & 0xC0) != 0x80)
            {
                // Invalid continuation byte - emit U+FFFD and stop this sequence
                codepoints.push_back(static_cast<uint16_t>(0xFFFD));
                pos += i;
                seq_ok = false;
                break;
            }
            cp = (cp << 6) | (cont & 0x3F);
        }

        if (!seq_ok)
            continue;

        pos += seq_len;

        codepoints.push_back(cp <= 0xFFFF
            ? static_cast<uint16_t>(cp)
            : static_cast<uint16_t>(0xFFFD));
    }

    return codepoints;
}

/**
 * @brief Append the UTF-8 encoding of a BMP code point to a string.
 *
 * @param out  String to append to.
 * @param cp   16-bit BMP code point.
 */
static void appendUtf8(std::string& out, uint16_t cp)
{
    if (cp < 0x0080)
    {
        out += static_cast<char>(cp);
    }
    else if (cp < 0x0800)
    {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    else
    {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

/**
 * @brief Return the GSM-7 code point for a given BMP code point, or -1 if not in the table.
 *
 * @param cp  BMP code point.
 * @return    GSM-7 code (0-127), or -1 when not encodable.
 */
static int codepointToGsm7(uint16_t cp)
{
    // Build a single-code-point UTF-8 string and look it up in the GSM-7 map.
    std::string utf8_char;
    appendUtf8(utf8_char, cp);

    const auto& gsm7_map = utf8ToGsm7Map();
    const auto  it       = gsm7_map.find(utf8_char);
    return (it != gsm7_map.end()) ? static_cast<int>(it->second) : -1;
}

/**
 * @brief Test whether the non-GSM-7 code points in a codepoint range fit
 *        within a single 128-codepoint window whose base fits in 8 bits
 *        (0x81 constraint: base8 ≤ 0xFE).
 *
 * @param begin  Start of codepoint range.
 * @param end    One-past-end of codepoint range.
 * @param base16 Output: 128-aligned window start (base16 = base8 << 7).
 * @param base8  Output: 8-bit base pointer (= base16 >> 7).
 * @return true  If the range is encodable as 0x81, with base16/base8 set.
 * @return false Otherwise (base16/base8 are undefined).
 */
static bool windowFits0x81(const uint16_t* begin, const uint16_t* end,
                            uint16_t& base16, uint16_t& base8)
{
    uint16_t cp_min = 0xFFFF;
    uint16_t cp_max = 0x0000;

    for (const uint16_t* p = begin; p != end; ++p)
    {
        if (codepointToGsm7(*p) < 0)
        {
            if (*p < cp_min) cp_min = *p;
            if (*p > cp_max) cp_max = *p;
        }
    }

    if (cp_min > cp_max)   return false;  // all GSM-7, no window needed
    if ((cp_max - cp_min) >= 128) return false;

    const uint16_t b16 = static_cast<uint16_t>(cp_min & 0xFF80u);
    // Safety: b16 is 128-aligned (≤ 0xFF80) so b16 + 127u fits in uint32_t
    // and can never exceed 0xFFFF when b16 ≤ 0xFF80.
    if ((b16 + 127u) < cp_max) return false;

    const uint16_t b8 = b16 >> 7;
    if (b8 > 0xFE) return false;

    base16 = b16;
    base8  = b8;
    return true;
}

/**
 * @brief Test whether the non-GSM-7 code points in a codepoint range fit
 *        within a single 128-codepoint window anywhere in the BMP
 *        (0x82 constraint: no restriction on base16).
 *
 * @param begin  Start of codepoint range.
 * @param end    One-past-end of codepoint range.
 * @param base16 Output: 128-aligned window start.
 * @return true  If the range is encodable as 0x82, with base16 set.
 * @return false Otherwise (base16 is undefined).
 */
static bool windowFits0x82(const uint16_t* begin, const uint16_t* end,
                            uint16_t& base16)
{
    uint16_t cp_min = 0xFFFF;
    uint16_t cp_max = 0x0000;

    for (const uint16_t* p = begin; p != end; ++p)
    {
        if (codepointToGsm7(*p) < 0)
        {
            if (*p < cp_min) cp_min = *p;
            if (*p > cp_max) cp_max = *p;
        }
    }

    if (cp_min > cp_max)   return false;  // all GSM-7
    if ((cp_max - cp_min) >= 128) return false;

    const uint16_t b16 = static_cast<uint16_t>(cp_min & 0xFF80u);
    if ((b16 + 127u) < cp_max) return false;

    base16 = b16;
    return true;
}

/**
 * @brief Attempt to encode code points as UCS-2 compact form 0x81.
 *
 * Tries the longest prefix of at most (max_bytes - 3) code points whose
 * non-GSM-7 characters fit within a single 128-codepoint window addressable
 * by an 8-bit base pointer (base8 ≤ 0xFE).  If no such prefix exists,
 * returns std::nullopt.
 *
 * Header overhead: 3 bytes (marker + N + base8).
 * Per character: 1 byte.
 *
 * @param codepoints  BMP code points to encode.
 * @param max_bytes   Maximum encoded length.
 * @return            Encoded bytes, or std::nullopt when not applicable.
 */
static std::optional<std::vector<uint8_t>> tryEncode0x81(
    const std::vector<uint16_t>& codepoints,
    std::size_t                  max_bytes)
{
    if (codepoints.empty() || max_bytes < 3)
    {
        return std::nullopt;
    }

    const std::size_t max_chars =
        std::min(codepoints.size(), max_bytes - 3);

    // Find the longest prefix [0..len) that fits in a valid 0x81 window.
    // Scan from the longest allowed prefix down; stop at the first success.
    // Names are short (typically ≤ 16 chars) so the O(N²) scan is fine.
    uint16_t base16 = 0;
    uint16_t base8  = 0;
    std::size_t active_len = 0;

    for (std::size_t len = max_chars; len >= 1; --len)
    {
        if (windowFits0x81(codepoints.data(), codepoints.data() + len,
                           base16, base8))
        {
            active_len = len;
            break;
        }
    }

    if (active_len == 0)
    {
        return std::nullopt;
    }

    // Use the compact form when either:
    //  (a) It encodes the entire string (no truncation needed), OR
    //  (b) It encodes more characters than raw 0x80 would in the same space
    //      (i.e., it reduces truncation loss when the string is too long).
    // Otherwise fall through so the caller can use 0x80 for a lossless result.
    const std::size_t raw0x80_chars = (max_bytes > 1) ? (max_bytes - 1) / 2 : 0;
    const bool full_string_fits = (active_len == codepoints.size());
    const bool compact_beats_raw = (active_len > raw0x80_chars);
    if (!full_string_fits && !compact_beats_raw)
    {
        return std::nullopt;
    }

    // Build the encoded buffer.
    std::vector<uint8_t> result;
    result.reserve(3 + active_len);
    result.push_back(0x81);
    result.push_back(static_cast<uint8_t>(active_len));
    result.push_back(static_cast<uint8_t>(base8));

    for (std::size_t i = 0; i < active_len; ++i)
    {
        const uint16_t cp   = codepoints[i];
        const int      gsm7 = codepointToGsm7(cp);
        if (gsm7 >= 0)
        {
            // GSM-7: bit 7 clear, value in bits 6..0
            result.push_back(static_cast<uint8_t>(gsm7 & 0x7F));
        }
        else
        {
            // UCS-2 offset from base: bit 7 set, offset in bits 6..0
            const uint8_t offset = static_cast<uint8_t>(cp - base16);
            result.push_back(static_cast<uint8_t>(0x80u | offset));
        }
    }

    return result;
}

/**
 * @brief Attempt to encode code points as UCS-2 compact form 0x82.
 *
 * Tries the longest prefix of at most (max_bytes - 4) code points whose
 * non-GSM-7 characters fit within a single 128-codepoint window anywhere
 * in the BMP.  If no such prefix exists, returns std::nullopt.
 *
 * Header overhead: 4 bytes (marker + N + baseHi + baseLo).
 * Per character: 1 byte.
 *
 * @param codepoints  BMP code points to encode.
 * @param max_bytes   Maximum encoded length.
 * @return            Encoded bytes, or std::nullopt when not applicable.
 */
static std::optional<std::vector<uint8_t>> tryEncode0x82(
    const std::vector<uint16_t>& codepoints,
    std::size_t                  max_bytes)
{
    if (codepoints.empty() || max_bytes < 4)
    {
        return std::nullopt;
    }

    const std::size_t max_chars =
        std::min(codepoints.size(), max_bytes - 4);

    // Find the longest prefix [0..len) that fits in a valid 0x82 window.
    uint16_t   base16     = 0;
    std::size_t active_len = 0;

    for (std::size_t len = max_chars; len >= 1; --len)
    {
        if (windowFits0x82(codepoints.data(), codepoints.data() + len,
                           base16))
        {
            active_len = len;
            break;
        }
    }

    if (active_len == 0)
    {
        return std::nullopt;
    }

    // Use the compact form when either:
    //  (a) It encodes the entire string (no truncation needed), OR
    //  (b) It encodes more characters than raw 0x80 would in the same space.
    const std::size_t raw0x80_chars = (max_bytes > 1) ? (max_bytes - 1) / 2 : 0;
    const bool full_string_fits = (active_len == codepoints.size());
    const bool compact_beats_raw = (active_len > raw0x80_chars);
    if (!full_string_fits && !compact_beats_raw)
    {
        return std::nullopt;
    }

    // Build the encoded buffer.
    std::vector<uint8_t> result;
    result.reserve(4 + active_len);
    result.push_back(0x82);
    result.push_back(static_cast<uint8_t>(active_len));
    result.push_back(static_cast<uint8_t>(base16 >> 8));
    result.push_back(static_cast<uint8_t>(base16 & 0xFF));

    for (std::size_t i = 0; i < active_len; ++i)
    {
        const uint16_t cp   = codepoints[i];
        const int      gsm7 = codepointToGsm7(cp);
        if (gsm7 >= 0)
        {
            result.push_back(static_cast<uint8_t>(gsm7 & 0x7F));
        }
        else
        {
            const uint8_t offset = static_cast<uint8_t>(cp - base16);
            result.push_back(static_cast<uint8_t>(0x80u | offset));
        }
    }

    return result;
}


/**
 * @brief Encode code points as raw UCS-2 big-endian (form 0x80).
 *
 * Always succeeds (up to max_bytes / 2 code points are emitted).
 *
 * Header overhead: 1 byte (marker).
 * Per character: 2 bytes.
 *
 * @param codepoints  BMP code points to encode.
 * @param max_bytes   Maximum encoded length.
 * @return            Encoded bytes starting with 0x80.
 */
static std::vector<uint8_t> encode0x80(
    const std::vector<uint16_t>& codepoints,
    std::size_t                  max_bytes)
{
    const std::size_t max_chars = (max_bytes > 1) ? (max_bytes - 1) / 2 : 0;

    std::vector<uint8_t> result;
    result.reserve(1 + std::min(codepoints.size(), max_chars) * 2);
    result.push_back(0x80);

    for (std::size_t i = 0; i < codepoints.size() && i < max_chars; ++i)
    {
        result.push_back(static_cast<uint8_t>(codepoints[i] >> 8));
        result.push_back(static_cast<uint8_t>(codepoints[i] & 0xFF));
    }

    return result;
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// decodeUcs2Name
// ---------------------------------------------------------------------------

std::string SimPhonebook::decodeUcs2Name(const std::vector<uint8_t>& ucs2_bytes)
{
    if (ucs2_bytes.empty())
    {
        return {};
    }

    std::string utf8_result;

    const uint8_t encoding_marker = ucs2_bytes[0];

    if (encoding_marker == 0x80)
    {
        // Raw UCS-2 BE: bytes 1..N are 16-bit code points big-endian
        std::size_t byte_index = 1;
        while (byte_index + 1 < ucs2_bytes.size())
        {
            const uint16_t code_point =
                static_cast<uint16_t>((static_cast<uint16_t>(ucs2_bytes[byte_index]) << 8)
                                       | ucs2_bytes[byte_index + 1]);
            byte_index += 2;

            if (code_point == 0xFFFF)
            {
                // U+FFFF is used as a padding sentinel
                // (per 3GPP TS 31.102 §4.2.28); stop decoding.
                break;
            }

            appendUtf8(utf8_result, code_point);
        }
    }
    else if (encoding_marker == 0x81)
    {
        // Compact form 1 (ETSI TS 102 221 Annex A):
        // byte[1] = number of characters
        // byte[2] = base pointer (upper bits of code point >> 7)
        // byte[3..] = characters; high bit 0 = GSM7, high bit 1 = UCS-2 offset
        if (ucs2_bytes.size() < 3)
        {
            return {};
        }

        const std::size_t num_chars  = ucs2_bytes[1];
        const uint16_t    base_ptr   =
            static_cast<uint16_t>(static_cast<uint16_t>(ucs2_bytes[2]) << 7);

        for (std::size_t char_index = 0; char_index < num_chars; ++char_index)
        {
            const std::size_t data_byte_index = 3 + char_index;
            if (data_byte_index >= ucs2_bytes.size())
            {
                break;
            }

            const uint8_t char_byte = ucs2_bytes[data_byte_index];

            if (char_byte & 0x80)
            {
                // UCS-2 character relative to base
                const uint16_t code_point =
                    static_cast<uint16_t>(base_ptr + (char_byte & 0x7F));
                appendUtf8(utf8_result, code_point);
            }
            else
            {
                // GSM 7-bit character
                if (char_byte < 128)
                {
                    utf8_result += GSM7_TO_UTF8[char_byte];
                }
            }
        }
    }
    else if (encoding_marker == 0x82)
    {
        // Compact form 2 (ETSI TS 102 221 Annex A):
        // byte[1] = number of characters
        // byte[2..3] = base pointer (16-bit)
        // byte[4..] = characters
        if (ucs2_bytes.size() < 4)
        {
            return {};
        }

        const std::size_t num_chars =  ucs2_bytes[1];
        const uint16_t    base_ptr  =
            static_cast<uint16_t>((static_cast<uint16_t>(ucs2_bytes[2]) << 8)
                                   | ucs2_bytes[3]);

        for (std::size_t char_index = 0; char_index < num_chars; ++char_index)
        {
            const std::size_t data_byte_index = 4 + char_index;
            if (data_byte_index >= ucs2_bytes.size())
            {
                break;
            }

            const uint8_t char_byte = ucs2_bytes[data_byte_index];

            if (char_byte & 0x80)
            {
                const uint16_t code_point =
                    static_cast<uint16_t>(base_ptr + (char_byte & 0x7F));
                appendUtf8(utf8_result, code_point);
            }
            else
            {
                if (char_byte < 128)
                {
                    utf8_result += GSM7_TO_UTF8[char_byte];
                }
            }
        }
    }
    else
    {
        // No encoding tag - treat as raw GSM 7-bit unpacked (one byte per character,
        // TS 151 011 §10.6.1).  Use decodeGsm7bitUnpacked() rather than
        // decodeGsm7bit() so that 0xFF padding bytes are handled correctly and
        // packed-bit arithmetic is not applied to an already-unpacked stream.
        return decodeGsm7bitUnpacked(ucs2_bytes);
    }

    return utf8_result;
}

// ---------------------------------------------------------------------------
// encodeUcs2Name
// ---------------------------------------------------------------------------

std::vector<uint8_t> SimPhonebook::encodeUcs2Name(const std::string& utf8_string,
                                                    std::size_t        max_bytes)
{
    if (utf8_string.empty() || max_bytes < 3)
    {
        return {};
    }

    const std::vector<uint16_t> codepoints = utf8ToCodepoints(utf8_string);

    // Try compact forms first (smaller output = more characters fit in the field).
    // 0x81 is preferred over 0x82 when both apply, as it uses one fewer header byte.
    const auto result_81 = tryEncode0x81(codepoints, max_bytes);
    if (result_81.has_value())
    {
        return *result_81;
    }

    const auto result_82 = tryEncode0x82(codepoints, max_bytes);
    if (result_82.has_value())
    {
        return *result_82;
    }

    // Fall back to raw UCS-2 BE (always applicable, 2 bytes per code point).
    return encode0x80(codepoints, max_bytes);
}

} // namespace simcm
