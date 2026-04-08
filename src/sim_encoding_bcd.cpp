/**
 * @file sim_encoding_bcd.cpp
 * @brief BCD (Binary Coded Decimal) phone-number encoding and decoding.
 *
 * Implements the EF_ADN dialling-number field codec as specified in
 * ETSI TS 151 011 clause 10.6.1 and table 10.5.1.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "sim_phonebook.hpp"
#include "messages.hpp"

#include <algorithm>
#include <string>

namespace simcm {

// ---------------------------------------------------------------------------
// File-local helpers
// ---------------------------------------------------------------------------

/// Map from a printable phone-number character to its 4-bit BCD value.
/// Returns 0xFF for unmappable characters.
static uint8_t charToBcdNibble(char ch)
{
    if (ch >= '0' && ch <= '9') return static_cast<uint8_t>(ch - '0');
    if (ch == '*') return 0x0A;
    if (ch == '#') return 0x0B;
    if (ch == 'p') return 0x0C;  // pause — AT command convention (ATD dial modifier)
    if (ch == 'w') return 0x0D;  // wild — TS 151 011 §10.5.1 (mapped to 'w' for round-trip fidelity)
    if (ch == 'e') return 0x0E;  // expansion digit — round-trip fidelity
    if (ch == '+') return 0xFF;  // handled separately (TON)
    return 0xFF;
}

/// Map from a BCD nibble to its printable phone-number character.
static char bcdNibbleToChar(uint8_t nibble)
{
    if (nibble <= 9)    return static_cast<char>('0' + nibble);
    if (nibble == 0x0A) return '*';
    if (nibble == 0x0B) return '#';
    if (nibble == 0x0C) return 'p';
    if (nibble == 0x0D) return 'w';
    if (nibble == 0x0E) return 'e';  // expansion digit — preserved for round-trip fidelity
    return '\0';  // 0x0F = padding/filler
}

// ---------------------------------------------------------------------------
// decodeBcdNumber
// ---------------------------------------------------------------------------

std::string SimPhonebook::decodeBcdNumber(const std::vector<uint8_t>& bcd_bytes,
                                          uint8_t                     number_length,
                                          uint8_t                     ton_npi_byte)
{
    if (number_length == 0 || number_length == 0xFF)
    {
        return {};
    }

    std::string decoded_number;

    // International number: TON bits 6-4 = 001 means TON_INTERNATIONAL
    const bool is_international_number =
        ((ton_npi_byte & 0x70) == 0x10);

    if (is_international_number)
    {
        decoded_number += '+';
    }

    // number_length is the count of useful semi-octets (nibbles) stored,
    // which equals the number of digit characters in the number.
    // Each byte holds two nibbles; low nibble first.
    const std::size_t number_of_bcd_bytes = static_cast<std::size_t>((number_length + 1) / 2);
    const std::size_t bytes_to_process    = std::min(number_of_bcd_bytes, bcd_bytes.size());

    for (std::size_t byte_index = 0; byte_index < bytes_to_process; ++byte_index)
    {
        const uint8_t current_byte = bcd_bytes[byte_index];
        const uint8_t low_nibble   = current_byte & 0x0F;
        const uint8_t high_nibble  = (current_byte >> 4) & 0x0F;

        const char low_char = bcdNibbleToChar(low_nibble);
        if (low_char != '\0')
        {
            decoded_number += low_char;
        }

        // The high nibble of the last byte may be 0xF padding
        if (high_nibble != 0x0F)
        {
            const char high_char = bcdNibbleToChar(high_nibble);
            if (high_char != '\0')
            {
                decoded_number += high_char;
            }
        }
    }

    return decoded_number;
}

// ---------------------------------------------------------------------------
// encodeBcdNumber
// ---------------------------------------------------------------------------

std::vector<uint8_t> SimPhonebook::encodeBcdNumber(const std::string& number_string,
                                                    std::size_t        max_bcd_bytes,
                                                    uint8_t&           ton_npi)
{
    // Default: unknown TON, ISDN/Telephony NPI (0x81)
    ton_npi = 0x81;

    if (number_string.empty())
    {
        return {};
    }

    // Build the working digit string (strip leading '+')
    std::string digits_only;
    std::size_t start_index = 0;

    if (number_string[0] == '+')
    {
        ton_npi     = 0x91;   // TON = international (001), NPI = ISDN (0001)
        start_index = 1;
    }

    for (std::size_t char_index = start_index;
         char_index < number_string.size();
         ++char_index)
    {
        digits_only += number_string[char_index];
    }

    // Encode pairs of digits into bytes (low nibble = first digit)
    std::vector<uint8_t> bcd_result;
    bcd_result.reserve(max_bcd_bytes);

    std::size_t digit_index = 0;
    while (digit_index < digits_only.size() && bcd_result.size() < max_bcd_bytes)
    {
        const char    low_char   = digits_only[digit_index];
        const uint8_t low_nibble = charToBcdNibble(low_char);
        if (low_nibble == 0xFF)
        {
            throw SimException(msgf(MessageId::INVALID_PHONE_CHAR,
                                    static_cast<int>(static_cast<unsigned char>(low_char))));
        }
        ++digit_index;

        uint8_t high_nibble = 0x0F;  // padding
        if (digit_index < digits_only.size())
        {
            const char high_char = digits_only[digit_index];
            high_nibble = charToBcdNibble(high_char);
            if (high_nibble == 0xFF)
            {
                throw SimException(msgf(MessageId::INVALID_PHONE_CHAR,
                                        static_cast<int>(static_cast<unsigned char>(high_char))));
            }
            ++digit_index;
        }

        const uint8_t packed_byte =
            static_cast<uint8_t>((high_nibble << 4) | (low_nibble & 0x0F));
        bcd_result.push_back(packed_byte);
    }

    return bcd_result;
}

} // namespace simcm
