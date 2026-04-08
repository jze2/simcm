/**
 * @file sim_filesystem.cpp
 * @brief Implementation of SIM card filesystem access.
 *
 * APDU encoding follows:
 *  - ETSI TS 102 221 v16.4.0 - UICC-Terminal Interface
 *  - ETSI TS 151 011 v4.15.0 - GSM SIM Application Specification
 */

#include "sim_filesystem.hpp"
#include "apdu_constants.hpp"
#include "messages.hpp"
#include "secure_util.hpp"

#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace simcm {

// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------

SimFilesystem::SimFilesystem(ISCardApi& card_api)
    : card_api_(card_api)
{
}

// ---------------------------------------------------------------------------
// Debug mode
// ---------------------------------------------------------------------------

void SimFilesystem::setDebug(bool enable) noexcept
{
    debug_ = enable;
}

bool SimFilesystem::debug() const noexcept
{
    return debug_;
}

void SimFilesystem::setCardType(CardType type) noexcept
{
    card_type_ = type;
}

// ---------------------------------------------------------------------------
// Transactions
// ---------------------------------------------------------------------------

void SimFilesystem::beginTransaction()
{
    const LONG rv = card_api_.beginTransaction();
    if (rv != SCARD_S_SUCCESS)
    {
        throw SimException(
            msgf(MessageId::PCSC_BEGIN_TRANSACTION_FAILED,
                 pcsc_stringify_error(rv),
                 static_cast<unsigned int>(rv)));
    }
}

void SimFilesystem::endTransaction()
{
    const LONG rv = card_api_.endTransaction();
    if (rv != SCARD_S_SUCCESS)
    {
        throw SimException(
            msgf(MessageId::PCSC_END_TRANSACTION_FAILED,
                 pcsc_stringify_error(rv),
                 static_cast<unsigned int>(rv)));
    }
}

// ---------------------------------------------------------------------------
// Internal hex-dump helper (file-local)
// ---------------------------------------------------------------------------

namespace {

/**
 * @brief Format a byte vector as an uppercase hex string.
 *
 * Each byte is printed as two hex digits separated by a space.
 * Example: {0x00, 0xA4, 0x04} → "00 A4 04"
 *
 * @param bytes  Bytes to format.
 * @return       Hex string.
 */
[[nodiscard]] std::string formatHex(const std::vector<uint8_t>& bytes)
{
    std::ostringstream ss;
    for (std::size_t index = 0; index < bytes.size(); ++index)
    {
        if (index > 0) { ss << ' '; }
        ss << std::hex << std::uppercase << std::setfill('0')
           << std::setw(2) << static_cast<unsigned int>(bytes[index]);
    }
    return ss.str();
}

} // anonymous namespace

// Bring APDU constants into scope for readability throughout this file.
using namespace simcm::apdu;

// ---------------------------------------------------------------------------
// File selection
// ---------------------------------------------------------------------------

ApduResponse SimFilesystem::selectByFileId(uint16_t file_id, bool return_fci)
{
    // ETSI TS 102 221 clause 11.1.1 - SELECT command
    // CLA=00, INS=A4, P1=00 (select by FID)
    // P2: UICC/USIM cards use 0x04 (return FCI template, TS 102 221 §11.1.1).
    //     Legacy GSM SIM cards use 0x00 (return FCI, TS 151 011 §9.2.1);
    //     they reject P2=0x04 with SW 6A86 (incorrect P1/P2 parameters).
    //     When no FCI is needed both card families accept 0x0C.
    const uint8_t p2_fci = (card_type_ == CardType::USIM)
                               ? SELECT_P2_FCI_USIM
                               : SELECT_P2_FCI_GSM;
    // GSM SIM cards (TS 151 011) require CLA=0xA0; UICC/USIM cards use CLA=0x00.
    const uint8_t cla = (card_type_ == CardType::SIM) ? CLA_GSM : CLA_STANDARD;
    ApduCommand select_command;
    select_command.cla    = cla;
    select_command.ins    = INS_SELECT;
    select_command.p1     = SELECT_P1_BY_FID;
    select_command.p2     = return_fci ? p2_fci : 0x0C;
    select_command.data   = {
        static_cast<uint8_t>((file_id >> 8) & 0xFF),
        static_cast<uint8_t>( file_id       & 0xFF)
    };
    select_command.le     = 0;
    select_command.has_le = false;

    const std::string fid_name = [file_id]() {
        std::ostringstream ss;
        ss << std::hex << std::uppercase << std::setfill('0')
           << std::setw(4) << static_cast<unsigned int>(file_id);
        return ss.str();
    }();

    if (debug_)
    {
        std::cerr << msgf(MessageId::SELECTING_FILE, fid_name.c_str()) << "\n";
    }

    ApduResponse response = transmitApdu(select_command);

    if (!response.isSuccess())
    {
        const std::string sw_description =
            describeStatusWord(response.sw1, response.sw2);

        if (response.sw1 == 0x6A && response.sw2 == 0x82)
        {
            throw SimException(
                msgf(MessageId::FILE_NOT_FOUND, fid_name.c_str()),
                response.statusWord());
        }

        // Explicit throws for actionable status words (§3.9)
        const uint16_t sw = response.statusWord();
        if (sw == 0x6283)
            throw SimException(msg(MessageId::SW_FILE_DEACTIVATED), sw);
        if (sw == 0x6B00)
            throw SimException(msg(MessageId::SW_WRONG_P1P2), sw);
        if (sw == 0x6D00)
            throw SimException(msg(MessageId::SW_INS_NOT_SUPPORTED), sw);
        if (sw == 0x6E00)
            throw SimException(msg(MessageId::SW_CLASS_NOT_SUPPORTED), sw);

        throw SimException(
            msgf(MessageId::APDU_ERROR,
                 static_cast<unsigned int>(response.sw1),
                 static_cast<unsigned int>(response.sw2),
                 sw_description.c_str()),
            response.statusWord());
    }

    if (debug_)
    {
        std::cerr << msg(MessageId::FILE_SELECTED_OK) << "\n";
    }
    return response;
}

ApduResponse SimFilesystem::selectByPath(const std::vector<uint16_t>& path,
                                         bool return_fci)
{
    if (path.empty())
    {
        throw SimException("selectByPath: called with empty path");
    }

    ApduResponse last_response{};
    for (std::size_t step_index = 0; step_index < path.size(); ++step_index)
    {
        const bool is_last_step = (step_index == path.size() - 1);
        last_response = selectByFileId(path[step_index],
                                       is_last_step && return_fci);
    }
    return last_response;
}

// ---------------------------------------------------------------------------
// FCI parsing helpers
// ---------------------------------------------------------------------------

namespace {

/// Minimal TLV iterator for the UICC FCP template (ETSI TS 102 221 §11.1.1.3).
/// Supports BER-TLV definite-length encoding including multi-byte forms:
///   - 0x00..0x7F : short form (length in one byte)
///   - 0x81 LL    : two-byte form (length in next byte)
///   - 0x82 HH LL : three-byte form (length in next two bytes, big-endian)
/// Usage:
///   TlvReader tlv(data, start, end);
///   while (tlv.next()) { switch (tlv.tag) { ... } }
struct TlvReader
{
    TlvReader(const std::vector<uint8_t>& data,
              std::size_t                 start,
              std::size_t                 end)
        : data_(data), pos_(start), end_(end) {}

    /// Advance to the next TLV item.
    /// Returns false when the data is exhausted or malformed.
    bool next()
    {
        if (pos_ >= end_ || pos_ >= data_.size())
        {
            return false;
        }
        tag = data_[pos_];
        ++pos_;

        // Decode BER-TLV definite-length field (TS 102 221 §5.2.2.2)
        if (pos_ >= data_.size() || pos_ >= end_)
        {
            return false;
        }
        const uint8_t first_len_byte = data_[pos_];
        ++pos_;

        if (first_len_byte <= 0x7F)
        {
            // Short form: length is in this byte directly
            length = first_len_byte;
        }
        else if (first_len_byte == 0x81)
        {
            // Two-byte form: next byte holds the length
            if (pos_ >= data_.size() || pos_ >= end_)
            {
                return false;
            }
            length = data_[pos_];
            ++pos_;
        }
        else if (first_len_byte == 0x82)
        {
            // Three-byte form: next two bytes hold the length (big-endian)
            if (pos_ + 1 >= data_.size() || pos_ + 1 >= end_)
            {
                return false;
            }
            length = static_cast<uint16_t>(
                (static_cast<uint16_t>(data_[pos_]) << 8) | data_[pos_ + 1]);
            pos_ += 2;
        }
        else
        {
            // Unsupported or indefinite form — treat as malformed
            return false;
        }

        value_start = pos_;
        if (value_start + length > data_.size())
        {
            return false;
        }
        pos_ = value_start + length;
        return true;
    }

    /// True if there are at least n bytes available starting at value_start.
    bool has_bytes(std::size_t n) const
    {
        return value_start + n <= data_.size();
    }

    uint8_t     tag         = 0;
    uint16_t    length      = 0;
    std::size_t value_start = 0;

private:
    const std::vector<uint8_t>& data_;
    std::size_t                 pos_;
    std::size_t                 end_;
};

} // anonymous namespace

// ---------------------------------------------------------------------------
// FCI parsing
// ---------------------------------------------------------------------------

FileProperties SimFilesystem::parseFci(const std::vector<uint8_t>& fci_data)
{
    FileProperties properties{};
    properties.file_type        = SimFileType::UNKNOWN;
    properties.file_size        = 0;
    properties.record_length    = 0;
    properties.number_of_records = 0;

    if (fci_data.size() < 2)
    {
        return properties;
    }

    // -----------------------------------------------------------------------
    // Determine format: UICC FCP (tag 0x62) vs legacy GSM SIM
    // ETSI TS 102 221 clause 11.1.1.3 - FCP template tag = 0x62
    // ETSI TS 151 011 clause 9.2.1    - legacy format starts at offset 0
    // -----------------------------------------------------------------------
    constexpr uint8_t FCI_TAG_FCP_TEMPLATE    = 0x62;  ///< UICC FCP template (TS 102 221 §11.1.1.3)
    constexpr uint8_t FCI_TAG_FILE_SIZE       = 0x80;  ///< File size (data), big-endian 2 bytes
    constexpr uint8_t FCI_TAG_FILE_DESCRIPTOR = 0x82;  ///< File descriptor byte + optional record info
    constexpr uint8_t FCI_TAG_FILE_IDENTIFIER = 0x83;  ///< File identifier, big-endian 2 bytes

    if (fci_data[0] == FCI_TAG_FCP_TEMPLATE)
    {
        // -------- UICC / USIM FCP TLV format (TS 102 221) --------
        // TLV items are nested inside the FCP template.
        // Decode the outer FCP template length using BER-TLV rules
        // (TS 102 221 §5.2.2.2): short form (0x00..0x7F), 0x81 LL, or 0x82 HH LL.
        if (fci_data.size() < 2)
        {
            return properties;
        }
        std::size_t template_length = 0;
        std::size_t offset          = 0;
        const uint8_t outer_len_byte = fci_data[1];
        if (outer_len_byte <= 0x7F)
        {
            template_length = outer_len_byte;
            offset = 2;
        }
        else if (outer_len_byte == 0x81)
        {
            if (fci_data.size() < 3)
            {
                return properties;
            }
            template_length = fci_data[2];
            offset = 3;
        }
        else if (outer_len_byte == 0x82)
        {
            if (fci_data.size() < 4)
            {
                return properties;
            }
            template_length = static_cast<std::size_t>(
                (static_cast<uint16_t>(fci_data[2]) << 8) | fci_data[3]);
            offset = 4;
        }
        else
        {
            // Unsupported length form — bail out
            return properties;
        }
        const std::size_t end_offset = offset + template_length;

        TlvReader tlv(fci_data, offset, end_offset);
        while (tlv.next())
        {
            switch (tlv.tag)
            {
                case FCI_TAG_FILE_SIZE:  // File size (data)
                    if (tlv.length >= 2)
                    {
                        properties.file_size =
                            static_cast<uint16_t>(
                                (static_cast<uint16_t>(fci_data[tlv.value_start])     << 8) |
                                 static_cast<uint16_t>(fci_data[tlv.value_start + 1]));
                    }
                    break;

                case FCI_TAG_FILE_DESCRIPTOR:  // File descriptor
                    if (tlv.length >= 1)
                    {
                        const uint8_t descriptor_byte_raw = fci_data[tlv.value_start];
                        // TS 102 221 Table 11.5: bits 5-3 indicate DF/MF when
                        // any of them is set (bit pattern 0x38).  Check this
                        // BEFORE inspecting bits 2-0 (EF structure).
                        if (descriptor_byte_raw & 0x38)
                        {
                            properties.file_type = SimFileType::DEDICATED;
                        }
                        else
                        {
                            // Bits 2-0: EF structure per TS 102 221 Table 11.5 — 0x01=transparent, 0x02=linear fixed, 0x06=cyclic
                            const uint8_t ef_structure = descriptor_byte_raw & 0x07;
                            switch (ef_structure)
                            {
                                case 0x01:
                                    properties.file_type = SimFileType::TRANSPARENT;
                                    break;
                                case 0x02:
                                    properties.file_type = SimFileType::LINEAR_FIXED;
                                    break;
                                case 0x06:
                                    properties.file_type = SimFileType::CYCLIC;
                                    break;
                                default:
                                    // ef_structure values 0x00, 0x03-0x05, 0x07 are
                                    // reserved in TS 102 221 Table 11.5; treat as
                                    // DEDICATED (non-EF) so callers can detect
                                    // that this is not a readable EF.
                                    properties.file_type = SimFileType::DEDICATED;
                                    break;
                            }
                        }
                        // Bytes 3-4 of the value: record length (ETSI TS 102 221 clause 11.1.1.4)
                        // This is a 2-byte big-endian field; reading only byte 3 (the high
                        // byte) produces zero for any record length that fits in one byte
                        // (i.e. virtually all real cards), which in turn causes readPhonebook()
                        // to throw "file not found" even after a successful SELECT.
                        if (tlv.length >= 4)
                        {
                            properties.record_length = static_cast<uint16_t>(
                                (static_cast<uint16_t>(fci_data[tlv.value_start + 2]) << 8) |
                                 static_cast<uint16_t>(fci_data[tlv.value_start + 3]));
                        }
                        // Byte 5 of the value: number of records (1-byte per TS 102 221 §11.1.1.4.3).
                        // Many real USIM cards omit this byte (value_len == 2 or 4),
                        // so we only use it when present; the fallback derivation
                        // from file_size / record_length is applied after the TLV loop.
                        if (tlv.length >= 5)
                        {
                            properties.number_of_records = static_cast<uint16_t>(
                                fci_data[tlv.value_start + 4]);
                        }
                    }
                    break;

                case FCI_TAG_FILE_IDENTIFIER:  // File identifier
                    if (tlv.length >= 2)
                    {
                        properties.file_id =
                            static_cast<uint16_t>(
                                (static_cast<uint16_t>(fci_data[tlv.value_start])     << 8) |
                                 static_cast<uint16_t>(fci_data[tlv.value_start + 1]));
                    }
                    break;

                default:
                    break;
            }
        }

        // Fallback: if the card did not supply number_of_records in tag 0x82
        // (common on USIM cards that use a 2- or 4-byte file descriptor), derive
        // it from file_size and record_length, mirroring the legacy GSM parser.
        if (properties.number_of_records == 0 && properties.record_length > 0)
        {
            const uint16_t derived_count =
                properties.file_size / properties.record_length;
            if (derived_count > 255)
            {
                throw SimException(msg(MessageId::FCI_RECORDS_EXCEED_255));
            }
            properties.number_of_records = derived_count;
        }
    }
    else
    {
        // ---- Legacy GSM SIM / 2G path: fixed-format SELECT response ----
        //
        // ETSI TS 151 011 v4.15.0 §9.2.1 defines the SELECT response for
        // EF and DF files.  Byte numbers below are 1-indexed per the spec.
        //
        // Table 9 — Mandatory response data (bytes 1–13):
        //   Bytes 1-2  : RFU
        //   Bytes 3-4  : File size (big-endian)
        //   Bytes 5-6  : File identifier (big-endian)
        //   Byte  7    : Type of file (0x04 = DF, 0x02 = EF)
        //   Byte  8    : RFU (increase in command)
        //   Bytes 9-11 : GSM access conditions (3 bytes)
        //   Byte  12   : File status
        //   Byte  13   : Length of the following GSM-specific data
        //
        // For EF (type 0x02), additional data:
        //   Byte 14    : Structure of EF (0x00=transparent, 0x01=linear fixed,
        //                0x03=cyclic)
        //   Byte 15    : Length of one record
        //
        // Anchor-based offset detection
        // ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
        // The standard 0-indexed mapping is: spec byte N → data[N − 1].
        // However, some GSM SIM card implementations prepend a leading fill
        // byte (0x00 or 0xFF) before the Table 9 data.  When a fill byte is
        // present the mapping shifts to: spec byte N → data[N].
        //
        // Anchor-based detection is preferred over a hardcoded offset because
        // there is no test corpus of pure-2G SIM cards to validate a fixed
        // mapping.  By searching for a recognisable structural marker (File ID
        // ≠ 0x0000 + type ∈ {0x02, 0x04}, with additional EF structure-byte
        // validation for type 0x02), we remain correct under both the standard
        // layout and the fill-byte variant without requiring card-specific
        // knowledge or a brittle heuristic.
        //
        // Because no pure-2G SIM cards are available for regression testing,
        // we use a robust anchor-based strategy instead of a hardcoded offset:
        //
        //   1. Look for the EF/DF signature at two candidate positions:
        //        File ID ≠ 0x0000 (spec bytes 5-6) + Type ∈ {0x02, 0x04}
        //        (spec byte 7).  For EF (type 0x02) we additionally require
        //        that the structure byte at spec byte 14 is a known value
        //        (0x00, 0x01, or 0x03) to prevent false anchoring when a
        //        file ID low byte coincidentally equals 0x02.
        //      · base = 0 → data[4..6] (no fill)
        //      · base = 1 → data[5..7] (fill byte at data[0])
        //
        //   2. Once anchored, compute all field offsets as:
        //        data[base + spec_byte − 1]
        //
        //   3. If neither anchor matches, leave properties at their default
        //        UNKNOWN values — the caller receives a safe "unrecognized
        //        response" result rather than silently corrupt data.

        // — Step 1: Determine base offset via EF/DF anchor ———————————————

        // anchorMatchesAt() — Returns true when a valid EF or DF signature
        // appears at the expected position for a given base offset.
        //
        // For EF (type byte 0x02), the additional structure-byte validation
        // at spec byte 14 guards against false positives where a file ID
        // low byte happens to equal 0x02.  See the false-positive analysis
        // in the project notes for details.
        auto anchorMatchesAt = [&fci_data](std::size_t base) -> bool
        {
            // Spec byte N (1-indexed) → fci_data[base + N − 1].
            const std::size_t byte5 = base + 4;  // spec byte 5: File ID high
            const std::size_t byte6 = base + 5;  // spec byte 6: File ID low
            const std::size_t byte7 = base + 6;  // spec byte 7: Type of file

            if (byte7 >= fci_data.size())
            {
                return false;
            }

            // File ID must not be 0x0000 (reserved / unassigned).
            const uint16_t file_id_candidate =
                static_cast<uint16_t>(
                    (static_cast<uint16_t>(fci_data[byte5]) << 8) |
                     static_cast<uint16_t>(fci_data[byte6]));
            if (file_id_candidate == 0x0000)
            {
                return false;
            }

            const uint8_t type_byte = fci_data[byte7];

            if (type_byte == 0x04)
            {
                // DF — no further validation needed.
                return true;
            }

            if (type_byte == 0x02)
            {
                // EF — additionally validate structure byte at spec byte 14.
                const std::size_t byte14 = base + 13;
                if (byte14 >= fci_data.size())
                {
                    return false;
                }
                const uint8_t structure = fci_data[byte14];
                return structure == 0x00   // transparent
                    || structure == 0x01   // linear fixed
                    || structure == 0x03;  // cyclic
            }

            return false;  // type byte not 0x02 or 0x04
        };

        constexpr std::size_t BASE_NO_FILL = 0;  ///< Standard layout (no leading fill byte)
        constexpr std::size_t BASE_FILL    = 1;  ///< Fill byte at data[0], payload starts at data[1]

        std::size_t base = 0;
        bool anchored    = false;

        if (anchorMatchesAt(BASE_NO_FILL))
        {
            base     = BASE_NO_FILL;
            anchored = true;
        }
        else if (anchorMatchesAt(BASE_FILL))
        {
            base     = BASE_FILL;
            anchored = true;
        }

        // — Step 2: Parse fields if anchored ——————————————————————————————

        if (anchored)
        {
            // File size: spec bytes 3-4 → fci_data[base+2], fci_data[base+3]
            properties.file_size =
                static_cast<uint16_t>(
                    (static_cast<uint16_t>(fci_data[base + 2]) << 8) |
                     static_cast<uint16_t>(fci_data[base + 3]));

            // File ID: spec bytes 5-6 → fci_data[base+4], fci_data[base+5]
            properties.file_id =
                static_cast<uint16_t>(
                    (static_cast<uint16_t>(fci_data[base + 4]) << 8) |
                     static_cast<uint16_t>(fci_data[base + 5]));

            // Type of file: spec byte 7 → fci_data[base+6]
            const uint8_t file_type_byte = fci_data[base + 6];

            if (file_type_byte == 0x04)
            {
                properties.file_type = SimFileType::DEDICATED;
            }
            else if (file_type_byte == 0x02)
            {
                // Structure of EF: spec byte 14 → fci_data[base+13]
                const uint8_t structure_byte = fci_data[base + 13];
                switch (structure_byte)
                {
                    case 0x00:
                        properties.file_type = SimFileType::TRANSPARENT;
                        break;
                    case 0x01:
                        properties.file_type = SimFileType::LINEAR_FIXED;
                        break;
                    case 0x03:
                        properties.file_type = SimFileType::CYCLIC;
                        break;
                    default:
                        properties.file_type = SimFileType::UNKNOWN;
                        break;
                }

                // Record length: spec byte 15 → fci_data[base+14]
                const std::size_t byte15 = base + 14;
                if (byte15 < fci_data.size())
                {
                    properties.record_length = fci_data[byte15];
                }

                // Derive number of records from file size and record length
                if (properties.record_length > 0)
                {
                    const uint16_t derived_count =
                        properties.file_size / properties.record_length;
                    if (derived_count > 255)
                    {
                        throw SimException(msg(MessageId::FCI_RECORDS_EXCEED_255));
                    }
                    properties.number_of_records = derived_count;
                }
            }
        }
        // If !anchored, properties retain their defaults (UNKNOWN type,
        // zero sizes) — the caller can detect this and handle accordingly.
    }

    return properties;
}

// ---------------------------------------------------------------------------
// Record read / write
// ---------------------------------------------------------------------------

std::vector<uint8_t> SimFilesystem::readRecord(uint16_t record_number,
                                                 uint16_t record_length,
                                                 uint16_t record_count)
{
    // ETSI TS 102 221 clause 11.1.5 - READ RECORD
    // CLA=00, INS=B2, P1=record number, P2=04 (absolute/current), Le=record length
    if (record_number > 255)
        throw SimException("Record number exceeds APDU P1 field capacity (max 255)");
    if (record_length > 255)
        throw SimException("Record length exceeds APDU Le field capacity (max 255)");
    // GSM SIM cards (TS 151 011) require CLA=0xA0; UICC/USIM cards use CLA=0x00.
    const uint8_t cla = (card_type_ == CardType::SIM) ? CLA_GSM : CLA_STANDARD;
    ApduCommand read_command;
    read_command.cla    = cla;
    read_command.ins    = INS_READ_RECORD;
    read_command.p1     = static_cast<uint8_t>(record_number);  // bounds-checked above
    read_command.p2     = 0x04;   // Absolute mode - P1 contains record number
    read_command.le     = static_cast<uint8_t>(record_length);  // bounds-checked above
    read_command.has_le = true;

    if (debug_)
    {
        std::cerr << msgf(MessageId::READING_RECORD,
                          static_cast<int>(record_number),
                          static_cast<int>(record_count)) << "\n";
    }

    ApduResponse response = transmitApdu(read_command);

    if (!response.isSuccess())
    {
        const std::string sw_description =
            describeStatusWord(response.sw1, response.sw2);
        // Explicit throws for actionable status words (§3.9)
        const uint16_t sw = response.statusWord();
        if (sw == 0x6283)
            throw SimException(msg(MessageId::SW_FILE_DEACTIVATED), sw);
        if (sw == 0x6981)
            throw SimException(msg(MessageId::SW_CMD_INCOMPATIBLE_STRUCTURE), sw);
        if (sw == 0x6B00)
            throw SimException(msg(MessageId::SW_WRONG_P1P2), sw);
        if (sw == 0x6D00)
            throw SimException(msg(MessageId::SW_INS_NOT_SUPPORTED), sw);
        if (sw == 0x6E00)
            throw SimException(msg(MessageId::SW_CLASS_NOT_SUPPORTED), sw);
        throw SimException(
            msgf(MessageId::APDU_ERROR,
                 static_cast<unsigned int>(response.sw1),
                 static_cast<unsigned int>(response.sw2),
                 sw_description.c_str()),
            response.statusWord());
    }

    return response.data;
}

void SimFilesystem::updateRecord(uint16_t record_number,
                                  const std::vector<uint8_t>& record_data,
                                  uint16_t record_count)
{
    // ETSI TS 102 221 clause 11.1.6 - UPDATE RECORD
    // CLA=00, INS=DC, P1=record number, P2=04 (absolute mode)
    if (record_number > 255)
        throw SimException("Record number exceeds APDU P1 field capacity (max 255)");
    // GSM SIM cards (TS 151 011) require CLA=0xA0; UICC/USIM cards use CLA=0x00.
    const uint8_t cla = (card_type_ == CardType::SIM) ? CLA_GSM : CLA_STANDARD;
    ApduCommand update_command;
    update_command.cla    = cla;
    update_command.ins    = INS_UPDATE_RECORD;
    update_command.p1     = static_cast<uint8_t>(record_number);  // bounds-checked above
    update_command.p2     = 0x04;   // Absolute mode
    update_command.data   = record_data;
    update_command.le     = 0;
    update_command.has_le = false;

    if (debug_)
    {
        std::cerr << msgf(MessageId::WRITING_RECORD,
                          static_cast<int>(record_number),
                          static_cast<int>(record_count)) << "\n";
    }

    ApduResponse response = transmitApdu(update_command);

    if (!response.isSuccess())
    {
        const std::string sw_description =
            describeStatusWord(response.sw1, response.sw2);
        // Explicit throws for actionable status words (§3.9)
        const uint16_t sw = response.statusWord();
        if (sw == 0x6283)
            throw SimException(msg(MessageId::SW_FILE_DEACTIVATED), sw);
        if (sw == 0x6981)
            throw SimException(msg(MessageId::SW_CMD_INCOMPATIBLE_STRUCTURE), sw);
        if (sw == 0x6B00)
            throw SimException(msg(MessageId::SW_WRONG_P1P2), sw);
        if (sw == 0x6D00)
            throw SimException(msg(MessageId::SW_INS_NOT_SUPPORTED), sw);
        if (sw == 0x6E00)
            throw SimException(msg(MessageId::SW_CLASS_NOT_SUPPORTED), sw);
        throw SimException(
            msgf(MessageId::APDU_ERROR,
                 static_cast<unsigned int>(response.sw1),
                 static_cast<unsigned int>(response.sw2),
                 sw_description.c_str()),
            sw);
    }
}

// ---------------------------------------------------------------------------
// PIN status detection via SELECT MF (no retry consumed)
// ---------------------------------------------------------------------------

bool SimFilesystem::isPinRequired(uint8_t chv_id)
{
    // SELECT MF (FID 0x3F00) with FCI return.  This is a read-only, side-
    // effect-free operation: no VERIFY CHV is issued, so no retry counter is
    // decremented.  Both UICC (TS 102 221 §11.1.1) and GSM SIM (TS 151 011
    // §9.2.1) support SELECT MF and return useful PIN status data.
    //
    // selectByFileId() uses CLA_STANDARD (0x00) with P2 derived from
    // card_type_ (0x04 for UICC, 0x00 for GSM SIM) — the correct encoding for
    // both card families.  Throws SimException on transmission failure.
    const ApduResponse response = selectByFileId(SimFileId::MF, /*return_fci=*/true);
    const std::vector<uint8_t>& data = response.data;

    // -----------------------------------------------------------------------
    // Branch on FCP format: UICC (outer tag 0x62) vs GSM SIM (fixed-format)
    // -----------------------------------------------------------------------
    constexpr uint8_t TAG_FCP_TEMPLATE           = 0x62; ///< UICC FCP outer tag (TS 102 221 §11.1.1.3)
    constexpr uint8_t TAG_PIN_STATUS_TEMPLATE    = 0xC6; ///< PinStatusTemplate_DO (TS 102 221 §11.1.1.4)
    constexpr uint8_t TAG_PS_DO                  = 0x90; ///< PS_DO — PIN enabled/disabled bitmask
    constexpr uint8_t TAG_KEY_REFERENCE          = 0x83; ///< KeyReference — which PIN this entry describes

    if (data.size() >= 2 && data[0] == TAG_FCP_TEMPLATE)
    {
        // ---- UICC / USIM path: parse FCP TLV for PinStatusTemplate_DO ----
        //
        // FCP structure (TS 102 221 §11.1.1.4):
        //   62 <len> [nested TLVs]
        //     C6 <len>           ← PinStatusTemplate_DO
        //       90 <len> <bits>  ← PS_DO: each bit = one PIN, 1=enabled 0=disabled
        //       95 <len> <qual>  ← UsageQualifier_DO (may or may not be present)
        //       83 <len> <id>    ← KeyReference: 0x01=PIN1, 0x02=PIN2, etc.
        //
        // There may be multiple C6 entries (one per PIN).  We iterate all
        // of them looking for the one whose tag-0x83 value matches chv_id.
        // If tag 0xC6 is absent or the parse fails, return true (safe default).

        // Decode BER-TLV length of the FCP template (tag 0x62).
        // TS 102 221 §5.2.2.2: definite-length may be short form (0x00-0x7F),
        // two-byte (0x81 LL), or three-byte (0x82 HH LL).
        std::size_t template_length = 0;
        std::size_t fcp_start       = 0;
        const uint8_t outer_len = data[1];
        if (outer_len <= 0x7F) {
            template_length = outer_len;
            fcp_start = 2;
        } else if (outer_len == 0x81 && data.size() >= 3) {
            template_length = data[2];
            fcp_start = 3;
        } else if (outer_len == 0x82 && data.size() >= 4) {
            template_length = (static_cast<uint16_t>(data[2]) << 8) | data[3];
            fcp_start = 4;
        } else {
            return true; // unrecognised length form — safe default
        }
        const std::size_t fcp_end = fcp_start + template_length;

        // Iterate top-level TLVs inside the FCP template.
        TlvReader outer_tlv(data, fcp_start, std::min(fcp_end, data.size()));
        while (outer_tlv.next())
        {
            if (outer_tlv.tag != TAG_PIN_STATUS_TEMPLATE)
            {
                continue; // skip non-C6 tags
            }

            // Found a PinStatusTemplate_DO (tag 0xC6).
            // Iterate its sub-TLVs to find PS_DO (0x90) and KeyReference (0x83).
            const std::size_t c6_end = outer_tlv.value_start + outer_tlv.length;
            TlvReader inner_tlv(data, outer_tlv.value_start,
                                std::min(c6_end, data.size()));

            uint8_t ps_do_byte       = 0x00; // default: treat as disabled (safer interpretation below)
            uint8_t key_reference    = 0xFF; // sentinel: unknown
            bool    ps_do_found      = false;
            bool    key_ref_found    = false;

            while (inner_tlv.next())
            {
                switch (inner_tlv.tag)
                {
                    case TAG_PS_DO:
                        if (inner_tlv.length >= 1)
                        {
                            ps_do_byte  = data[inner_tlv.value_start];
                            ps_do_found = true;
                        }
                        break;

                    case TAG_KEY_REFERENCE:
                        if (inner_tlv.length >= 1 && !key_ref_found) // only take the FIRST 0x83
                        {
                            key_reference  = data[inner_tlv.value_start];
                            key_ref_found  = true;
                        }
                        break;

                    default:
                        break; // ignore 0x95 (UsageQualifier) and others
                }
            }

            // Only act on this C6 entry if it describes the requested CHV.
            if (!key_ref_found || key_reference != chv_id)
            {
                continue; // this C6 is for a different PIN; check the next one
            }

            if (!ps_do_found)
            {
                // C6 present but no PS_DO — fall through to safe default.
                break;
            }

            // PS_DO bit layout (ISO 7816-4 §8.5.10 / TS 102 221 §9.5.1):
            // Bit position within ps_do_byte corresponds to the PIN slot.
            // For PIN1 (key reference 0x01): bit 7 (MSB) of byte 0.
            // The mapping: key_reference 0x01 → bit index 7 (MSB first),
            //              key_reference 0x02 → bit index 6, etc.
            // Per the spec, bit = 1 → PIN enabled; bit = 0 → PIN disabled.
            //
            // We use (chv_id - 1) to derive the bit position from the MSB:
            //   chv_id=0x01 → shift=7 → test bit 7
            //   chv_id=0x02 → shift=6 → test bit 6
            // This holds for the first 8 PINs encoded in a single PS_DO byte.
            const int bit_shift = 7 - static_cast<int>(chv_id - 1);
            if (bit_shift < 0 || bit_shift > 7)
            {
                // chv_id out of expected range; fall through to safe default.
                break;
            }
            const bool pin_enabled = ((ps_do_byte >> bit_shift) & 0x01) != 0;
            return pin_enabled;
        }

        // Tag 0xC6 absent or failed to parse a matching entry → safe default.
        return true;
    }
    else
    {
        // ---- GSM SIM / 2G path: fixed-format SELECT MF response ----
        //
        // ETSI TS 151 011 v4.15.0 §9.2.1 defines the SELECT response for
        // MF/DF as two consecutive tables (byte numbers are 1-indexed):
        //
        // Table 9 — Mandatory response data (bytes 1–13):
        //   Bytes 1-2  : RFU
        //   Bytes 3-4  : Total memory not allocated to DFs / EFs
        //   Bytes 5-6  : File ID (0x3F 0x00 for MF)
        //   Byte  7    : Type of file (0x01 = MF)
        //   Bytes 8-12 : RFU
        //   Byte  13   : Length of the following GSM-specific data
        //
        // Table 10 — GSM-specific data (bytes 14–22):
        //   Byte 14 : File characteristics
        //   Byte 15 : Number of DFs (direct children)
        //   Byte 16 : Number of EFs (direct children)
        //   Byte 17 : Number of CHVs, UNBLOCK CHVs, and admin codes
        //   Byte 18 : RFU
        //   Byte 19 : CHV1 status
        //   Byte 20 : UNBLOCK CHV1 status
        //   Byte 21 : CHV2 status
        //   Byte 22 : UNBLOCK CHV2 status
        //
        // CHV status byte encoding (TS 151 011 §9.3):
        //   b8 (0x80) = 1 → CHV initialised and enabled (verification required)
        //   b8 (0x80) = 0 → CHV disabled (or not initialised)
        //   b4-b1          → Number of remaining false presentations (0–10)
        //
        // Anchor-based offset detection
        // ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
        // The standard 0-indexed mapping is: spec byte N → data[N − 1].
        // However, some GSM SIM card implementations prepend a leading fill
        // byte (0x00 or 0xFF) before the Table 9 data — the same behaviour
        // documented in the parseFci() GSM path ("Byte 0: fill").  When a
        // fill byte is present the mapping shifts to: spec byte N → data[N].
        //
        // Because no pure-2G SIM cards are available for regression testing,
        // we use a robust anchor-based strategy instead of a hardcoded offset:
        //
        //   1. Look for the MF signature at the two candidate positions:
        //        File ID 0x3F00 (spec bytes 5-6) + Type 0x01 (spec byte 7)
        //      · base = 0 → data[4]=0x3F, data[5]=0x00, data[6]=0x01  (no fill)
        //      · base = 1 → data[5]=0x3F, data[6]=0x00, data[7]=0x01  (fill byte)
        //
        //   2. Once anchored, compute the CHV offset as:
        //        data[base + spec_byte − 1]
        //      · CHV1: spec byte 19 → data[base + 18]
        //      · CHV2: spec byte 21 → data[base + 20]
        //
        //   3. If neither anchor matches, fall through to safe default
        //      (assume PIN required), which is the correct conservative
        //      behaviour — the worst case is an unnecessary VERIFY CHV
        //      prompt, never a skipped verification.

        // — Step 1: Determine base offset via MF anchor ——————————————————

        // anchorMatchesAt() — Returns true when the MF signature
        // (File ID = 0x3F00, Type of file = 0x01) appears at the expected
        // position for a given base offset.
        //   base = 0: spec byte 5 at data[4]  (standard, no leading fill byte)
        //   base = 1: spec byte 5 at data[5]  (leading fill byte prepended)
        auto anchorMatchesAt = [&data](std::size_t base) -> bool
        {
            // Spec byte N (1-indexed) → data[base + N − 1].
            const std::size_t byte5 = base + 4;  // spec byte 5: File ID high
            const std::size_t byte6 = base + 5;  // spec byte 6: File ID low
            const std::size_t byte7 = base + 6;  // spec byte 7: Type of file
            return byte7 < data.size()
                && data[byte5] == 0x3F        // MF File ID high byte
                && data[byte6] == 0x00        // MF File ID low byte
                && data[byte7] == 0x01;       // Type of file: MF
        };

        constexpr std::size_t BASE_NO_FILL = 0;  ///< Standard layout (no leading fill byte)
        constexpr std::size_t BASE_FILL    = 1;  ///< Fill byte at data[0], payload starts at data[1]

        std::size_t base = 0;
        bool anchored    = false;

        if (anchorMatchesAt(BASE_NO_FILL))
        {
            base     = BASE_NO_FILL;
            anchored = true;
        }
        else if (anchorMatchesAt(BASE_FILL))
        {
            base     = BASE_FILL;
            anchored = true;
        }

        if (!anchored)
        {
            // Cannot locate MF signature in response → safe default.
            // This covers truncated responses and unexpected card formats.
            return true;
        }

        // — Step 2: Map chv_id to spec byte number (Table 10) ————————————

        std::size_t spec_byte = 0;
        if (chv_id == 0x01)
        {
            spec_byte = 19;   // CHV1 status (TS 151 011 §9.2.1 Table 10)
        }
        else if (chv_id == 0x02)
        {
            spec_byte = 21;   // CHV2 status (TS 151 011 §9.2.1 Table 10)
        }
        else
        {
            // Unknown CHV id on a GSM SIM → safe default.
            return true;
        }

        // — Step 3: Read the CHV status byte ——————————————————————————————

        // Spec byte N (1-indexed) → data[base + N − 1].
        const std::size_t status_byte_offset = base + spec_byte - 1;
        if (data.size() <= status_byte_offset)
        {
            // Response too short to contain the CHV status byte → safe default.
            return true;
        }

        const uint8_t chv_status_byte = data[status_byte_offset];
        // b8 (0x80): 1 = enabled, 0 = disabled (TS 151 011 §9.3).
        return (chv_status_byte & 0x80) != 0;
    }
}

// ---------------------------------------------------------------------------
// PIN retry query
// ---------------------------------------------------------------------------

int SimFilesystem::queryPinRetries(uint8_t chv_id)
{
    // Send VERIFY CHV with no data (Lc absent).  Per ETSI TS 102 221 §11.1.9,
    // this returns SW 63Cx (with the counter value in the lower nibble of SW2)
    // without decrementing the counter, or SW 9000 when the PIN is not required
    // or has already been verified this session.
    // Note: zero-data VERIFY is a UICC-only feature per TS 102 221 §11.1.9.1.2;
    // GSM SIM cards (TS 151 011) do not support it, but the fallback logic below
    // handles unexpected status words gracefully for both card types.
    // GSM SIM cards require CLA=0xA0; UICC/USIM cards use CLA=0x00.
    const uint8_t cla = (card_type_ == CardType::SIM) ? CLA_GSM : CLA_STANDARD;
    ApduCommand query_command;
    query_command.cla    = cla;
    query_command.ins    = INS_VERIFY_CHV;
    query_command.p1     = 0x00;
    query_command.p2     = chv_id;
    query_command.data   = {};     // no data - query only
    query_command.le     = 0;
    query_command.has_le = false;

    const ApduResponse response = transmitApdu(query_command);

    // 9000 - PIN already verified this session (card accepted zero-data VERIFY)
    if (response.isSuccess())
    {
        return -1;
    }

    const uint16_t sw = response.statusWord();

    // 6983 - PIN blocked
    if (sw == 0x6983)
    {
        throw SimException(msg(MessageId::PIN_BLOCKED), sw);
    }

    // 63Cx - counter value in lower nibble of SW2 (normal "PIN required" reply)
    if (response.sw1 == 0x63 && (response.sw2 & 0xF0) == 0xC0)
    {
        return static_cast<int>(response.sw2 & 0x0F);
    }

    // Any other SW (including 6984) — unexpected from a card on which
    // isPinRequired() already confirmed the PIN is enabled.
    //
    // §3.8.1 GSM SIM fallback: on a GSM SIM card, some implementations return
    // an unexpected SW to the zero-data VERIFY CHV query.  Fall back to
    // SELECT MF and parse the CHV retry count from the fixed-format response
    // (TS 151 011 §9.2.1 Table 10, spec byte 19 bits 3-0 = CHV1 retries).
    if (card_type_ == CardType::SIM)
    {
        if (debug_)
        {
            std::cerr << msg(MessageId::PIN_RETRY_COUNT_FROM_MF) << "\n";
        }

        // SELECT MF and read the CHV1 status byte (spec byte 19, 1-indexed)
        // using the same anchor-based detection logic as isPinRequired().
        try
        {
            const ApduResponse mf_response =
                selectByFileId(SimFileId::MF, /*return_fci=*/true);
            const std::vector<uint8_t>& data = mf_response.data;

            // Anchor-based MF detection: look for FID 0x3F00 + type 0x01.
            auto anchorMatchesAt = [&data](std::size_t base) -> bool {
                const std::size_t b5 = base + 4;
                const std::size_t b6 = base + 5;
                const std::size_t b7 = base + 6;
                return b7 < data.size()
                    && data[b5] == 0x3F
                    && data[b6] == 0x00
                    && data[b7] == 0x01;
            };

            std::size_t base = 0;
            bool anchored    = false;
            if (anchorMatchesAt(0)) { base = 0; anchored = true; }
            else if (anchorMatchesAt(1)) { base = 1; anchored = true; }

            if (anchored)
            {
                // CHV1 status: spec byte 19 → data[base + 18]
                const std::size_t chv1_offset = base + 18;
                if (chv1_offset < data.size())
                {
                    // Bits 3-0: number of remaining false presentations (TS 151 011 §9.3)
                    return static_cast<int>(data[chv1_offset] & 0x0F);
                }
            }
        }
        catch (const SimException&)
        {
            // SELECT MF failed — fall through to unknown-count result.
        }
    }

    return -2;
}

// ---------------------------------------------------------------------------
// PIN validation
// ---------------------------------------------------------------------------

bool SimFilesystem::validatePin(const std::string& pin) const
{
    if (pin.size() < 4 || pin.size() > 8)
    {
        return false;
    }
    for (const char ch : pin)
    {
        if (ch < '0' || ch > '9')
        {
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// PIN verification
// ---------------------------------------------------------------------------

void SimFilesystem::verifyPin(uint8_t chv_id, const std::string& pin)
{
    // ETSI TS 102 221 clause 11.1.9 / ETSI TS 151 011 clause 9.2.12
    // VERIFY CHV: CLA=00, INS=20, P1=00, P2=<chv_id>, Lc=08, Data=<padded PIN>
    //
    // The PIN is ASCII digits padded with 0xFF to exactly 8 bytes.
    if (!validatePin(pin))
    {
        throw SimException(msg(MessageId::INVALID_PIN_FORMAT));
    }

    constexpr std::size_t pin_data_length = 8;

    std::vector<uint8_t> pin_data(pin_data_length, 0xFF);
    const std::size_t copy_length = std::min(pin.size(), pin_data_length);
    for (std::size_t index = 0; index < copy_length; ++index)
    {
        pin_data[index] = static_cast<uint8_t>(pin[index]);
    }

    // GSM SIM cards (TS 151 011) require CLA=0xA0; UICC/USIM cards use CLA=0x00.
    const uint8_t cla = (card_type_ == CardType::SIM) ? CLA_GSM : CLA_STANDARD;
    ApduCommand verify_command;
    verify_command.cla    = cla;
    verify_command.ins    = INS_VERIFY_CHV;
    verify_command.p1     = 0x00;
    verify_command.p2     = chv_id;
    verify_command.data   = pin_data;
    verify_command.le     = 0;
    verify_command.has_le = false;

    const ApduResponse response = transmitApdu(verify_command);

    // Scrub the PIN data from memory before processing the response.
    secureErase(pin_data);

    if (response.isSuccess())
    {
        return;
    }

    const uint16_t sw = response.statusWord();

    // SW 63Cx - wrong PIN; lower nibble of SW2 gives retries remaining
    if (response.sw1 == 0x63 && (response.sw2 & 0xF0) == 0xC0)
    {
        const int retries = static_cast<int>(response.sw2 & 0x0F);
        throw SimException(
            msgf(MessageId::WRONG_PIN, retries),
            sw);
    }

    // SW 6983 - PIN blocked
    if (sw == 0x6983)
    {
        throw SimException(msg(MessageId::PIN_BLOCKED), sw);
    }

    // SW 6984 - referenced data invalidated: PIN is disabled on this card.
    // verifyPin() must not be called when the PIN is disabled (isPinRequired()
    // should have been checked first), but handle it gracefully anyway.
    if (sw == 0x6984)
    {
        throw SimException(msg(MessageId::PIN_IS_DISABLED), sw);
    }

    // Any other non-success SW
    throw SimException(
        msgf(MessageId::APDU_ERROR,
             static_cast<unsigned int>(response.sw1),
             static_cast<unsigned int>(response.sw2),
             describeStatusWord(response.sw1, response.sw2).c_str()),
        sw);
}

// ---------------------------------------------------------------------------
// PIN enable / disable
// ---------------------------------------------------------------------------

// Shared CHV enable/disable helper — see declaration in sim_filesystem.hpp for docs.
void SimFilesystem::pinOperation(uint8_t            ins,
                                 uint8_t            chv_id,
                                 const std::string& pin,
                                 bool               check_6985)
{
    if (!validatePin(pin))
    {
        throw SimException(msg(MessageId::INVALID_PIN_FORMAT));
    }

    constexpr std::size_t pin_data_length = 8;

    std::vector<uint8_t> pin_data(pin_data_length, 0xFF);
    const std::size_t copy_length = std::min(pin.size(), pin_data_length);
    for (std::size_t index = 0; index < copy_length; ++index)
    {
        pin_data[index] = static_cast<uint8_t>(pin[index]);
    }

    // GSM SIM cards (TS 151 011) require CLA=0xA0; UICC/USIM cards use CLA=0x00.
    const uint8_t cla = (card_type_ == CardType::SIM) ? CLA_GSM : CLA_STANDARD;
    ApduCommand command;
    command.cla    = cla;
    command.ins    = ins;
    command.p1     = 0x00;
    command.p2     = chv_id;
    command.data   = pin_data;
    command.le     = 0;
    command.has_le = false;

    const ApduResponse response = transmitApdu(command);
    secureErase(pin_data);

    if (response.isSuccess()) { return; }

    const uint16_t sw = response.statusWord();

    if (response.sw1 == 0x63 && (response.sw2 & 0xF0) == 0xC0)
    {
        const int retries = static_cast<int>(response.sw2 & 0x0F);
        throw SimException(msgf(MessageId::WRONG_PIN, retries), sw);
    }
    if (sw == 0x6983)
    {
        throw SimException(msg(MessageId::PIN_BLOCKED), sw);
    }
    if (check_6985 && sw == 0x6985)
    {
        throw SimException(msg(MessageId::PIN_DISABLE_NOT_ALLOWED), sw);
    }
    throw SimException(
        msgf(MessageId::APDU_ERROR,
             static_cast<unsigned int>(response.sw1),
             static_cast<unsigned int>(response.sw2),
             describeStatusWord(response.sw1, response.sw2).c_str()),
        sw);
}

void SimFilesystem::enablePin(uint8_t chv_id, const std::string& pin)
{
    // ETSI TS 102 221 clause 11.1.12 / ETSI TS 151 011 clause 9.2.10
    // ENABLE CHV: CLA=00, INS=28, P1=00, P2=<chv_id>, Lc=08, Data=<padded PIN>
    pinOperation(INS_ENABLE_CHV, chv_id, pin, /*check_6985=*/false);
}

void SimFilesystem::disablePin(uint8_t chv_id, const std::string& pin)
{
    // ETSI TS 102 221 clause 11.1.11 / ETSI TS 151 011 clause 9.2.9
    // DISABLE CHV: CLA=00, INS=26, P1=00, P2=<chv_id>, Lc=08, Data=<padded PIN>
    pinOperation(INS_DISABLE_CHV, chv_id, pin, /*check_6985=*/true);
}

// ---------------------------------------------------------------------------
// Status word descriptions
// ETSI TS 102 221 Table 10-1
// ---------------------------------------------------------------------------

std::string SimFilesystem::describeStatusWord(uint8_t sw1, uint8_t sw2)
{
    const uint16_t combined = static_cast<uint16_t>(
        (static_cast<uint16_t>(sw1) << 8) | sw2);

    switch (combined)
    {
        // 90 xx - Normal processing
        case 0x9000: return "Normal ending of command";
        // 91 xx - Normal processing with proactive command pending
        // 92 xx - Memory management
        case 0x9240: return "Memory problem";
        case 0x9280: return "No information given (memory problem)";

        // 61 xx - Response bytes available
        // Handled dynamically below after the switch

        // 62 xx - Warning: state of non-volatile memory unchanged
        case 0x6200: return "No information given (NVM unchanged)";
        case 0x6281: return "Returned data may be corrupted";
        case 0x6282: return "End of file/record reached before Le bytes";
        case 0x6283: return "Selected file invalidated";
        case 0x6284: return "FCI not formatted per spec";
        case 0x6285: return "Selected file in termination state";

        // 63 xx - Warning: state of non-volatile memory changed
        case 0x6300: return "No information given (NVM changed)";
        case 0x6381: return "File filled up by the last write";

        // 64 xx - Execution error: state of NVM unchanged
        case 0x6400: return "No information given (NVM unchanged, execution error)";

        // 65 xx - Execution error: state of NVM changed
        case 0x6500: return "No information given (NVM changed, execution error)";
        case 0x6581: return "Memory failure";

        // 67 xx - Wrong length
        case 0x6700: return "Wrong length";

        // 68 xx - Functions in CLA not supported
        case 0x6800: return "No information given (CLA not supported)";
        case 0x6881: return "Logical channel not supported";
        case 0x6882: return "Secure messaging not supported";

        // 69 xx - Command not allowed
        case 0x6900: return "No information given (command not allowed)";
        case 0x6981: return "Command incompatible with file structure";
        case 0x6982: return "Security status not satisfied";
        case 0x6983: return "Authentication/PIN method blocked";
        case 0x6984: return "Referenced data invalidated";
        case 0x6985: return "Conditions of use not satisfied";
        case 0x6986: return "Command not allowed (no EF selected)";
        case 0x6989: return "Command not allowed - secure channel - security not satisfied";

        // 6A xx - Wrong parameters P1/P2
        case 0x6A00: return "No information given (wrong P1/P2)";
        case 0x6A80: return "Incorrect parameters in the data field";
        case 0x6A81: return "Function not supported";
        case 0x6A82: return "File not found";
        case 0x6A83: return "Record not found";
        case 0x6A84: return "Not enough memory space in file";
        case 0x6A85: return "Lc inconsistent with TLV structure";
        case 0x6A86: return "Incorrect P1/P2 parameters";
        case 0x6A87: return "Lc inconsistent with P1/P2";
        case 0x6A88: return "Referenced data not found";
        case 0x6A89: return "File already exists";

        // 6B xx - Wrong parameter P1/P2
        case 0x6B00: return "Wrong parameter(s) P1/P2";

        // 6C xx - Wrong Le length
        // Handled dynamically below after the switch

        // 6D xx - Instruction code not supported
        case 0x6D00: return "Instruction code not supported or invalid";

        // 6E xx - Class not supported
        case 0x6E00: return "Class not supported";

        // 6F xx - Technical problem
        case 0x6F00: return "Technical problem - no precise diagnosis";

        default:
            break;
    }

    // Handle variable sw2 patterns
    if (sw1 == 0x61)
    {
        std::ostringstream ss;
        ss << static_cast<unsigned int>(sw2)
           << " response byte(s) available (use GET RESPONSE)";
        return ss.str();
    }
    if (sw1 == 0x6C)
    {
        std::ostringstream ss;
        ss << "Wrong length Le; correct value is "
           << static_cast<unsigned int>(sw2);
        return ss.str();
    }
    if (sw1 == 0x63 && (sw2 & 0xF0) == 0xC0)
    {
        std::ostringstream ss;
        ss << "Counter: " << static_cast<unsigned int>(sw2 & 0x0F)
           << " retries remaining";
        return ss.str();
    }
    if (sw1 == 0x91)
    {
        return "Normal ending with proactive SIM command pending";
    }
    if (sw1 == 0x92)
    {
        std::ostringstream ss;
        ss << "Memory management: after " << static_cast<unsigned int>(sw2)
           << " retries";
        return ss.str();
    }

    std::ostringstream fallback;
    fallback << "Unknown status word "
             << std::hex << std::uppercase << std::setfill('0')
             << std::setw(2) << static_cast<unsigned int>(sw1)
             << std::setw(2) << static_cast<unsigned int>(sw2);
    return fallback.str();
}

// ---------------------------------------------------------------------------
// Low-level APDU transmission
// ---------------------------------------------------------------------------

ApduResponse SimFilesystem::transmitApdu(const ApduCommand& command)
{
    const std::vector<uint8_t> apdu_bytes = buildApduBytes(command);
    ApduResponse response = transmitRaw(apdu_bytes);

    // T=0 GET RESPONSE chaining: if SW1=61 the card has more data to send
    if (response.sw1 == 0x61)
    {
        response = getResponse(response.sw2);
    }

    // Retry with corrected Le if SW1=6C
    if (response.sw1 == 0x6C)
    {
        ApduCommand corrected_command = command;
        corrected_command.le     = response.sw2;
        corrected_command.has_le = true;
        const std::vector<uint8_t> corrected_bytes =
            buildApduBytes(corrected_command);
        response = transmitRaw(corrected_bytes);
        if (response.sw1 == 0x61)
        {
            response = getResponse(response.sw2);
        }
    }

    return response;
}

ApduResponse SimFilesystem::transmitRaw(const std::vector<uint8_t>& apdu_bytes)
{
    if (debug_)
    {
        std::cerr << "APDU → " << formatHex(apdu_bytes) << "\n";
    }

    std::vector<uint8_t> response_buffer(256 + 2, 0x00);
    DWORD response_length = static_cast<DWORD>(response_buffer.size());

    // Choose protocol PCI based on what the injected ISCardApi reports.
    const SCARD_IO_REQUEST* const protocol_pci =
        (card_api_.activeProtocol() == SCARD_PROTOCOL_T0) ?
        SCARD_PCI_T0 : SCARD_PCI_T1;

    const LONG transmit_return = card_api_.transmit(
        0,              // card_handle owned by the ISCardApi implementation
        protocol_pci,
        apdu_bytes.data(),
        static_cast<DWORD>(apdu_bytes.size()),
        nullptr,
        response_buffer.data(),
        &response_length);

    if (transmit_return != SCARD_S_SUCCESS)
    {
        throw SimException(
            msgf(MessageId::PCSC_TRANSMIT_FAILED,
                 pcsc_stringify_error(transmit_return),
                 static_cast<unsigned int>(transmit_return)));
    }

    if (response_length < 2)
    {
        throw SimException(msg(MessageId::APDU_RESPONSE_TOO_SHORT));
    }

    ApduResponse parsed_response;
    parsed_response.sw1 = response_buffer[response_length - 2];
    parsed_response.sw2 = response_buffer[response_length - 1];
    if (response_length > 2)
    {
        parsed_response.data.assign(response_buffer.begin(),
                                    response_buffer.begin() +
                                    static_cast<std::ptrdiff_t>(response_length - 2));
    }

    if (debug_)
    {
        // Build a full response vector (data + SW1 + SW2) for the dump.
        std::vector<uint8_t> full_response(
            response_buffer.begin(),
            response_buffer.begin() + static_cast<std::ptrdiff_t>(response_length));
        std::cerr << "APDU ← " << formatHex(full_response)
                  << "  (SW " << std::hex << std::uppercase << std::setfill('0')
                  << std::setw(2) << static_cast<unsigned int>(parsed_response.sw1)
                  << std::setw(2) << static_cast<unsigned int>(parsed_response.sw2)
                  << std::dec << ")\n";
    }

    return parsed_response;
}

ApduResponse SimFilesystem::getResponse(uint8_t expected_length)
{
    // GET RESPONSE APDU (ISO 7816-4 clause 7.6.1)
    // On GSM SIM cards CLA must also be 0xA0 (TS 151 011 §9.2.7).
    const uint8_t cla = (card_type_ == CardType::SIM) ? CLA_GSM : CLA_STANDARD;
    const std::vector<uint8_t> get_response_apdu = {
        cla,                     // CLA
        INS_GET_RESPONSE,        // INS GET RESPONSE
        0x00,                    // P1
        0x00,                    // P2
        expected_length          // Le
    };
    return transmitRaw(get_response_apdu);
}

std::vector<uint8_t> SimFilesystem::buildApduBytes(const ApduCommand& command)
{
    std::vector<uint8_t> apdu_bytes;
    apdu_bytes.reserve(5 + command.data.size() + (command.has_le ? 1 : 0));

    apdu_bytes.push_back(command.cla);
    apdu_bytes.push_back(command.ins);
    apdu_bytes.push_back(command.p1);
    apdu_bytes.push_back(command.p2);

    if (!command.data.empty())
    {
        if (command.data.size() > 255)
        {
            throw SimException(
                msgf(MessageId::APDU_DATA_TOO_LONG,
                     static_cast<int>(command.data.size())));
        }
        apdu_bytes.push_back(static_cast<uint8_t>(command.data.size())); // Lc
        apdu_bytes.insert(apdu_bytes.end(),
                          command.data.begin(),
                          command.data.end());
    }

    if (command.has_le)
    {
        apdu_bytes.push_back(command.le);
    }

    return apdu_bytes;
}

} // namespace simcm
