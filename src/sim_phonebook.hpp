/**
 * @file sim_phonebook.hpp
 * @brief SIM phonebook: EF_ADN/EF_FDN/EF_SDN record encoding/decoding,
 *        USIM EF_PBR parsing, and EF_EXT1 name-extension chaining.
 *
 * Implements the full phonebook record lifecycle:
 *  - BCD phone number encoding and decoding (ETSI TS 151 011 clause 10.5.1).
 *  - GSM 7-bit default alphabet encoding/decoding (ETSI TS 123 038 clause 6.2).
 *  - UCS-2 name encoding/decoding (ETSI TS 102 221 clause 13.1).
 *  - EF_ADN record structure (ETSI TS 151 011 clause 10.6.1).
 *  - EF_FDN and EF_SDN record access.
 *  - EF_PBR (USIM Phone Book Reference) parsing (ETSI TS 131 102 clause 4.4.2).
 *  - EF_EXT1 name extension chaining for names longer than EF_ADN alpha field
 *    (ETSI TS 151 011 clause 10.6.3 / ETSI TS 131 102 clause 4.4.2.4).
 *  - Sanity validation of name length and number length against SIM limits.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "sim_filesystem.hpp"

namespace simcm {

// ---------------------------------------------------------------------------
// USIM Phone Book Reference information (parsed from EF_PBR)
// ---------------------------------------------------------------------------

/**
 * @brief File identifiers discovered by parsing EF_PBR.
 *
 * Only the EF_ADN and EF_EXT1 FIDs are used by this implementation.
 * A value of 0x0000 means the corresponding file was not listed in EF_PBR.
 */
struct PbrInfo
{
    uint16_t ef_adn_fid  { 0x0000 };  ///< EF_ADN file identifier from EF_PBR (0 = not found)
    uint16_t ef_ext1_fid { 0x0000 };  ///< EF_EXT1 file identifier from EF_PBR (0 = not found)
    bool     valid       { false };   ///< True when EF_PBR was successfully parsed
};

// ---------------------------------------------------------------------------
// Phonebook entry
// ---------------------------------------------------------------------------

/**
 * @brief Represents a single decoded phonebook entry.
 *
 * This is the common in-memory representation used for both reading from SIM
 * and writing to CSV, regardless of which underlying EF (ADN/FDN/SDN) the
 * entry came from.
 */
struct PhonebookEntry
{
    std::string surname;        ///< Contact surname (first space-separated token) as UTF-8 string.
    std::string given_names;    ///< Given names (all tokens after the surname) as UTF-8 string.
    std::string number;         ///< Phone number as printable string (digits + special).
    int         record_index  { 0 };  ///< 1-based record index on the SIM.
    bool        is_empty = true; ///< True when the record contains only 0xFF padding.
};

// ---------------------------------------------------------------------------
// EF type selector
// ---------------------------------------------------------------------------

/**
 * @brief Selects which Elementary File to operate on.
 */
enum class PhonebookEfType
{
    ADN,    ///< Abbreviated Dialling Numbers (general phonebook).
    FDN,    ///< Fixed Dialling Numbers.
    SDN     ///< Service Dialling Numbers.
};

// ---------------------------------------------------------------------------
// SimPhonebook
// ---------------------------------------------------------------------------

/**
 * @brief High-level phonebook manager for SIM/USIM cards.
 *
 * Uses SimFilesystem for all low-level card access.  Does not own
 * the SimFilesystem instance.
 */
class SimPhonebook
{
public:
    /**
     * @param filesystem   Reference to an initialised SimFilesystem.
     * @param is_usim      True when operating on a USIM card.
     */
    explicit SimPhonebook(SimFilesystem& filesystem, bool is_usim = false);

    // -----------------------------------------------------------------------
    // Reading
    // -----------------------------------------------------------------------

    /**
     * @brief Read all phonebook entries from the specified EF.
     *
     * On USIM cards, when @p use_ext1 is true, attempts to locate EF_PBR and
     * EF_EXT1 first.  Any ADN record whose last alpha-identifier byte is not
     * 0xFF is treated as a pointer into EF_EXT1, and the extension chain is
     * followed to reconstruct names longer than the ADN alpha field.
     *
     * @param ef_type   Which EF to read.
     * @param use_ext1  When true, follow EF_EXT1 extension chains for long names.
     * @return          Vector of decoded entries (empty records included with
     *                  is_empty = true).
     * @throws SimException  If the EF cannot be found or read.
     */
    [[nodiscard]] std::vector<PhonebookEntry> readPhonebook(
        PhonebookEfType ef_type = PhonebookEfType::ADN,
        bool            use_ext1 = false);

    // -----------------------------------------------------------------------
    // Writing
    // -----------------------------------------------------------------------

    /**
     * @brief Write phonebook entries to the specified EF, overwriting all records.
     *
     * When @p use_ext1 is true and the USIM EF_EXT1 file was found via EF_PBR,
     * names that are too long for the EF_ADN alpha field are split: the first
     * portion fills the alpha field (leaving the last byte as the EXT1 record
     * pointer), and the remainder is written as a chain of EF_EXT1 records.
     * Unused EF_EXT1 slots are cleared (set to all-0xFF).
     *
     * Records in the CSV that exceed the SIM capacity are silently truncated
     * (with a warning).  SIM records for which no CSV entry exists are erased
     * (filled with 0xFF).
     *
     * @param entries        Entries to write (UTF-8 names and numbers).
     * @param ef_type        Target EF.
     * @param dry_run        When true, log what would happen but do not write.
     * @param ascii_only     When true, names have already been transliterated.
     * @param use_ext1       When true, split long names into EF_EXT1 chains.
     */
    void writePhonebook(const std::vector<PhonebookEntry>& entries,
                        PhonebookEfType ef_type,
                        bool dry_run         = false,
                        bool ascii_only      = false,
                        bool use_ext1        = true);

    // -----------------------------------------------------------------------
    // BCD encoding / decoding (public for testing)
    // -----------------------------------------------------------------------

    /**
     * @brief Decode a BCD-encoded phone number from raw bytes.
     *
     * Follows ETSI TS 151 011 clause 10.5.1:
     *  - Each nibble encodes one digit.
     *  - 0xF padding is ignored.
     *  - First byte of BCD string in EF_ADN is the TON/NPI byte; the actual
     *    number bytes start at offset +1 in the dialling-number field.
     *
     * @param bcd_bytes        Raw bytes of the BCD number field.
     * @param number_length    Number of meaningful *semi-octets* (nibbles).
     * @param ton_npi_byte     Type-Of-Number / Numbering-Plan byte.
     * @return                 Phone number string (may start with '+').
     */
    [[nodiscard]] static std::string decodeBcdNumber(
        const std::vector<uint8_t>& bcd_bytes,
        uint8_t                     number_length,
        uint8_t                     ton_npi_byte);

    /**
     * @brief Encode a phone number string to BCD format.
     *
     * @param number_string    Phone number (digits, '+', '#', '*', 'p', 'w').
     * @param max_bcd_bytes    Maximum number of BCD bytes to produce.
     * @param[out] ton_npi     Receives the TON/NPI byte.
     * @return                 BCD-encoded bytes (padded with 0xF nibbles).
     */
    [[nodiscard]] static std::vector<uint8_t> encodeBcdNumber(
        const std::string& number_string,
        std::size_t        max_bcd_bytes,
        uint8_t&           ton_npi);

    // -----------------------------------------------------------------------
    // GSM 7-bit encoding / decoding (public for testing)
    // -----------------------------------------------------------------------

    /**
     * @brief Decode a GSM 7-bit packed string to UTF-8.
     *
     * @param gsm7_bytes   Raw bytes (packed 7-bit encoding).
     * @param num_chars    Number of characters to decode.
     * @return             UTF-8 string.
     */
    [[nodiscard]] static std::string decodeGsm7bit(
        const std::vector<uint8_t>& gsm7_bytes,
        std::size_t                 num_chars);

    /**
     * @brief Decode an EF_ADN alpha identifier stored as unpacked GSM-7.
     *
     * Each byte is a direct GSM-7 code point (0x00-0x7F), one byte per
     * character (ETSI TS 151 011 §10.6.1).  Trailing 0xFF padding should be
     * stripped before calling.  Bytes >= 0x80 are replaced with '?'.
     *
     * @param bytes  Raw alpha field bytes (0xFF padding already removed).
     * @return       UTF-8 string.
     */
    [[nodiscard]] static std::string decodeGsm7bitUnpacked(
        const std::vector<uint8_t>& bytes);

    /**
     * @brief Encode a UTF-8 string to GSM 7-bit unpacked format.
     *
     * One byte per character (ETSI TS 151 011 §10.6.1).  Characters not in
     * the GSM 7-bit table are replaced with '?' (0x3F).
     *
     * @param utf8_string  Input string.
     * @param max_bytes    Maximum number of bytes to produce.
     * @return             Unpacked bytes (one byte per GSM-7 character).
     */
    [[nodiscard]] static std::vector<uint8_t> encodeGsm7bitUnpacked(
        const std::string& utf8_string,
        std::size_t        max_bytes);

    /**
     * @brief Encode a UTF-8 string to GSM 7-bit packed format.
     *
     * Only characters that exist in the GSM 7-bit default alphabet are
     * encodable.  Unknown characters are replaced with '?'.
     *
     * @param utf8_string  Input string.
     * @param max_chars    Maximum number of characters allowed.
     * @return             Packed 7-bit bytes.
     */
    [[nodiscard]] static std::vector<uint8_t> encodeGsm7bit(
        const std::string& utf8_string,
        std::size_t        max_chars);

    // -----------------------------------------------------------------------
    // UCS-2 encoding / decoding (public for testing)
    // -----------------------------------------------------------------------

    /**
     * @brief Decode a UCS-2 BE encoded name field to UTF-8.
     *
     * Handles both raw UCS-2 (first byte 0x80) and the compact form
     * (first byte 0x81 or 0x82) as defined in ETSI TS 102 221 Annex A.
     *
     * @param ucs2_bytes  Raw name field bytes.
     * @return            UTF-8 decoded string.
     */
    [[nodiscard]] static std::string decodeUcs2Name(
        const std::vector<uint8_t>& ucs2_bytes);

    /**
     * @brief Encode a UTF-8 string to the most compact UCS-2 form that fits
     *        within @p max_bytes.
     *
     * The encoder tries the three forms defined in ETSI TS 102 221 Annex A
     * in order of preference (shortest first):
     *
     *  1. **0x81** - compact form 1 (3-byte header + 1 byte/char): chosen when
     *     all non-GSM-7 code points fit within a 128-codepoint window whose
     *     base fits in 8 bits (window start ≤ U+FF80).  Saves one byte over
     *     0x82 and up to N bytes over 0x80.
     *  2. **0x82** - compact form 2 (4-byte header + 1 byte/char): chosen when
     *     0x81 is not applicable but all non-GSM-7 code points fit within any
     *     128-codepoint window in the BMP.
     *  3. **0x80** - raw UCS-2 big-endian (1-byte header + 2 bytes/char):
     *     always applicable; used when characters span more than one 128-wide
     *     window or when a compact form would exceed @p max_bytes.
     *
     * Using compact forms allows more characters to be stored in a fixed-size
     * EF_ADN alpha field: a field of N bytes holds at most (N−1)/2 characters
     * with 0x80, but up to N−3 characters with 0x81 or N−4 with 0x82.
     *
     * @param utf8_string  Input string (UTF-8).
     * @param max_bytes    Maximum bytes to produce (including the header byte).
     * @return             Encoded bytes; empty when @p utf8_string is empty or
     *                     @p max_bytes < 3.
     */
    [[nodiscard]] static std::vector<uint8_t> encodeUcs2Name(
        const std::string& utf8_string,
        std::size_t        max_bytes);

    // -----------------------------------------------------------------------
    // Name shortening
    // -----------------------------------------------------------------------

    /**
     * @brief Shorten a contact name to at most @p max_chars Unicode characters.
     *
     * Takes the surname and given names as separate fields (matching the two-column
     * CSV format).  Internally reconstructs the combined form
     * @c "Surname [Firstname [Middle1 [Middle2 ...]]]" before applying shortening.
     *
     * Shortening rules:
     *  - If @p max_chars is 0 or @p surname is empty, return an empty string.
     *  - If @p max_chars is 1, return the first character of the surname
     *    (even when given names are present).
     *  - If only a surname is present (given_names is empty), take the first
     *    @p max_chars characters of the surname.
     *  - If given names are also present and @p max_chars >= 2:
     *    -# Take up to min(@p max_chars − 1, length(surname)) characters of
     *       the surname.
     *    -# Fill the remaining budget with characters from the concatenation
     *       of all given-name parts (joined without any separating spaces),
     *       until the total reaches @p max_chars.
     *    -# No separator is inserted between the surname portion and the
     *       given-name portion.
     *
     * The function counts Unicode code points (not UTF-8 bytes), so multi-byte
     * characters are counted as one character each.
     *
     * @param surname    UTF-8 surname string.
     * @param given_names  UTF-8 given-names string (may be empty).
     * @param max_chars  Maximum number of Unicode characters in the result.
     * @return           Shortened UTF-8 string (length ≤ @p max_chars code points).
     */
    [[nodiscard]] static std::string shortenName(const std::string& surname,
                                                  const std::string& given_names,
                                                  std::size_t        max_chars);

    // -----------------------------------------------------------------------
    // Name encoding decision
    // -----------------------------------------------------------------------

    /**
     * @brief Determine whether a UTF-8 string can be encoded in GSM 7-bit.
     *
     * @param utf8_string  String to test.
     * @return             True when all characters are in the GSM 7-bit table.
     */
    [[nodiscard]] static bool isEncodableAsGsm7bit(const std::string& utf8_string);

    // -----------------------------------------------------------------------
    // Record (de)serialisation
    // -----------------------------------------------------------------------

    /**
     * @brief Decode a raw EF_ADN record byte vector to a PhonebookEntry.
     *
     * @param raw_record    Record bytes (length = record_length of the EF).
     * @param record_index  1-based record number (stored in result).
     * @return              Decoded entry.
     */
    [[nodiscard]] static PhonebookEntry decodeAdnRecord(
        const std::vector<uint8_t>& raw_record,
        int                         record_index);

    /**
     * @brief Encode a PhonebookEntry to a raw EF_ADN record byte vector.
     *
     * @param entry          Entry to encode.
     * @param record_length  Target record length in bytes.
     * @param ascii_only     When true, force GSM-7 (transliteration assumed done).
     * @return               Encoded record bytes, padded to record_length.
     */
    [[nodiscard]] static std::vector<uint8_t> encodeAdnRecord(
        const PhonebookEntry& entry,
        uint16_t              record_length,
        bool                  ascii_only = false);

    // -----------------------------------------------------------------------
    // Capacity info
    // -----------------------------------------------------------------------

    /**
     * @brief Return the file properties from the most recent readPhonebook()
     *        or writePhonebook() call.
     *
     * Provides the caller (main.cpp) with the SIM capacity data needed to
     * print a summary line without duplicating the EF SELECT logic.
     *
     * @return  FileProperties populated after the last phonebook operation.
     *          Zero-initialised if neither readPhonebook() nor writePhonebook()
     *          has been called yet.
     */
    [[nodiscard]] const FileProperties& lastFileProperties() const noexcept;

    // -----------------------------------------------------------------------
    // EF_PBR and EF_EXT1 (public for testing)
    // -----------------------------------------------------------------------

    /**
     * @brief Parse EF_PBR records to locate EF_ADN and EF_EXT1 file identifiers.
     *
     * Reads all records of the EF_PBR file (which must already be selected)
     * and scans each record's TLV content for the EF_ADN tag (0xC0) and the
     * EF_EXT1 tag (0xC2).  Returns a PbrInfo with the discovered FIDs.
     *
     * Per ETSI TS 131 102 §4.4.2.1, each EF_PBR record is a TLV list where:
     *   - tag 0xC0 → EF_ADN  (value = 2-byte FID)
     *   - tag 0xC2 → EF_EXT1 (value = 2-byte FID)
     *   - tag 0xC4 → EF_ANR  (value = 2-byte FID)
     *
     * @param pbr_records  Raw byte vectors of all EF_PBR records.
     * @return             PbrInfo with any discovered FIDs.
     */
    [[nodiscard]] static PbrInfo parsePbrRecords(
        const std::vector<std::vector<uint8_t>>& pbr_records);

    /**
     * @brief Follow an EF_EXT1 chain starting at @p first_record_number and
     *        return all extension name bytes concatenated.
     *
     * EF_EXT1 record layout (ETSI TS 151 011 §10.6.3), 13 bytes total:
     *   - Byte 1 (index 0): record type (0x02 = additional data)
     *   - Byte 2 (index 1): length of valid data in the payload (0–10)
     *   - Bytes 3-12 (indices 2-11): up to 10 bytes of additional data
     *   - Byte 13 (index 12): next record number (0xFF = end of chain)
     *
     * Only records with type byte 0x02 are used; other type values are ignored.
     *
     * @param ext1_records      All EF_EXT1 records (1-indexed: index 0 is record 1).
     * @param first_record_num  1-based record number of the first chain link.
     * @return                  Concatenated additional name bytes (raw, no padding).
     */
    [[nodiscard]] static std::vector<uint8_t> readExt1Chain(
        const std::vector<std::vector<uint8_t>>& ext1_records,
        uint8_t                                   first_record_num);

    /**
     * @brief Encode @p extra_bytes as a chain of EF_EXT1 records.
     *
     * Allocates consecutive free slots (0xFF-filled records) from
     * @p ext1_records starting at index 0.  Each record holds 11 payload
     * bytes; the last byte of each record is the next-record pointer
     * (or 0xFF for end-of-chain).
     *
     * @param extra_bytes    Bytes to store in EF_EXT1 (may be empty).
     * @param ext1_records   Current EF_EXT1 record contents (modified in place).
     * @return               1-based record number of the first allocated slot,
     *                       or 0xFF when @p extra_bytes is empty or allocation
     *                       failed (no free slots).
     */
    [[nodiscard]] static uint8_t writeExt1Chain(
        const std::vector<uint8_t>&         extra_bytes,
        std::vector<std::vector<uint8_t>>&  ext1_records);

private:
    // -----------------------------------------------------------------------
    // writePhonebook() sub-phases (extracted to keep functions < 100 lines)
    // -----------------------------------------------------------------------

    /// Outcome of encoding a single SIM slot.
    enum class SlotOutcome { AdnOnly, Ext1, AdnTruncated };

    /// Per-slot encoding metadata used for logging and phase-3 write.
    struct SlotInfo
    {
        SlotOutcome adn_outcome    { SlotOutcome::AdnOnly };
        std::string decoded_adn;   ///< Human-readable ADN portion of the name.
        std::string decoded_ext1;  ///< Human-readable EXT1 portion (empty when AdnOnly).
    };

    /**
     * @brief Encode all CSV entries into raw EF_ADN byte vectors.
     *
     * Produces one encoded record per SIM slot.  Slots beyond the CSV entry
     * count are filled with 0xFF (erase).  When a name is too long for the ADN
     * alpha field and EXT1 is available, the overflow is appended to
     * @p ext1_records and the EXT1 pointer is stored in @p slot_infos.
     *
     * @param entries           CSV entries to encode.
     * @param file_props        EF properties (record_length, number_of_records).
     * @param ascii_only        When true, force GSM-7 encoding.
     * @param ext1_records      EXT1 record pool (modified in place).
     * @param[out] slot_infos   Filled with per-slot outcome and decoded names.
     * @param[out] chains_written  Number of EXT1 chains allocated.
     * @return                  One encoded record per SIM slot.
     */
    [[nodiscard]] static std::vector<std::vector<uint8_t>> encodePhonebookEntries(
        const std::vector<PhonebookEntry>&  entries,
        const FileProperties&               file_props,
        bool                                ascii_only,
        std::vector<std::vector<uint8_t>>&  ext1_records,
        std::vector<SlotInfo>&              slot_infos,
        int&                                chains_written);

    /**
     * @brief Select the byte encoding for a full name string.
     *
     * Returns a GSM-7 unpacked or UCS-2 encoded byte vector for @p full_name.
     * If @p ascii_only is true or the name is GSM-7 encodable, GSM-7 unpacked
     * is used; otherwise UCS-2 is chosen.
     *
     * @param full_name   Composed name (surname + given names).
     * @param ascii_only  When true, force GSM-7 encoding.
     * @return            Encoded byte representation of the name.
     */
    [[nodiscard]] static std::vector<uint8_t> encodeNameBytes(
        const std::string& full_name,
        bool               ascii_only);

    /**
     * @brief Decode a stripped name byte vector to a UTF-8 string for logging.
     *
     * Strips trailing 0xFF padding, then decodes as UCS-2 (when the first byte
     * is a marker 0x80/0x81/0x82) or GSM-7 unpacked otherwise.
     *
     * @param name_bytes  Raw name bytes (may contain trailing 0xFF padding).
     * @return            Decoded UTF-8 string, or empty when @p name_bytes is
     *                    empty or all-padding.
     */
    [[nodiscard]] static std::string decodeNameBytesForLog(
        const std::vector<uint8_t>& name_bytes);

    /**
     * @brief Encode a single entry using EXT1 chaining for name overflow.
     *
     * Splits the encoded name between the ADN alpha field and an EXT1 chain,
     * writes the EXT1 chain, constructs the full ADN record, and fills
     * @p slot_info.  When no free EXT1 slot is available, falls back to
     * truncated plain ADN encoding.
     *
     * @param entry            Phonebook entry to encode.
     * @param full_name        Composed name string (for truncation warnings).
     * @param full_bytes       Pre-encoded name bytes from encodeNameBytes().
     * @param name_field_length Length of the ADN alpha-identifier field.
     * @param file_props       EF properties (record_length).
     * @param ascii_only       When true, force GSM-7 on any fallback re-encode.
     * @param ext1_records     EXT1 record pool (modified in place).
     * @param[out] slot_info   Filled with encoding outcome and decoded names.
     * @param[out] chains_written  Incremented by 1 when an EXT1 chain is written.
     * @return                 Encoded ADN record bytes.
     */
    [[nodiscard]] static std::vector<uint8_t> encodeEntryWithExt1(
        const PhonebookEntry&              entry,
        const std::string&                 full_name,
        const std::vector<uint8_t>&        full_bytes,
        std::size_t                        name_field_length,
        const FileProperties&              file_props,
        bool                               ascii_only,
        std::vector<std::vector<uint8_t>>& ext1_records,
        SlotInfo&                          slot_info,
        int&                               chains_written);

    /**
     * @brief Encode a single entry into a plain ADN record (no EXT1).
     *
     * Encodes the entry into the ADN alpha field, warns if the name was
     * silently truncated, and fills @p slot_info.
     *
     * @param entry            Phonebook entry to encode.
     * @param full_name        Composed name string (for truncation warnings).
     * @param name_field_length Length of the ADN alpha-identifier field.
     * @param file_props       EF properties (record_length).
     * @param ascii_only       When true, force GSM-7 encoding.
     * @param[out] slot_info   Filled with encoding outcome and decoded name.
     * @return                 Encoded ADN record bytes.
     */
    [[nodiscard]] static std::vector<uint8_t> encodeEntryPlain(
        const PhonebookEntry& entry,
        const std::string&    full_name,
        std::size_t           name_field_length,
        const FileProperties& file_props,
        bool                  ascii_only,
        SlotInfo&             slot_info);

    /**
     * @brief Log what will be written (or would be written in dry-run mode).
     *
     * @param entries        CSV entries.
     * @param encoded        Encoded records (from encodePhonebookEntries).
     * @param slot_infos     Per-slot outcome metadata.
     * @param file_props     EF properties (number_of_records).
     * @param dry_run        Prefix each line with "[DRY-RUN]" when true.
     * @param debug          Emit raw hex dumps when true.
     */
    static void logPhonebookPlan(
        const std::vector<PhonebookEntry>&        entries,
        const std::vector<std::vector<uint8_t>>&  encoded,
        const std::vector<SlotInfo>&              slot_infos,
        const FileProperties&                     file_props,
        bool                                      dry_run,
        bool                                      debug);

    /**
     * @brief Execute the three-phase atomic write to the SIM card.
     *
     * Phase 1 - Write all ADN records with ext1_ptr = 0xFF (safe placeholder).
     * Phase 2 - Write all modified EF_EXT1 records.
     * Phase 3 - Update only EXT1-using ADN records with the real EXT1 pointer.
     *
     * @param entries        CSV entries (for the entry/delete log prefix).
     * @param encoded        Final encoded ADN records.
     * @param slot_infos     Per-slot outcome (determines which slots get a placeholder).
     * @param ext1_records   EXT1 record pool to write in phase 2.
     * @param file_props     EF properties.
     * @param ef_type        Which EF to write.
     * @param ext1_fid       EF_EXT1 file identifier.
     * @param chains_written Number of EXT1 chains (skips phase 3 when 0).
     * @param name_field_length  Length of the alpha-identifier field in bytes.
     */
    void executeThreePhaseWrite(
        const std::vector<PhonebookEntry>&        entries,
        const std::vector<std::vector<uint8_t>>&  encoded,
        const std::vector<SlotInfo>&              slot_infos,
        const std::vector<std::vector<uint8_t>>&  ext1_records,
        const FileProperties&                     file_props,
        PhonebookEfType                           ef_type,
        uint16_t                                  ext1_fid,
        int                                       chains_written,
        std::size_t                               name_field_length);

    /**
     * @brief Select EF_PBR, parse it, then select and read all records of EF_EXT1.
     *
     * Performs the following steps under ADF_USIM:
     *  1. SELECT EF_PBR (0x4F30) and read every record.
     *  2. Call parsePbrRecords() to discover the EF_EXT1 FID.
     *  3. If no EF_EXT1 FID is found, fall back to SimFileId::EF_EXT1 (0x6F4A).
     *  4. SELECT the EF_EXT1 file and read every record into a vector.
     *
     * On any card error (file not found, read failure) the method logs a
     * message and returns an empty vector so the caller can fall back silently
     * to plain EF_ADN mode.
     *
     * @return  Pair of:
     *           - Vector of raw EF_EXT1 record bytes (index 0 = record 1).
     *             Empty when EF_PBR or EF_EXT1 is not available.
     *           - The EF_EXT1 FID actually used (discovered from EF_PBR,
     *             or SimFileId::EF_EXT1 as fallback).
     */
    [[nodiscard]] std::pair<std::vector<std::vector<uint8_t>>, uint16_t> loadExt1Records();

    /**
     * @brief Select a phonebook EF by path, with DF_TELECOM fallback for USIM cards.
     *
     * On USIM cards, first attempts the ADF_USIM path.  If the card returns
     * SW 6A82 (file not found) - common for EF_ADN on modern USIMs - the
     * selection is retried via the backwards-compatible DF_TELECOM path.
     * On non-USIM cards only the DF_TELECOM path is used.
     *
     * @param ef_type    Which EF to select.
     * @param return_fci When true, request File Control Information.
     * @return           FCI response of the selected file.
     * @throws SimException  If both paths fail or any other card error occurs.
     */
    [[nodiscard]] ApduResponse selectEfWithFallback(PhonebookEfType ef_type,
                                                    bool            return_fci);

    SimFilesystem& filesystem_;
    bool           is_usim_;
    FileProperties last_file_props_{};  ///< File properties from the last read/write.
    uint16_t       adn_parent_df_{ SimFileId::DF_TELECOM };  ///< DF that contains EF_ADN (set by selectEfWithFallback()).
};

} // namespace simcm
