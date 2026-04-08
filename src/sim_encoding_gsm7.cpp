/**
 * @file sim_encoding_gsm7.cpp
 * @brief GSM 7-bit default alphabet encoding and decoding.
 *
 * Implements the GSM default alphabet (packed and unpacked) codec as
 * specified in ETSI TS 123 038 clause 6.2.1.
 *
 * The "unpacked" variants (one byte per character) are used for EF_ADN alpha
 * identifiers (ETSI TS 151 011 clause 10.6.1).  The "packed" variants (7 bits
 * per character, packed into 8-bit bytes) are used for SMS PDUs.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "sim_phonebook.hpp"
#include "gsm7_table.hpp"

#include <string>

namespace simcm {

// ---------------------------------------------------------------------------
// GSM 7-bit decoding (packed, for SMS PDUs)
// ---------------------------------------------------------------------------

std::string SimPhonebook::decodeGsm7bit(const std::vector<uint8_t>& gsm7_bytes,
                                         std::size_t                 num_chars)
{
    std::string utf8_result;

    // Unpack 7-bit characters from 8-bit bytes
    uint32_t bit_buffer       = 0;
    int      bits_in_buffer   = 0;
    std::size_t chars_decoded = 0;

    bool next_is_extension = false;  // true after an ESC (0x1B) septet

    for (std::size_t byte_index = 0;
         byte_index < gsm7_bytes.size() && chars_decoded < num_chars;
         ++byte_index)
    {
        // Shift new byte into buffer
        bit_buffer     |= static_cast<uint32_t>(gsm7_bytes[byte_index]) << bits_in_buffer;
        bits_in_buffer += 8;

        // Extract 7-bit characters while we have enough bits
        while (bits_in_buffer >= 7 && chars_decoded < num_chars)
        {
            const uint8_t gsm_code = static_cast<uint8_t>(bit_buffer & 0x7F);
            bit_buffer     >>= 7;
            bits_in_buffer  -= 7;

            if (next_is_extension)
            {
                // Look up in extension table; unknown entries map to space (fallback)
                utf8_result     += GSM7_EXT_TO_UTF8[gsm_code];
                next_is_extension = false;
            }
            else if (gsm_code == 0x1B)
            {
                // ESC: next septet selects from the extension table.
                // The ESC itself does not produce an output character, but it
                // does consume one position from num_chars (one septet = one
                // "character slot" in the GSM 7-bit alphabet).
                next_is_extension = true;
            }
            else if (gsm_code < 128)
            {
                utf8_result += GSM7_TO_UTF8[gsm_code];
            }

            ++chars_decoded;
        }
    }

    // If the stream ended with a bare ESC (malformed input), emit a space
    // so that num_chars is honoured and callers get a consistent length.
    if (next_is_extension && chars_decoded <= num_chars)
    {
        utf8_result += ' ';
    }

    return utf8_result;
}

// ---------------------------------------------------------------------------
// GSM 7-bit encoding (packed, for SMS PDUs)
// ---------------------------------------------------------------------------

std::vector<uint8_t> SimPhonebook::encodeGsm7bit(const std::string& utf8_string,
                                                   std::size_t        max_chars)
{
    // Build reverse lookup: UTF-8 sequence → GSM7 code
    // Only process up to max_chars characters
    std::vector<uint8_t> gsm7_codes;
    gsm7_codes.reserve(max_chars);

    // Walk the UTF-8 string
    const std::size_t string_byte_length = utf8_string.size();
    std::size_t       byte_pos           = 0;

    while (byte_pos < string_byte_length && gsm7_codes.size() < max_chars)
    {
        // Determine length of the current UTF-8 character
        const unsigned char first_byte = static_cast<unsigned char>(utf8_string[byte_pos]);
        const std::size_t char_byte_length = utf8CharByteLength(first_byte);

        const std::string current_char = utf8_string.substr(byte_pos, char_byte_length);

        // Check extension table first (before basic table), then basic table.
        // Extension characters require two septets: ESC (0x1B) + extension code.
        const auto& gsm7_ext_map = utf8ToGsm7ExtMap();
        const auto  ext_it       = gsm7_ext_map.find(current_char);
        if (ext_it != gsm7_ext_map.end())
        {
            // Emit ESC + extension code (2 septets); respect max_chars limit.
            if (gsm7_codes.size() + 2u <= max_chars)
            {
                gsm7_codes.push_back(0x1Bu);         // ESC
                gsm7_codes.push_back(ext_it->second); // extension code
            }
            // else: silently drop - no room for the two-septet pair
        }
        else
        {
            // O(1) basic-table hash-map lookup
            const auto& gsm7_map = utf8ToGsm7Map();
            const auto  it       = gsm7_map.find(current_char);
            gsm7_codes.push_back(it != gsm7_map.end() ? it->second : uint8_t{0x3F});
        }

        byte_pos += char_byte_length;
    }

    // Pack 7-bit codes into 8-bit bytes.
    // The number of packed bytes is derived from the actual septet count
    // (which now includes ESC septets for extension characters).
    std::vector<uint8_t> packed_bytes;
    const std::size_t    packed_byte_count =
        (gsm7_codes.size() * 7 + 7) / 8;
    packed_bytes.reserve(packed_byte_count);

    uint32_t bit_buffer     = 0;
    int      bits_in_buffer = 0;

    for (const uint8_t gsm7_code : gsm7_codes)
    {
        bit_buffer     |= static_cast<uint32_t>(gsm7_code) << bits_in_buffer;
        bits_in_buffer += 7;

        while (bits_in_buffer >= 8)
        {
            packed_bytes.push_back(static_cast<uint8_t>(bit_buffer & 0xFF));
            bit_buffer     >>= 8;
            bits_in_buffer  -= 8;
        }
    }

    // Flush remaining bits
    if (bits_in_buffer > 0)
    {
        packed_bytes.push_back(static_cast<uint8_t>(bit_buffer & 0xFF));
    }

    return packed_bytes;
}

// ---------------------------------------------------------------------------
// isEncodableAsGsm7bit
// ---------------------------------------------------------------------------

bool SimPhonebook::isEncodableAsGsm7bit(const std::string& utf8_string)
{
    // Use the pre-built hash maps (same single source of truth as the encoder)
    // for O(1) per-character lookup instead of O(128) linear scan.
    // A character is GSM-7 encodable if it is in either the basic table OR
    // the extension table (extension characters cost 2 septets but are valid).
    const auto&       gsm7_map          = utf8ToGsm7Map();
    const auto&       gsm7_ext_map      = utf8ToGsm7ExtMap();
    const std::size_t string_byte_length = utf8_string.size();
    std::size_t       byte_pos           = 0;

    while (byte_pos < string_byte_length)
    {
        const unsigned char first_byte   = static_cast<unsigned char>(utf8_string[byte_pos]);
        const std::size_t char_byte_length = utf8CharByteLength(first_byte);

        const std::string current_char = utf8_string.substr(byte_pos, char_byte_length);

        if (gsm7_map.find(current_char) == gsm7_map.end()
            && gsm7_ext_map.find(current_char) == gsm7_ext_map.end())
        {
            return false;
        }

        byte_pos += char_byte_length;
    }

    return true;
}

} // namespace simcm
