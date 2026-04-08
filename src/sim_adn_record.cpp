/**
 * @file sim_adn_record.cpp
 * @brief EF_ADN record codec, EF_PBR/EF_EXT1 helpers, and name shortening.
 *
 * Implements:
 *  - decodeAdnRecord / encodeAdnRecord  - EF_ADN record codec
 *    (ETSI TS 151 011 clause 10.6.1).
 *  - parsePbrRecords  - EF_PBR TLV parser
 *    (ETSI TS 131 102 clause 4.4.2).
 *  - readExt1Chain / writeExt1Chain / loadExt1Records  - EF_EXT1 helpers
 *    (ETSI TS 151 011 clause 10.6.3 / ETSI TS 131 102 clause 4.4.2.4).
 *  - shortenName  - Unicode-aware name shortening algorithm.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "sim_phonebook.hpp"
#include "sim_filesystem.hpp"
#include "messages.hpp"
#include "gsm7_table.hpp"

#include <algorithm>
#include <iostream>
#include <string>

namespace simcm {

// ---------------------------------------------------------------------------
// SimPhonebook::encodeGsm7bitUnpacked
// ---------------------------------------------------------------------------

std::vector<uint8_t> SimPhonebook::encodeGsm7bitUnpacked(const std::string& utf8_string,
                                                           std::size_t        max_bytes)
{
    std::vector<uint8_t> result;
    result.reserve(max_bytes);

    const std::size_t string_byte_length = utf8_string.size();
    std::size_t       byte_pos           = 0;

    while (byte_pos < string_byte_length && result.size() < max_bytes)
    {
        const unsigned char first_byte = static_cast<unsigned char>(utf8_string[byte_pos]);
        const std::size_t char_byte_length = utf8CharByteLength(first_byte);

        const std::string current_char = utf8_string.substr(byte_pos, char_byte_length);

        // Check extension table first: extension characters are encoded as
        // two unpacked bytes - ESC (0x1B) followed by the extension code.
        const auto& gsm7_ext_map = utf8ToGsm7ExtMap();
        const auto  ext_it       = gsm7_ext_map.find(current_char);
        if (ext_it != gsm7_ext_map.end())
        {
            if (result.size() + 2u <= max_bytes)
            {
                result.push_back(0x1Bu);          // ESC
                result.push_back(ext_it->second); // extension code
            }
            // else: no room for the two-byte pair - silently drop
        }
        else
        {
            const auto& gsm7_map = utf8ToGsm7Map();
            const auto  it       = gsm7_map.find(current_char);
            result.push_back(it != gsm7_map.end() ? it->second : uint8_t{0x3F});
        }

        byte_pos += char_byte_length;
    }

    return result;
}

// ---------------------------------------------------------------------------
// SimPhonebook::decodeGsm7bitUnpacked
// ---------------------------------------------------------------------------

std::string SimPhonebook::decodeGsm7bitUnpacked(const std::vector<uint8_t>& bytes)
{
    std::string result;
    bool next_is_extension = false;

    for (const uint8_t byte : bytes)
    {
        if (byte == 0xFF) break;  // end-of-field sentinel

        if (next_is_extension)
        {
            // Look up in extension table; entries outside the 10 defined ones
            // are space (unknown extension character fallback).
            if (byte < 128)
                result += GSM7_EXT_TO_UTF8[byte];
            else
                result += '?';  // malformed - high bit set in unpacked GSM-7
            next_is_extension = false;
        }
        else if (byte == 0x1B)
        {
            // ESC: next byte selects from the extension table.
            next_is_extension = true;
        }
        else if (byte < 128)
        {
            result += GSM7_TO_UTF8[byte];
        }
        else
        {
            result += '?';  // malformed - high bit set in unpacked GSM-7
        }
    }

    // Bare ESC at end of data: emit space (same convention as packed decoder)
    if (next_is_extension)
        result += ' ';

    return result;
}

// ---------------------------------------------------------------------------
// shortenName
// ---------------------------------------------------------------------------

std::string SimPhonebook::shortenName(const std::string& surname,
                                       const std::string& given_names,
                                       std::size_t        max_chars)
{
    if (max_chars == 0 || surname.empty())
    {
        return {};
    }

    // -----------------------------------------------------------------------
    // Helper: count Unicode code points in a UTF-8 string.
    // -----------------------------------------------------------------------
    const auto countCodePoints = [](const std::string& utf8) -> std::size_t
    {
        std::size_t count    = 0;
        std::size_t byte_pos = 0;

        while (byte_pos < utf8.size())
        {
            const unsigned char first = static_cast<unsigned char>(utf8[byte_pos]);

            if      ((first & 0x80) == 0x00) byte_pos += 1;
            else if ((first & 0xE0) == 0xC0) byte_pos += 2;
            else if ((first & 0xF0) == 0xE0) byte_pos += 3;
            else if ((first & 0xF8) == 0xF0) byte_pos += 4;
            else                             byte_pos += 1;  // malformed - skip

            ++count;
        }
        return count;
    };

    // -----------------------------------------------------------------------
    // Helper: return the first @p n code points of @p utf8 as a UTF-8 string.
    // -----------------------------------------------------------------------
    const auto takeCodePoints = [](const std::string& utf8,
                                   std::size_t        n) -> std::string
    {
        std::size_t byte_pos   = 0;
        std::size_t char_count = 0;

        while (byte_pos < utf8.size() && char_count < n)
        {
            const unsigned char first = static_cast<unsigned char>(utf8[byte_pos]);

            std::size_t char_len = 1;
            if      ((first & 0x80) == 0x00) char_len = 1;
            else if ((first & 0xE0) == 0xC0) char_len = 2;
            else if ((first & 0xF0) == 0xE0) char_len = 3;
            else if ((first & 0xF8) == 0xF0) char_len = 4;

            byte_pos += char_len;
            ++char_count;
        }

        return utf8.substr(0, byte_pos);
    };

    // -----------------------------------------------------------------------
    // Special case: N=1 - the single character always comes from surname.
    // (surname is guaranteed non-empty by the guard above.)
    // -----------------------------------------------------------------------
    if (max_chars == 1)
    {
        return takeCodePoints(surname, 1);
    }

    // -----------------------------------------------------------------------
    // Case A: surname only - take up to max_chars code points.
    // -----------------------------------------------------------------------
    if (given_names.empty())
    {
        return takeCodePoints(surname, max_chars);
    }

    // -----------------------------------------------------------------------
    // Case B: surname + given names (max_chars >= 2).
    //
    //   surname_chars = min(max_chars - 1, countCodePoints(surname))
    //   given_chars   = max_chars - surname_chars
    //   result        = surname[0..surname_chars) + given[0..given_chars)
    //
    // The given-name tokens from the `given_names` field are concatenated without
    // spaces (same behaviour as before the split).
    // -----------------------------------------------------------------------
    const std::size_t surname_cp     = countCodePoints(surname);
    const std::size_t surname_budget = std::min(max_chars - 1u, surname_cp);

    // Build concatenated given names: strip internal spaces so that
    // "Firstname Middle1" → "FirstnameMiddle1" (matches legacy behaviour).
    std::string rest;
    std::size_t pos = 0;
    while (pos < given_names.size())
    {
        while (pos < given_names.size() && given_names[pos] == ' ') { ++pos; }
        const std::size_t token_start = pos;
        while (pos < given_names.size() && given_names[pos] != ' ') { ++pos; }
        rest += given_names.substr(token_start, pos - token_start);
    }

    const std::size_t rest_budget = max_chars - surname_budget;

    return takeCodePoints(surname, surname_budget)
           + takeCodePoints(rest, rest_budget);
}

// ---------------------------------------------------------------------------
// decodeAdnRecord
// ---------------------------------------------------------------------------

PhonebookEntry SimPhonebook::decodeAdnRecord(const std::vector<uint8_t>& raw_record,
                                              int                         record_index)
{
    PhonebookEntry entry;
    entry.record_index = record_index;
    entry.is_empty     = false;

    if (raw_record.empty())
    {
        entry.is_empty = true;
        return entry;
    }

    // EF_ADN record layout (ETSI TS 151 011 clause 10.6.1):
    // All byte indices below are 1-based per the spec; in zero-indexed
    // code, spec byte K = record[K-1].
    //   Bytes 1  .. N-14 : Alpha identifier (name field)
    //   Byte  N-13       : Length of BCD number (in bytes, including TON/NPI)
    //   Byte  N-12       : TON/NPI byte
    //   Bytes N-11.. N-2 : BCD dialling number (10 bytes)
    //   Byte  N-1        : Capability/Configuration record identifier
    //   Byte  N          : Extension1 record identifier

    const std::size_t record_size = raw_record.size();
    if (record_size < 14)
    {
        entry.is_empty = true;
        return entry;
    }

    // Check for empty record (all 0xFF)
    bool all_ff = true;
    for (const uint8_t raw_byte : raw_record)
    {
        if (raw_byte != 0xFF)
        {
            all_ff = false;
            break;
        }
    }
    if (all_ff)
    {
        entry.is_empty = true;
        return entry;
    }

    // Name field: bytes 0..(record_size - 14)
    const std::size_t name_field_length    = record_size - 14;
    const std::size_t number_length_offset = record_size - 14;   // same as name end
    const std::size_t ton_npi_offset       = record_size - 13;
    const std::size_t bcd_data_offset      = record_size - 12;
    const std::size_t bcd_data_length      = 10;

    // Decode name
    const uint8_t name_first_byte = raw_record[0];
    std::vector<uint8_t> name_field_bytes(raw_record.begin(),
                                           raw_record.begin()
                                               + static_cast<std::ptrdiff_t>(name_field_length));

    // Remove trailing 0xFF padding from name field
    while (!name_field_bytes.empty() && name_field_bytes.back() == 0xFF)
    {
        name_field_bytes.pop_back();
    }

    if (!name_field_bytes.empty())
    {
        std::string full_name;
        if (name_first_byte == 0x80 || name_first_byte == 0x81 || name_first_byte == 0x82)
        {
            full_name = decodeUcs2Name(name_field_bytes);
        }
        else
        {
            // GSM-7 unpacked: one byte per character (ETSI TS 151 011 §10.6.1)
            full_name = decodeGsm7bitUnpacked(name_field_bytes);
        }

        // Split full name into surname (first space-delimited token) and names (rest)
        const std::size_t space_pos = full_name.find(' ');
        if (space_pos == std::string::npos)
        {
            entry.surname     = full_name;
            entry.given_names = {};
        }
        else
        {
            entry.surname     = full_name.substr(0, space_pos);
            entry.given_names = full_name.substr(space_pos + 1);
        }
    }

    // Decode phone number
    const uint8_t bcd_number_length_in_bytes = raw_record[number_length_offset];
    const uint8_t ton_npi_byte               = raw_record[ton_npi_offset];

    if (bcd_number_length_in_bytes != 0xFF && bcd_number_length_in_bytes > 0)
    {
        // The length byte counts the TON/NPI byte plus BCD bytes
        // Actual BCD data length = bcd_number_length_in_bytes - 1
        const uint8_t actual_bcd_byte_count =
            static_cast<uint8_t>(bcd_number_length_in_bytes - 1);

        std::vector<uint8_t> bcd_data_bytes(
            raw_record.begin() + static_cast<std::ptrdiff_t>(bcd_data_offset),
            raw_record.begin() + static_cast<std::ptrdiff_t>(bcd_data_offset)
                               + static_cast<std::ptrdiff_t>(
                                     std::min(static_cast<std::size_t>(actual_bcd_byte_count),
                                              bcd_data_length)));

        // Number of semi-octets: each BCD byte holds 2 digits, but when the
        // high nibble of the last byte is 0xF the final semi-octet is padding
        // and must not be counted (ETSI TS 151 011 §10.5.1).
        const uint8_t last_bcd_byte =
            raw_record[bcd_data_offset
                       + static_cast<std::size_t>(actual_bcd_byte_count) - 1u];
        const bool last_nibble_is_pad = ((last_bcd_byte & 0xF0u) == 0xF0u);
        const uint8_t num_semi_octets =
            static_cast<uint8_t>(actual_bcd_byte_count * 2
                                  - (last_nibble_is_pad ? 1u : 0u));

        entry.number = decodeBcdNumber(bcd_data_bytes, num_semi_octets, ton_npi_byte);
    }

    return entry;
}

// ---------------------------------------------------------------------------
// encodeAdnRecord
// ---------------------------------------------------------------------------

std::vector<uint8_t> SimPhonebook::encodeAdnRecord(const PhonebookEntry& entry,
                                                     uint16_t              record_length,
                                                     bool                  ascii_only)
{
    // Sanity: minimum EF_ADN record size is 14 bytes
    if (record_length < 14)
    {
        throw SimException("Record length too small for EF_ADN encoding");
    }

    const std::size_t name_field_length = static_cast<std::size_t>(record_length) - 14;
    const std::size_t bcd_field_length  = 10;  // always 10 bytes in EF_ADN

    std::vector<uint8_t> encoded_record(record_length, 0xFF);

    // ---- Encode name field ----
    // Reconstruct the combined name string from the two CSV columns:
    // surname + (space + given_names) when given_names is non-empty.
    const std::string full_name = entry.given_names.empty()
                                  ? entry.surname
                                  : entry.surname + ' ' + entry.given_names;

    if (!full_name.empty() && name_field_length > 0)
    {
        if (ascii_only || isEncodableAsGsm7bit(full_name))
        {
            // GSM-7 unpacked: one byte per character (ETSI TS 151 011 §10.6.1)
            std::vector<uint8_t> gsm7_bytes =
                encodeGsm7bitUnpacked(full_name, name_field_length);

            if (gsm7_bytes.size() > name_field_length)
            {
                gsm7_bytes.resize(name_field_length);
            }

            std::copy(gsm7_bytes.begin(), gsm7_bytes.end(), encoded_record.begin());
        }
        else
        {
            // UCS-2 encoding
            std::vector<uint8_t> ucs2_bytes = encodeUcs2Name(full_name, name_field_length);

            if (ucs2_bytes.size() > name_field_length)
            {
                // Determine per-form overhead so truncation never splits a
                // 2-byte UCS-2 code point in the middle.
                // 0x80: 1-byte marker + 2 bytes/char
                // 0x81: 3-byte header + 1 byte/char (already bounded by encoder)
                // 0x82: 4-byte header + 1 byte/char (already bounded by encoder)
                std::size_t overhead = 1; // default: form 0x80
                if (!ucs2_bytes.empty() && ucs2_bytes[0] == 0x81)
                {
                    overhead = 3;
                }
                else if (!ucs2_bytes.empty() && ucs2_bytes[0] == 0x82)
                {
                    overhead = 4;
                }
                // Round the usable payload down to an even number of bytes so
                // that each 2-byte UCS-2 character is kept complete (form 0x80).
                // Forms 0x81/0x82 use 1 byte/char so the round-down is a no-op.
                const std::size_t bytes_per_char = (overhead == 1) ? 2u : 1u;
                const std::size_t usable =
                    ((name_field_length - overhead) / bytes_per_char) * bytes_per_char;
                ucs2_bytes.resize(overhead + usable);
            }

            std::copy(ucs2_bytes.begin(), ucs2_bytes.end(), encoded_record.begin());
        }
    }

    // ---- Encode phone number ----
    if (!entry.number.empty())
    {
        uint8_t              ton_npi_byte;
        std::vector<uint8_t> bcd_bytes =
            encodeBcdNumber(entry.number, bcd_field_length, ton_npi_byte);

        if (bcd_bytes.size() > bcd_field_length)
        {
            bcd_bytes.resize(bcd_field_length);
        }

        // Dual EXT1-pointer convention for EF_ADN records:
        //   • Byte [record_size - 14] (= number_length_offset below): the
        //     standard BCD-number-length byte per TS 151 011 §10.6.1.  When
        //     the number overflows 20 BCD digits, a companion EF_EXT1 record
        //     holds the extra digits; this is spec-defined.
        //   • Byte [name_field_length - 1] (= last alpha byte): industry-
        //     practice name-overflow pointer.  Commercial SIM tools write the
        //     1-based EF_EXT1 record number here when the name is longer than
        //     the ADN alpha field.  The ETSI spec is silent on alpha overflow;
        //     this convention is de facto standard across SIM management tools.
        // Length byte = count of actual BCD bytes + 1 (for TON/NPI)
        const uint8_t bcd_length_byte =
            static_cast<uint8_t>(bcd_bytes.size() + 1);

        const std::size_t number_length_offset = record_length - 14;
        const std::size_t ton_npi_offset        = record_length - 13;
        const std::size_t bcd_data_offset       = record_length - 12;

        encoded_record[number_length_offset] = bcd_length_byte;
        encoded_record[ton_npi_offset]       = ton_npi_byte;

        std::copy(bcd_bytes.begin(), bcd_bytes.end(),
                  encoded_record.begin()
                      + static_cast<std::ptrdiff_t>(bcd_data_offset));
    }

    return encoded_record;
}

// ---------------------------------------------------------------------------
// parsePbrRecords
// ---------------------------------------------------------------------------

PbrInfo SimPhonebook::parsePbrRecords(
    const std::vector<std::vector<uint8_t>>& pbr_records)
{
    PbrInfo info;

    for (const std::vector<uint8_t>& record : pbr_records)
    {
        // EF_PBR uses a two-level TLV structure (3GPP TS 31.102 §4.4.2.1):
        //
        //   Outer level: container tags A8 / A9 / AA (Type 1 / 2 / 3 phonebook)
        //     Inner level (inside each container): EF descriptors
        //       0xC0 - EF_ADN  file identifier (2-byte big-endian FID)
        //       0xC2 - EF_EXT1 file identifier (2-byte big-endian FID)
        //       0xC4 - EF_ANR  file identifier (2-byte big-endian FID)
        //
        // Walk the outer TLV list first; for each recognised container tag
        // recurse into its value bytes.

        // Helper lambda: process a flat TLV sequence for 0xC0 and 0xC2 tags.
        const auto parseFlatTlv = [&](const uint8_t* data, std::size_t len)
        {
            std::size_t p = 0;
            while (p + 2u <= len)
            {
                const uint8_t tag = data[p];
                const uint8_t tl  = data[p + 1u];
                p += 2u;

                if (p + static_cast<std::size_t>(tl) > len)
                {
                    break;  // malformed TLV - stop
                }

                if (tag == 0xC0 && tl >= 2u)
                {
                    info.ef_adn_fid =
                        static_cast<uint16_t>(
                            (static_cast<uint16_t>(data[p]) << 8) | data[p + 1u]);
                    info.valid = true;
                }
                else if (tag == 0xC2 && tl >= 2u)
                {
                    info.ef_ext1_fid =
                        static_cast<uint16_t>(
                            (static_cast<uint16_t>(data[p]) << 8) | data[p + 1u]);
                    info.valid = true;
                }

                p += static_cast<std::size_t>(tl);
            }
        };

        std::size_t pos = 0;
        while (pos + 2u <= record.size())
        {
            const uint8_t outer_tag = record[pos];
            const uint8_t outer_len = record[pos + 1u];
            pos += 2u;

            if (pos + static_cast<std::size_t>(outer_len) > record.size())
            {
                break;  // malformed outer TLV - stop
            }

            if (outer_tag == 0xA8 || outer_tag == 0xA9 || outer_tag == 0xAA)
            {
                // Two-level structure: walk inner TLV inside the container.
                parseFlatTlv(record.data() + pos,
                             static_cast<std::size_t>(outer_len));
            }
            else if (outer_tag == 0xC0 || outer_tag == 0xC2)
            {
                // Flat structure: the EF descriptor tags appear directly at the
                // top level (some SIM implementations omit the A8/A9/AA wrapper).
                // Back up two bytes so parseFlatTlv sees the full TLV triplet.
                parseFlatTlv(record.data() + pos - 2u,
                             record.size() - (pos - 2u));
                break;  // parseFlatTlv consumed the rest of the record
            }
            else if (outer_tag == 0xFF)
            {
                break;  // end-of-record padding - stop
            }

            pos += static_cast<std::size_t>(outer_len);
        }
    }

    return info;
}

// ---------------------------------------------------------------------------
// readExt1Chain
// ---------------------------------------------------------------------------

std::vector<uint8_t> SimPhonebook::readExt1Chain(
    const std::vector<std::vector<uint8_t>>& ext1_records,
    uint8_t                                   first_record_num)
{
    static constexpr uint8_t  EXT1_TYPE_ADDITIONAL_DATA = 0x02;
    static constexpr uint8_t  EXT1_RECORD_LENGTH        = 13u;
    // EF_EXT1 record layout (TS 151 011 §10.5.10, 13 bytes):
    //   byte[0]  = record type (0x02 = additional data)
    //   byte[1]  = length of valid data in payload (0..10)
    //   byte[2..11] = payload data (up to 10 bytes)
    //   byte[12] = next-record pointer (0xFF = end of chain)
    static constexpr uint8_t  EXT1_PAYLOAD_BYTES        = 10u;
    static constexpr uint8_t  EXT1_END_OF_CHAIN         = 0xFF;
    // E.164 allows at most 15 digits; 10 EXT1 records × 10 bytes each = 100 bytes,
    // enough for 50 UCS-2 characters - far more than any real phone number or name
    // could ever need.  The limit exists solely to terminate the chain loop
    // if a corrupt SIM card contains a circular EXT1 next-record pointer.
    static constexpr unsigned MAX_CHAIN_LENGTH          = 10u;

    std::vector<uint8_t> result;

    uint8_t  current_rec_num = first_record_num;
    unsigned chain_steps     = 0;

    while (current_rec_num != EXT1_END_OF_CHAIN
           && current_rec_num != 0x00
           && chain_steps < MAX_CHAIN_LENGTH)
    {
        // Record numbers are 1-based; vector is 0-indexed
        const std::size_t vec_index =
            static_cast<std::size_t>(current_rec_num) - 1u;

        if (vec_index >= ext1_records.size())
        {
            break;  // record number out of range
        }

        const std::vector<uint8_t>& ext1_rec = ext1_records[vec_index];

        if (ext1_rec.size() < EXT1_RECORD_LENGTH)
        {
            break;  // truncated record
        }

        const uint8_t record_type = ext1_rec[0];

        if (record_type != EXT1_TYPE_ADDITIONAL_DATA)
        {
            break;  // not an additional-data record - stop
        }

        // Bytes 1..11 are the additional name bytes: byte[1] is the length
        // field (number of valid data bytes in the payload, per TS 151 011
        // §10.5.10), and byte[2..11] = payload data (up to 10 bytes).
        // Use the length field rather than scanning for 0xFF so that UCS-2
        // names containing 0xFF as a valid code-point byte are not truncated.
        const uint8_t ext1_data_len =
            std::min(ext1_rec[1], static_cast<uint8_t>(EXT1_PAYLOAD_BYTES));
        for (std::size_t byte_index = 0; byte_index < ext1_data_len; ++byte_index)
        {
            // Payload starts at index 2 (after type byte and length byte)
            const std::size_t payload_index = 2u + byte_index;
            if (payload_index >= ext1_rec.size())
            {
                break;  // guard against malformed record
            }
            result.push_back(ext1_rec[payload_index]);
        }

        // Byte 12 is the next-record pointer
        current_rec_num = ext1_rec[EXT1_RECORD_LENGTH - 1u];
        ++chain_steps;
    }

    return result;
}

// ---------------------------------------------------------------------------
// writeExt1Chain
// ---------------------------------------------------------------------------

uint8_t SimPhonebook::writeExt1Chain(
    const std::vector<uint8_t>&        extra_bytes,
    std::vector<std::vector<uint8_t>>& ext1_records)
{
    static constexpr uint8_t EXT1_TYPE_ADDITIONAL_DATA = 0x02;
    // EF_EXT1 record layout (TS 151 011 §10.5.10, 13 bytes):
    //   byte[0]  = record type (0x02 = additional data)
    //   byte[1]  = length of valid data in payload (0..10)
    //   byte[2..11] = payload data (up to 10 bytes)
    //   byte[12] = next-record pointer (0xFF = end of chain)
    static constexpr uint8_t EXT1_PAYLOAD_BYTES        = 10u;
    static constexpr uint8_t EXT1_END_OF_CHAIN         = 0xFF;
    static constexpr uint8_t EXT1_RECORD_LENGTH        = 13u;

    if (extra_bytes.empty())
    {
        return EXT1_END_OF_CHAIN;
    }

    // Determine how many EXT1 records we need
    const std::size_t num_records_needed =
        (extra_bytes.size() + EXT1_PAYLOAD_BYTES - 1u) / EXT1_PAYLOAD_BYTES;

    // Find free EXT1 slots (non-consecutive is fine; linked via record pointers).
    // We need to collect the slot indices first, then fill them
    std::vector<std::size_t> free_slots;
    free_slots.reserve(num_records_needed);

    for (std::size_t i = 0; i < ext1_records.size(); ++i)
    {
        const std::vector<uint8_t>& slot = ext1_records[i];

        // A free slot is one where the first byte is 0xFF (never written) or
        // 0x00 (erased/cleared); both are treated as unallocated per
        // ETSI TS 151 011 §10.5.10 which defines type byte values 0x01 and 0x02
        // as the only valid (allocated) states.
        const bool is_free = slot.empty()
            || slot[0] == 0xFF
            || slot[0] == 0x00;

        if (is_free)
        {
            free_slots.push_back(i);
            if (free_slots.size() == num_records_needed)
            {
                break;
            }
        }
    }

    if (free_slots.size() < num_records_needed)
    {
        // Not enough free slots
        return EXT1_END_OF_CHAIN;
    }

    // Fill the allocated slots with chunked extra_bytes
    for (std::size_t chain_index = 0; chain_index < num_records_needed; ++chain_index)
    {
        const std::size_t slot_vec_index = free_slots[chain_index];
        const std::size_t payload_start  = chain_index * EXT1_PAYLOAD_BYTES;
        const std::size_t payload_end    =
            std::min(payload_start + EXT1_PAYLOAD_BYTES, extra_bytes.size());
        const uint8_t chunk_len = static_cast<uint8_t>(payload_end - payload_start);

        // Ensure the slot vector has the correct size; initialise to 0xFF (padding)
        ext1_records[slot_vec_index].assign(EXT1_RECORD_LENGTH, 0xFF);

        std::vector<uint8_t>& slot = ext1_records[slot_vec_index];
        // NOTE: ETSI TS 151 011 §10.6.3 defines EF_EXT1 record type 0x02 as
        // "additional data" — the spec introduces this type in the context of
        // BCD phone-number overflow and does NOT define any mechanism for
        // alpha-identifier (name) overflow.  Using type 0x02 records here to
        // carry extra name bytes is therefore an industry practice, not a spec
        // requirement: the record type is reused because it is the only defined
        // non-empty type, and commercial SIM management tools (e.g. SIM Editor,
        // SIMTracer, various OTA provisioning platforms) follow the same
        // convention, making it de facto standard.
        slot[0] = EXT1_TYPE_ADDITIONAL_DATA;
        // byte[1] = length of valid data in the payload (per TS 151 011 §10.5.10)
        slot[1] = chunk_len;

        // byte[2..2+chunk_len-1] = payload data; remaining bytes stay 0xFF
        for (std::size_t byte_index = payload_start; byte_index < payload_end; ++byte_index)
        {
            slot[2u + (byte_index - payload_start)] = extra_bytes[byte_index];
        }

        // Set the next-record pointer (byte 12, the last byte of the 13-byte record)
        if (chain_index + 1u < num_records_needed)
        {
            // Point to the next allocated slot (1-based)
            slot[EXT1_RECORD_LENGTH - 1u] =
                static_cast<uint8_t>(free_slots[chain_index + 1u] + 1u);
        }
        else
        {
            slot[EXT1_RECORD_LENGTH - 1u] = EXT1_END_OF_CHAIN;
        }
    }

    // Return 1-based record number of the first allocated slot
    return static_cast<uint8_t>(free_slots[0] + 1u);
}

// ---------------------------------------------------------------------------
// loadExt1Records
// ---------------------------------------------------------------------------

std::pair<std::vector<std::vector<uint8_t>>, uint16_t> SimPhonebook::loadExt1Records()
{
    // -----------------------------------------------------------------------
    // Step 1: SELECT EF_PBR under ADF_USIM and read its records
    // Note: ADF_USIM is accessed via the well-known short FID 0x7FFF
    // (TS 131 102 §4.2).  The canonical access method is SELECT-by-AID
    // (performed earlier in detectCardType); 0x7FFF works on all standard
    // USIM cards but may not be supported by non-standard UICCs.
    // -----------------------------------------------------------------------
    const std::vector<uint16_t> pbr_path =
        { SimFileId::MF, SimFileId::ADF_USIM, SimFileId::EF_PBR };

    std::vector<std::vector<uint8_t>> pbr_raw_records;
    uint16_t ext1_fid = SimFileId::EF_EXT1;  // default well-known FID

    try
    {
        ApduResponse pbr_fci_resp =
            filesystem_.selectByPath(pbr_path, /*return_fci=*/true);
        if (filesystem_.debug())
        {
            std::cerr << "DEBUG FCI raw (" << pbr_fci_resp.data.size() << " bytes) [EF_PBR]\n";
        }
        FileProperties pbr_props =
            SimFilesystem::parseFci(pbr_fci_resp.data);

        if (pbr_props.record_length > 0 && pbr_props.number_of_records > 0)
        {
            for (uint16_t rec_num = 1;
                 rec_num <= pbr_props.number_of_records;
                 ++rec_num)
            {
                pbr_raw_records.push_back(
                    filesystem_.readRecord(rec_num, pbr_props.record_length, pbr_props.number_of_records));
            }
        }
    }
    catch (const SimException& ex)
    {
        std::cout << msg(MessageId::PBR_NOT_FOUND) << "\n";
        (void)ex;
        // Fall through - we will still try the well-known EF_EXT1 FID
    }

    // -----------------------------------------------------------------------
    // Step 2: Parse EF_PBR to discover the EF_EXT1 FID
    // -----------------------------------------------------------------------
    if (!pbr_raw_records.empty())
    {
        const PbrInfo pbr_info = parsePbrRecords(pbr_raw_records);

        if (pbr_info.valid)
        {
            if (pbr_info.ef_adn_fid != 0x0000)
            {
                std::cout << msgf(MessageId::PBR_ADN_FID,
                                  static_cast<unsigned int>(pbr_info.ef_adn_fid)) << "\n";
            }
            if (pbr_info.ef_ext1_fid != 0x0000)
            {
                std::cout << msgf(MessageId::PBR_EXT1_FID,
                                  static_cast<unsigned int>(pbr_info.ef_ext1_fid)) << "\n";
                ext1_fid = pbr_info.ef_ext1_fid;
            }
        }
        else
        {
            std::cout << msgf(MessageId::PBR_PARSE_ERROR, "no recognized tags found") << "\n";
        }
    }

    // -----------------------------------------------------------------------
    // Step 3: SELECT EF_EXT1 (using discovered FID or well-known fallback)
    //         and read all its records.
    //
    // Use the same parent DF that was resolved for EF_ADN.  On USIM cards
    // where EF_ADN fell back to DF_TELECOM, EF_EXT1 lives there too; using
    // ADF_USIM unconditionally would produce SW 6A82 on such cards.
    // -----------------------------------------------------------------------
    const std::vector<uint16_t> ext1_path =
        { SimFileId::MF, adn_parent_df_, ext1_fid };

    try
    {
        ApduResponse ext1_fci_resp =
            filesystem_.selectByPath(ext1_path, /*return_fci=*/true);
        if (filesystem_.debug())
        {
            std::cerr << "DEBUG FCI raw (" << ext1_fci_resp.data.size() << " bytes) [EF_EXT1]\n";
        }
        FileProperties ext1_props =
            SimFilesystem::parseFci(ext1_fci_resp.data);

        if (ext1_props.record_length == 0 || ext1_props.number_of_records == 0)
        {
            return { {}, ext1_fid };
        }

        std::vector<std::vector<uint8_t>> ext1_records;
        ext1_records.reserve(ext1_props.number_of_records);

        for (uint16_t rec_num = 1;
             rec_num <= ext1_props.number_of_records;
             ++rec_num)
        {
            ext1_records.push_back(
                filesystem_.readRecord(rec_num, ext1_props.record_length, ext1_props.number_of_records));
        }

        return { std::move(ext1_records), ext1_fid };
    }
    catch (const SimException& ex)
    {
        // EF_EXT1 not found - silently degrade to plain ADN (EF_PBR absence
        // was already reported in the catch block above if applicable).
        (void)ex;
        return { {}, ext1_fid };
    }
}

} // namespace simcm
