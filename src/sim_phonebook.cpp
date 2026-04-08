/**
 * @file sim_phonebook.cpp
 * @brief SIM phonebook orchestration: EF_ADN/EF_FDN/EF_SDN read/write,
 *        three-phase write with EF_EXT1 chaining.
 *
 * Encoding/decoding is implemented in the companion files:
 *  - sim_encoding_bcd.cpp  - BCD phone-number codec
 *  - sim_encoding_gsm7.cpp - GSM 7-bit default alphabet codec
 *  - sim_encoding_ucs2.cpp - UCS-2 name codec
 *  - sim_adn_record.cpp    - EF_ADN record codec, EF_EXT1 helpers, shortenName
 *
 * References:
 *  - ETSI TS 151 011 v4  - GSM SIM Application Specification
 *  - ETSI TS 123 038 v16 - GSM default alphabet (7-bit)
 *  - ETSI TS 102 221 v16 - UICC Terminal Interface (UCS-2 name encoding)
 *  - ETSI TS 131 102 v16 - USIM Application Specification (EF_PBR, EF_EXT1)
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "sim_phonebook.hpp"
#include "sim_filesystem.hpp"
#include "messages.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <cstring>
#include <string>

namespace simcm {

// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------

SimPhonebook::SimPhonebook(SimFilesystem& filesystem, bool is_usim)
    : filesystem_(filesystem)
    , is_usim_(is_usim)
{}

// ---------------------------------------------------------------------------
// selectEfWithFallback
// ---------------------------------------------------------------------------

ApduResponse SimPhonebook::selectEfWithFallback(PhonebookEfType ef_type,
                                                bool            return_fci)
{
    // Resolve the EF file identifier
    uint16_t ef_fid = SimFileId::EF_ADN;
    switch (ef_type)
    {
        case PhonebookEfType::ADN: ef_fid = SimFileId::EF_ADN; break;
        case PhonebookEfType::FDN: ef_fid = SimFileId::EF_FDN; break;
        case PhonebookEfType::SDN: ef_fid = SimFileId::EF_SDN; break;
    }

    // Build the DF_TELECOM path (works on all SIMs including USIM fallback)
    const std::vector<uint16_t> telecom_path =
        { SimFileId::MF, SimFileId::DF_TELECOM, ef_fid };

    if (!is_usim_)
    {
        adn_parent_df_ = SimFileId::DF_TELECOM;
        return filesystem_.selectByPath(telecom_path, return_fci);
    }

    // USIM: first try the canonical ADF_USIM path
    const std::vector<uint16_t> usim_path =
        { SimFileId::MF, SimFileId::ADF_USIM, ef_fid };

    try
    {
        ApduResponse resp = filesystem_.selectByPath(usim_path, return_fci);
        adn_parent_df_ = SimFileId::ADF_USIM;   // USIM path succeeded
        return resp;
    }
    catch (const SimException& ex)
    {
        // SW 6A82 = file not found under ADF_USIM; retry via DF_TELECOM.
        // Any other error is a genuine failure - re-throw immediately.
        if (ex.statusWord() != 0x6A82)
        {
            throw;
        }
    }

    // Fallback: DF_TELECOM path (backwards-compatible location for EF_ADN/FDN/SDN)
    adn_parent_df_ = SimFileId::DF_TELECOM;
    return filesystem_.selectByPath(telecom_path, return_fci);
}

// ---------------------------------------------------------------------------
// lastFileProperties
// ---------------------------------------------------------------------------

const FileProperties& SimPhonebook::lastFileProperties() const noexcept
{
    return last_file_props_;
}

// ---------------------------------------------------------------------------
// readPhonebook
// ---------------------------------------------------------------------------

std::vector<PhonebookEntry> SimPhonebook::readPhonebook(PhonebookEfType ef_type,
                                                        bool            use_ext1)
{
    // Select the file and get its properties (with DF_TELECOM fallback for USIM)
    ApduResponse fci_response = selectEfWithFallback(ef_type, /*return_fci=*/true);
    if (filesystem_.debug())
    {
        std::cerr << "DEBUG FCI raw (" << fci_response.data.size() << " bytes) [readPhonebook]\n";
    }
    FileProperties file_props = SimFilesystem::parseFci(fci_response.data);

    if (file_props.record_length == 0 || file_props.number_of_records == 0)
    {
        const std::string ef_name =
            (ef_type == PhonebookEfType::ADN) ? "EF_ADN" :
            (ef_type == PhonebookEfType::FDN) ? "EF_FDN" : "EF_SDN";
        throw SimException(
            msgf(MessageId::FILE_NOT_FOUND, ef_name.c_str()));
    }

    last_file_props_ = file_props;

    // -----------------------------------------------------------------------
    // EF_PBR / EF_EXT1: load all extension records when requested
    // -----------------------------------------------------------------------
    // ext1_records[i] holds the raw bytes of EF_EXT1 record (i+1).
    // This vector is empty when EF_EXT1 is not available or not requested.
    std::vector<std::vector<uint8_t>> ext1_records;

    if (use_ext1 && ef_type == PhonebookEfType::ADN)
    {
        std::cout << msg(MessageId::PBR_READING) << "\n";
        auto [records, fid] = loadExt1Records();
        ext1_records = std::move(records);
        (void)fid;  // read path does not need the FID

        // loadExt1Records() navigates away from the currently selected EF_ADN
        // (into ADF_USIM or DF_TELECOM).  Re-select the target EF so that the
        // record loop below always has a valid EF selected (avoids SW 6986).
        (void)selectEfWithFallback(ef_type, /*return_fci=*/false);
    }

    // Read all ADN records
    std::vector<PhonebookEntry> entries;
    entries.reserve(file_props.number_of_records);
    int ext1_chains_followed = 0;

    for (uint16_t record_index = 1;
         record_index <= file_props.number_of_records;
         ++record_index)
    {
        std::vector<uint8_t> raw_record =
            filesystem_.readRecord(record_index, file_props.record_length, file_props.number_of_records);

        PhonebookEntry entry = decodeAdnRecord(raw_record, record_index);

        // Append EF_EXT1 extension name bytes when available
        if (!entry.is_empty && !ext1_records.empty())
        {
            const std::size_t name_field_len = file_props.record_length - 14;
            if (name_field_len > 0)
            {
                // Dual EXT1-pointer convention:
                //   • Byte [record_size - 14] (= last byte of ADN fixed trailer,
                //     the BCD length field's overflow slot, spec-defined):
                //     Not used here — that is the standard BCD number overflow
                //     pointer defined in TS 151 011 §10.6.1.
                //   • Byte [name_field_len - 1] (= last byte of the alpha
                //     identifier, 0-indexed): industry-practice name-overflow
                //     pointer.  The spec is silent on how to extend the alpha
                //     field; commercial SIM tools use this last alpha byte as a
                //     pointer to an EF_EXT1 chain carrying the rest of the name.
                //     A value of 0xFF means "no extension"; any other non-zero
                //     value is treated as a 1-based EF_EXT1 record number.
                const uint8_t ext1_ptr = raw_record[name_field_len - 1];
                if (ext1_ptr != 0xFF && ext1_ptr != 0x00)
                {
                    ++ext1_chains_followed;

                    const std::vector<uint8_t> extra_bytes =
                        readExt1Chain(ext1_records, ext1_ptr);

                    if (!extra_bytes.empty())
                    {
                        // The pointer byte is not name data; rebuild the name
                        // from the alpha field without the pointer byte, then
                        // append the extension bytes and re-decode.
                        std::vector<uint8_t> full_alpha(
                            raw_record.begin(),
                            raw_record.begin()
                                + static_cast<std::ptrdiff_t>(name_field_len - 1));

                        // Strip trailing 0xFF padding from the ADN prefix
                        // before appending the extension bytes, so that the
                        // padding does not appear in the middle of the name.
                        while (!full_alpha.empty() && full_alpha.back() == 0xFF)
                        {
                            full_alpha.pop_back();
                        }

                        full_alpha.insert(full_alpha.end(),
                                          extra_bytes.begin(),
                                          extra_bytes.end());

                        if (!full_alpha.empty())
                        {
                            const uint8_t first_byte = full_alpha[0];
                            std::string full_name;
                            if (first_byte == 0x80 ||
                                first_byte == 0x81 ||
                                first_byte == 0x82)
                            {
                                full_name = decodeUcs2Name(full_alpha);
                            }
                            else
                            {
                                full_name = decodeGsm7bitUnpacked(full_alpha);
                            }

                            // Split into surname + given_names
                            const std::size_t sp = full_name.find(' ');
                            if (sp == std::string::npos)
                            {
                                entry.surname     = full_name;
                                entry.given_names = {};
                            }
                            else
                            {
                                entry.surname     = full_name.substr(0, sp);
                                entry.given_names = full_name.substr(sp + 1);
                            }
                        }
                    }
                }
            }
        }

        entries.push_back(std::move(entry));
    }

    if (ext1_chains_followed > 0)
    {
        std::cout << msgf(MessageId::EXT1_CHAINS_READ_SUMMARY, ext1_chains_followed) << "\n";
    }

    return entries;
}

// ---------------------------------------------------------------------------
// writePhonebook
// ---------------------------------------------------------------------------

void SimPhonebook::writePhonebook(const std::vector<PhonebookEntry>& entries,
                                  PhonebookEfType ef_type,
                                  bool dry_run,
                                  bool ascii_only,
                                  bool use_ext1)
{
    // Select the file and get its properties (with DF_TELECOM fallback for USIM)
    ApduResponse fci_response = selectEfWithFallback(ef_type, /*return_fci=*/true);
    if (filesystem_.debug())
    {
        std::cerr << "DEBUG FCI raw (" << fci_response.data.size()
                  << " bytes) [writePhonebook]\n";
    }
    FileProperties file_props = SimFilesystem::parseFci(fci_response.data);

    if (file_props.record_length == 0 || file_props.number_of_records == 0)
    {
        const std::string ef_name =
            (ef_type == PhonebookEfType::ADN) ? "EF_ADN" :
            (ef_type == PhonebookEfType::FDN) ? "EF_FDN" : "EF_SDN";
        throw SimException(msgf(MessageId::FILE_NOT_FOUND, ef_name.c_str()));
    }

    last_file_props_ = file_props;

    if (entries.size() > static_cast<std::size_t>(file_props.number_of_records))
    {
        std::cout << msgf(MessageId::TOO_MANY_ENTRIES,
                          static_cast<int>(entries.size()),
                          static_cast<int>(file_props.number_of_records))
                   << "\n";
    }

    // -----------------------------------------------------------------------
    // EF_PBR / EF_EXT1: load all extension records and clear used slots
    // -----------------------------------------------------------------------
    std::vector<std::vector<uint8_t>> ext1_records;
    uint16_t ext1_fid = SimFileId::EF_EXT1;

    if (use_ext1 && ef_type == PhonebookEfType::ADN)
    {
        auto [records, fid] = loadExt1Records();
        ext1_records = std::move(records);
        ext1_fid     = fid;

        // Re-select the target EF after navigating into ADF_USIM paths
        (void)selectEfWithFallback(ef_type, /*return_fci=*/false);

        for (std::vector<uint8_t>& slot : ext1_records)
        {
            slot.assign(slot.size(), 0xFF);
        }
    }

    // -----------------------------------------------------------------------
    // Encode, log, and write
    // -----------------------------------------------------------------------
    const std::size_t name_field_length =
        static_cast<std::size_t>(file_props.record_length) - 14u;

    std::vector<SlotInfo> slot_infos(file_props.number_of_records);
    int chains_written = 0;

    const std::vector<std::vector<uint8_t>> encoded =
        encodePhonebookEntries(entries, file_props, ascii_only,
                               ext1_records, slot_infos, chains_written);

    if (chains_written > 0)
    {
        std::cout << msgf(MessageId::EXT1_CHAINS_WRITE_SUMMARY, chains_written) << "\n";
    }

    logPhonebookPlan(entries, encoded, slot_infos, file_props,
                     dry_run, filesystem_.debug());

    if (!dry_run)
    {
        executeThreePhaseWrite(entries, encoded, slot_infos, ext1_records,
                               file_props, ef_type, ext1_fid,
                               chains_written, name_field_length);
    }
}

// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// encodeNameBytes
// ---------------------------------------------------------------------------

std::vector<uint8_t> SimPhonebook::encodeNameBytes(const std::string& full_name,
                                                    bool               ascii_only)
{
    if (ascii_only || isEncodableAsGsm7bit(full_name))
        return encodeGsm7bitUnpacked(full_name, full_name.size());
    return encodeUcs2Name(full_name, full_name.size() * 4 + 1);
}

// ---------------------------------------------------------------------------
// decodeNameBytesForLog
// ---------------------------------------------------------------------------

std::string SimPhonebook::decodeNameBytesForLog(const std::vector<uint8_t>& name_bytes)
{
    std::vector<uint8_t> stripped = name_bytes;
    while (!stripped.empty() && stripped.back() == 0xFF)
        stripped.pop_back();
    if (stripped.empty())
        return {};
    const uint8_t fb = stripped[0];
    return (fb == 0x80 || fb == 0x81 || fb == 0x82)
        ? decodeUcs2Name(stripped)
        : decodeGsm7bitUnpacked(stripped);
}

// ---------------------------------------------------------------------------
// encodeEntryWithExt1
// ---------------------------------------------------------------------------

std::vector<uint8_t> SimPhonebook::encodeEntryWithExt1(
    const PhonebookEntry&              entry,
    const std::string&                 full_name,
    const std::vector<uint8_t>&        full_bytes,
    std::size_t                        name_field_length,
    const FileProperties&              file_props,
    bool                               ascii_only,
    std::vector<std::vector<uint8_t>>& ext1_records,
    SlotInfo&                          slot_info,
    int&                               chains_written)
{
    std::size_t adn_name_bytes = name_field_length - 1u;

    // For raw UCS-2 (scheme byte 0x80) the encoding is:
    //   1 scheme byte + N×2 data bytes
    // so a valid split point must be at an odd byte offset (1 + even).
    // If adn_name_bytes is even, decrement by one to stay on a
    // 2-byte character boundary and avoid splitting a code point.
    if (!full_bytes.empty() && full_bytes[0] == 0x80 &&
        (adn_name_bytes % 2u) == 0u)
    {
        --adn_name_bytes;
    }

    std::vector<uint8_t> adn_alpha(
        full_bytes.begin(),
        full_bytes.begin()
            + static_cast<std::ptrdiff_t>(
                  std::min(adn_name_bytes, full_bytes.size())));

    std::vector<uint8_t> extra_bytes;
    if (full_bytes.size() > adn_name_bytes)
    {
        extra_bytes.assign(
            full_bytes.begin() + static_cast<std::ptrdiff_t>(adn_name_bytes),
            full_bytes.end());
    }

    const uint8_t ext1_ptr = writeExt1Chain(extra_bytes, ext1_records);

    if (ext1_ptr == 0xFF)
    {
        // No free EXT1 slots - fall back to truncated plain ADN
        std::cout << msgf(MessageId::EXT1_NO_FREE_SLOTS,
                          static_cast<int>(ext1_records.size())) << "\n";
        std::vector<uint8_t> record =
            encodeAdnRecord(entry, file_props.record_length, ascii_only);

        std::vector<uint8_t> adn_field(
            record.begin(),
            record.begin() + static_cast<std::ptrdiff_t>(name_field_length));
        slot_info.decoded_adn  = decodeNameBytesForLog(adn_field);
        slot_info.adn_outcome  = SlotOutcome::AdnTruncated;

        // Warn: name was truncated because no EXT1 slot was available
        if (slot_info.decoded_adn != full_name)
        {
            std::cerr << msgf(MessageId::NAME_TRUNCATED_WARNING,
                              full_name.c_str(),
                              slot_info.decoded_adn.c_str())
                      << "\n";
        }
        return record;
    }

    ++chains_written;

    // Build ADN record: alpha bytes + ext1_ptr + phone number fields
    std::vector<uint8_t> record(file_props.record_length, 0xFF);
    for (std::size_t i = 0; i < name_field_length - 1u; ++i)
        record[i] = (i < adn_alpha.size()) ? adn_alpha[i] : 0xFF;
    record[name_field_length - 1u] = ext1_ptr;

    if (!entry.number.empty())
    {
        uint8_t ton_npi_byte;
        std::vector<uint8_t> bcd = encodeBcdNumber(entry.number, 10u, ton_npi_byte);
        if (bcd.size() > 10u) bcd.resize(10u);

        // Warn if BCD encoding truncated the number
        const std::string decoded_back =
            decodeBcdNumber(bcd,
                            static_cast<uint8_t>(bcd.size() * 2u),
                            ton_npi_byte);
        if (decoded_back != entry.number)
        {
            std::cerr << msgf(MessageId::PHONE_NUMBER_TRUNCATED_WARNING,
                              entry.number.c_str(),
                              decoded_back.c_str())
                      << "\n";
        }

        const uint8_t bcd_len = static_cast<uint8_t>(bcd.size() + 1u);
        record[name_field_length]      = bcd_len;
        record[name_field_length + 1u] = ton_npi_byte;
        std::copy(bcd.begin(), bcd.end(),
                  record.begin()
                      + static_cast<std::ptrdiff_t>(name_field_length + 2u));
    }

    slot_info.decoded_adn  = decodeNameBytesForLog(adn_alpha);
    slot_info.decoded_ext1 = extra_bytes.empty()
        ? std::string{}
        : decodeNameBytesForLog(extra_bytes);
    slot_info.adn_outcome  = SlotOutcome::Ext1;
    return record;
}

// ---------------------------------------------------------------------------
// encodeEntryPlain
// ---------------------------------------------------------------------------

std::vector<uint8_t> SimPhonebook::encodeEntryPlain(
    const PhonebookEntry& entry,
    const std::string&    full_name,
    std::size_t           name_field_length,
    const FileProperties& file_props,
    bool                  ascii_only,
    SlotInfo&             slot_info)
{
    std::vector<uint8_t> record =
        encodeAdnRecord(entry, file_props.record_length, ascii_only);

    std::vector<uint8_t> adn_field(
        record.begin(),
        record.begin() + static_cast<std::ptrdiff_t>(name_field_length));
    slot_info.decoded_adn = decodeNameBytesForLog(adn_field);
    slot_info.adn_outcome = SlotOutcome::AdnOnly;

    // Warn if the name was silently truncated to fit the ADN alpha field
    if (!slot_info.decoded_adn.empty() && slot_info.decoded_adn != full_name)
    {
        std::cerr << msgf(MessageId::NAME_TRUNCATED_WARNING,
                          full_name.c_str(),
                          slot_info.decoded_adn.c_str())
                  << "\n";
    }
    return record;
}

// ---------------------------------------------------------------------------
// encodePhonebookEntries
// ---------------------------------------------------------------------------

std::vector<std::vector<uint8_t>> SimPhonebook::encodePhonebookEntries(
    const std::vector<PhonebookEntry>&  entries,
    const FileProperties&               file_props,
    bool                                ascii_only,
    std::vector<std::vector<uint8_t>>&  ext1_records,
    std::vector<SlotInfo>&              slot_infos,
    int&                                chains_written)
{
    const std::size_t name_field_length =
        static_cast<std::size_t>(file_props.record_length) - 14u;

    std::vector<std::vector<uint8_t>> encoded(file_props.number_of_records);
    chains_written = 0;

    for (uint16_t slot_index = 1;
         slot_index <= file_props.number_of_records;
         ++slot_index)
    {
        const std::size_t entry_index = static_cast<std::size_t>(slot_index - 1);

        if (entry_index >= entries.size())
        {
            encoded[entry_index].assign(file_props.record_length, 0xFF);
            continue;
        }

        const PhonebookEntry& entry = entries[entry_index];

        const std::string full_name = entry.given_names.empty()
            ? entry.surname
            : entry.surname + ' ' + entry.given_names;

        const std::vector<uint8_t> full_bytes = encodeNameBytes(full_name, ascii_only);

        // Determine whether this entry needs EXT1 chaining
        const bool needs_ext1 =
            !ext1_records.empty()
            && name_field_length > 1u
            && full_bytes.size() > name_field_length - 1u;

        if (needs_ext1)
        {
            encoded[entry_index] = encodeEntryWithExt1(
                entry, full_name, full_bytes,
                name_field_length, file_props, ascii_only,
                ext1_records, slot_infos[entry_index], chains_written);
        }
        else
        {
            encoded[entry_index] = encodeEntryPlain(
                entry, full_name,
                name_field_length, file_props, ascii_only,
                slot_infos[entry_index]);
        }
    }

    return encoded;
}

// ---------------------------------------------------------------------------
// logPhonebookPlan
// ---------------------------------------------------------------------------

void SimPhonebook::logPhonebookPlan(
    const std::vector<PhonebookEntry>&        entries,
    const std::vector<std::vector<uint8_t>>&  encoded,
    const std::vector<SlotInfo>&              slot_infos,
    const FileProperties&                     file_props,
    bool                                      dry_run,
    bool                                      debug)
{
    const std::string prefix = dry_run ? msg(MessageId::DRY_RUN_PREFIX) : "";

    for (uint16_t slot_index = 1;
         slot_index <= file_props.number_of_records;
         ++slot_index)
    {
        const std::size_t entry_index = static_cast<std::size_t>(slot_index - 1);

        if (entry_index < entries.size())
        {
            const SlotInfo&   si     = slot_infos[entry_index];
            const std::string number = entries[entry_index].number;

            switch (si.adn_outcome)
            {
                case SlotOutcome::AdnOnly:
                    std::cout << prefix
                              << msgf(MessageId::ENTRY_WRITTEN_ADN_ONLY,
                                      slot_index,
                                      si.decoded_adn.c_str(),
                                      number.c_str())
                              << "\n";
                    break;

                case SlotOutcome::Ext1:
                {
                    const std::string full_name =
                        entries[entry_index].given_names.empty()
                            ? entries[entry_index].surname
                            : entries[entry_index].surname + ' '
                                  + entries[entry_index].given_names;
                    std::cout << prefix
                              << msgf(MessageId::ENTRY_WRITTEN_EXT1,
                                      slot_index,
                                      full_name.c_str(),
                                      number.c_str(),
                                      si.decoded_adn.c_str(),
                                      si.decoded_ext1.c_str())
                              << "\n";
                    break;
                }

                case SlotOutcome::AdnTruncated:
                    std::cout << prefix
                              << msgf(MessageId::ENTRY_WRITTEN_ADN_TRUNCATED,
                                      slot_index,
                                      si.decoded_adn.c_str(),
                                      number.c_str())
                              << "\n";
                    break;
            }

            if (debug)
            {
                std::cout << "  [debug] raw[" << slot_index << "]:";
                for (const uint8_t b : encoded[entry_index])
                {
                    char hex_buf[4];
                    std::snprintf(hex_buf, sizeof(hex_buf), " %02X", b);
                    std::cout << hex_buf;
                }
                std::cout << "\n";
            }
        }
        else
        {
            std::cout << prefix
                      << msgf(MessageId::ENTRY_DELETED, slot_index) << "\n";
        }
    }
}

// ---------------------------------------------------------------------------
// executeThreePhaseWrite
// ---------------------------------------------------------------------------

void SimPhonebook::executeThreePhaseWrite(
    const std::vector<PhonebookEntry>&        entries,
    const std::vector<std::vector<uint8_t>>&  encoded,
    const std::vector<SlotInfo>&              slot_infos,
    const std::vector<std::vector<uint8_t>>&  ext1_records,
    const FileProperties&                     file_props,
    PhonebookEfType                           ef_type,
    uint16_t                                  ext1_fid,
    int                                       chains_written,
    std::size_t                               name_field_length)
{
    // PC/SC exclusive transaction guard - armed for the full three phases.
    struct TransactionGuard
    {
        SimFilesystem& fs;
        bool           armed;

        explicit TransactionGuard(SimFilesystem& filesystem, bool arm)
            : fs(filesystem), armed(arm)
        {
            if (armed) { fs.beginTransaction(); }
        }

        ~TransactionGuard()
        {
            if (armed)
            {
                try { fs.endTransaction(); }
                catch (...) {}
            }
        }

        TransactionGuard(const TransactionGuard&)            = delete;
        TransactionGuard& operator=(const TransactionGuard&) = delete;
    };

    TransactionGuard txn(filesystem_, /*arm=*/true);

    // -------------------------------------------------------------------
    // Phase 1: Write all ADN records with ext1_ptr = 0xFF (safe placeholder).
    // A power-loss here leaves valid ADN records that simply lack the EXT1
    // extension - the safe default.
    // -------------------------------------------------------------------
    (void)selectEfWithFallback(ef_type, /*return_fci=*/false);

    for (uint16_t slot_index = 1;
         slot_index <= file_props.number_of_records;
         ++slot_index)
    {
        const std::size_t entry_index = static_cast<std::size_t>(slot_index - 1);
        const std::vector<uint8_t>& record_bytes = encoded[entry_index];

        if (entry_index < entries.size()
            && slot_infos[entry_index].adn_outcome == SlotOutcome::Ext1)
        {
            // Write placeholder: identical to final record but ext1_ptr = 0xFF
            std::vector<uint8_t> placeholder = record_bytes;
            if (name_field_length > 0u && placeholder.size() >= name_field_length)
                placeholder[name_field_length - 1u] = 0xFF;
            filesystem_.updateRecord(slot_index, placeholder, file_props.number_of_records);
        }
        else
        {
            filesystem_.updateRecord(slot_index, record_bytes, file_props.number_of_records);
        }
    }

    // -------------------------------------------------------------------
    // Phase 2: Write all EF_EXT1 records.
    // -------------------------------------------------------------------
    if (!ext1_records.empty())
    {
        // Use the same parent DF that was resolved for EF_ADN.  On USIM cards
        // where EF_ADN fell back to DF_TELECOM, EF_EXT1 lives there too; using
        // ADF_USIM unconditionally would produce SW 6A82 on such cards.
        const std::vector<uint16_t> ext1_path =
            { SimFileId::MF, adn_parent_df_, ext1_fid };
        try
        {
            (void)filesystem_.selectByPath(ext1_path, /*return_fci=*/false);
            std::cout << msgf(MessageId::EXT1_CLEARING_SLOT,
                              static_cast<int>(ext1_records.size())) << "\n";
            for (std::size_t i = 0; i < ext1_records.size(); ++i)
            {
                filesystem_.updateRecord(static_cast<uint16_t>(i + 1u), ext1_records[i],
                                         static_cast<uint16_t>(ext1_records.size()));
            }
        }
        catch (const SimException& ex)
        {
            // Non-fatal: ADN records carry 0xFF placeholder so phonebook
            // is still readable.  Skip phase 3 - EXT1 pointers must not be set.
            std::cout << msg(MessageId::EXT1_WRITE_FAILED) << "\n";
            (void)ex;
            return;
        }
    }

    // -------------------------------------------------------------------
    // Phase 3: Update only EXT1-using ADN records with the real EXT1 pointer.
    // -------------------------------------------------------------------
    if (chains_written > 0)
    {
        (void)selectEfWithFallback(ef_type, /*return_fci=*/false);

        for (uint16_t slot_index = 1;
             slot_index <= file_props.number_of_records;
             ++slot_index)
        {
            const std::size_t entry_index = static_cast<std::size_t>(slot_index - 1);
            if (entry_index >= entries.size()) continue;
            if (slot_infos[entry_index].adn_outcome != SlotOutcome::Ext1) continue;
            filesystem_.updateRecord(slot_index, encoded[entry_index], file_props.number_of_records);
        }
    }
}

} // namespace simcm
