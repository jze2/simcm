/**
 * @file messages.cpp
 * @brief Implementation of the internationalised message catalogue.
 */

#include "messages.hpp"
#include "version.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace simcm {

// ---------------------------------------------------------------------------
// Singleton accessor
// ---------------------------------------------------------------------------

MessageCatalogue& MessageCatalogue::instance()
{
    static MessageCatalogue catalogue_instance;
    return catalogue_instance;
}

// ---------------------------------------------------------------------------
// Initialisation
// ---------------------------------------------------------------------------

void MessageCatalogue::initialise(const std::string& messages_directory,
                                  const std::string& lang_override)
{
    // Capture arguments for use inside the call_once lambda.
    // std::call_once ensures this body executes exactly once even if
    // initialise() is called concurrently from multiple threads.
    std::call_once(init_flag_, [&]
    {
        // Determine which language to use
        std::string language_code;
        if (!lang_override.empty())
        {
            language_code = lang_override;
        }
        else
        {
            const char* const lang_env = std::getenv("LANG");
            if (lang_env != nullptr && lang_env[0] != '\0')
            {
                language_code = extractLanguageCode(std::string(lang_env));
            }
            else
            {
                language_code = "en";
            }
        }

        // Always load English built-ins first so every id has a fallback value
        loadBuiltinEnglish();

        // Attempt to load the requested language file
        const std::string message_file_path =
            messages_directory + "/" + language_code + ".txt";

        if (!loadFromFile(message_file_path))
        {
            if (language_code != "en")
            {
                // Warn on stderr - we cannot use the catalogue itself here
                std::cerr << "[simcm] Warning: message file not found: "
                          << message_file_path
                          << " - falling back to built-in English.\n";
            }
        }

        // Re-apply the macro-built VERSION_INFO after file loading so that an
        // external message file cannot override it with a stale hardcoded string.
        // The version is always derived from SIMCM_VERSION (set by CMake).
        message_table_[static_cast<int>(MessageId::VERSION_INFO)] =
            std::string("simcm version ") + SIMCM_VERSION;
    });
}

// ---------------------------------------------------------------------------
// Message retrieval
// ---------------------------------------------------------------------------

std::string MessageCatalogue::get(MessageId id) const
{
    // Lazy initialisation: if the catalogue has never been explicitly
    // initialised (e.g. in unit tests that do not call initialise()),
    // load the built-in English fallback so every id resolves correctly.
    // std::call_once guarantees thread-safe single execution even when
    // multiple threads call get() concurrently before initialise() is called.
    std::call_once(init_flag_, [this]
    {
        loadBuiltinEnglish();
    });

    const auto iterator = message_table_.find(static_cast<int>(id));
    if (iterator == message_table_.end())
    {
        return "[Unknown message id: " + std::to_string(static_cast<int>(id)) + "]";
    }
    return iterator->second;
}

// ---------------------------------------------------------------------------
// File loading
// ---------------------------------------------------------------------------

bool MessageCatalogue::loadFromFile(const std::string& file_path)
{
    std::ifstream file_stream(file_path);
    if (!file_stream.is_open())
    {
        return false;
    }

    std::string line;
    int line_number = 0;
    while (std::getline(file_stream, line))
    {
        ++line_number;

        // Strip Windows-style carriage return
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }

        // Skip blank lines and comment lines
        if (line.empty() || line[0] == '#')
        {
            continue;
        }

        // Format: <integer> = <message text>
        const std::string::size_type equals_position = line.find('=');
        if (equals_position == std::string::npos)
        {
            std::cerr << "[simcm] Warning: malformed message line "
                      << line_number << " in " << file_path << "\n";
            continue;
        }

        const std::string id_string = line.substr(0, equals_position);
        // Trim whitespace from id part
        std::string trimmed_id = id_string;
        trimmed_id.erase(0, trimmed_id.find_first_not_of(" \t"));
        trimmed_id.erase(trimmed_id.find_last_not_of(" \t") + 1);

        int message_id = 0;
        try
        {
            message_id = std::stoi(trimmed_id);
        }
        catch (const std::exception&)
        {
            std::cerr << "[simcm] Warning: non-numeric id at line "
                      << line_number << " in " << file_path << "\n";
            continue;
        }

        // Extract the value part (everything after the first '='), trim leading space
        std::string message_text = line.substr(equals_position + 1);
        if (!message_text.empty() && message_text[0] == ' ')
        {
            message_text.erase(0, 1);
        }

        message_table_[message_id] = message_text;
    }

    return true;
}

// ---------------------------------------------------------------------------
// Built-in English fallback
// ---------------------------------------------------------------------------
// NOTE: Debug-level diagnostic messages (e.g. the warnings printed by
// loadLanguageFile() via std::cerr) are intentionally written in English
// and are NOT routed through the message catalogue.  These messages are
// targeted at developers and packagers, not end-users, so localising them
// would add noise without benefit.
// ---------------------------------------------------------------------------

void MessageCatalogue::loadBuiltinEnglish() const
{
    using M = MessageId;
    auto& t = message_table_;

    // General
    t[static_cast<int>(M::PROGRAM_DESCRIPTION)]           = "simcm - SIM card contact manager";
    t[static_cast<int>(M::USAGE_HINT)]                    = "Run with --help for usage information.";
    t[static_cast<int>(M::VERSION_INFO)]                  = "simcm version " SIMCM_VERSION;

    // Message file
    t[static_cast<int>(M::MSG_FILE_NOT_FOUND)]            = "Message file not found: %s";
    t[static_cast<int>(M::MSG_FILE_PARSE_ERROR)]          = "Error parsing message file: %s";
    t[static_cast<int>(M::MSG_USING_BUILTIN_ENGLISH)]     = "Using built-in English messages.";

    // Readers
    t[static_cast<int>(M::READERS_HEADER)]                = "Available PC/SC readers:";
    t[static_cast<int>(M::READER_ENTRY)]                  = "  [%d] %s";
    t[static_cast<int>(M::READER_VENDOR_NAME)]            = "      Vendor  : %s";
    t[static_cast<int>(M::READER_SERIAL_NUMBER)]          = "      Serial  : %s";
    t[static_cast<int>(M::READER_ATR)]                    = "      ATR     : %s";
    t[static_cast<int>(M::NO_READERS_FOUND)]              = "No PC/SC readers found.";
    t[static_cast<int>(M::PCSC_SERVICE_NOT_RUNNING)]      = "PC/SC service (pcscd) is not running.";

    // Card detection
    t[static_cast<int>(M::CONNECTING_TO_READER)]          = "Connecting to reader: %s";
    t[static_cast<int>(M::SIM_DETECTED)]                  = "SIM card (GSM/2G) detected.";
    t[static_cast<int>(M::USIM_DETECTED)]                 = "USIM card (3G/4G/5G) detected.";
    t[static_cast<int>(M::CARD_TYPE_UNKNOWN)]             = "Card type unknown - treating as SIM.";
    t[static_cast<int>(M::NO_CARD_IN_READER)]             = "No card inserted in reader %d.";
    t[static_cast<int>(M::READER_INDEX_OUT_OF_RANGE)]     = "Reader index %d is out of range (0-%d available).";

    // Filesystem
    t[static_cast<int>(M::SELECTING_FILE)]                = "Selecting file: %s";
    t[static_cast<int>(M::FILE_SELECTED_OK)]              = "File selected successfully.";
    t[static_cast<int>(M::FILE_NOT_FOUND)]                = "File not found on SIM: %s";
    t[static_cast<int>(M::READING_RECORD)]                = "Reading record %d of %d...";
    t[static_cast<int>(M::WRITING_RECORD)]                = "Writing record %d of %d...";
    t[static_cast<int>(M::APDU_ERROR)]                    = "APDU error: SW1=%02X SW2=%02X (%s)";
    t[static_cast<int>(M::STATUS_WORD_DESCRIPTION)]       = "Status word 0x%04X: %s";
    t[static_cast<int>(M::RECORD_COUNT)]                  = "Number of records: %d";
    t[static_cast<int>(M::RECORD_LENGTH)]                 = "Record length: %d bytes";
    t[static_cast<int>(M::PHONEBOOK_CAPACITY)]            = "Phonebook capacity: %d/%d slots used  (max name: %d chars, max number: %d digits)";

    // Phonebook read
    t[static_cast<int>(M::READING_PHONEBOOK)]             = "Reading phonebook from SIM...";
    t[static_cast<int>(M::PHONEBOOK_READ_COMPLETE)]       = "Phonebook read complete: %d entries.";
    t[static_cast<int>(M::EMPTY_RECORD_SKIPPED)]          = "Record %d is empty - skipped.";
    t[static_cast<int>(M::EF_ADN_NOT_FOUND)]              = "EF_ADN (Abbreviated Dialling Numbers) not found.";
    t[static_cast<int>(M::EF_FDN_NOT_FOUND)]              = "EF_FDN (Fixed Dialling Numbers) not found.";
    t[static_cast<int>(M::EF_SDN_NOT_FOUND)]              = "EF_SDN (Service Dialling Numbers) not found.";

    // Phonebook write
    t[static_cast<int>(M::WRITING_PHONEBOOK)]             = "Writing phonebook to SIM...";
    t[static_cast<int>(M::PHONEBOOK_WRITE_COMPLETE)]      = "Phonebook write complete: %d entries written.";
    t[static_cast<int>(M::DRY_RUN_WRITE_SKIPPED)]         = "[DRY-RUN] Write skipped - no changes made to SIM.";
    t[static_cast<int>(M::WET_RUN_WRITE_ACTIVE)]          = "WET-RUN mode: actual write operations will be performed.";
    t[static_cast<int>(M::ENTRY_WRITTEN)]                 = "  Written  [%d]: %s <%s>";
    t[static_cast<int>(M::ENTRY_DELETED)]                 = "  Deleted  [%d]: (empty)";
    t[static_cast<int>(M::TOO_MANY_ENTRIES)]              = "CSV has %d entries but SIM supports only %d records.";
    t[static_cast<int>(M::NAME_TOO_LONG)]                 = "Entry %d: name '%s' is too long (%d chars max) - truncated.";
    t[static_cast<int>(M::NUMBER_TOO_LONG)]               = "Entry %d: number '%s' is too long (%d digits max) - truncated.";
    t[static_cast<int>(M::DRY_RUN_PREFIX)]                = "[DRY-RUN] ";

    // CSV
    t[static_cast<int>(M::CSV_FILE_OPENED)]               = "CSV input file opened: %s";
    t[static_cast<int>(M::CSV_FILE_WRITE_OPENED)]         = "CSV output file opened: %s";
    t[static_cast<int>(M::CSV_PARSE_ERROR)]               = "CSV parse error: %s";
    t[static_cast<int>(M::CSV_WRITE_ERROR)]               = "CSV write error: %s";
    t[static_cast<int>(M::CSV_EMPTY)]                     = "CSV file contains no data rows.";
    t[static_cast<int>(M::CSV_MISSING_COLUMNS)]           = "CSV file '%s' is missing required columns 'surname', 'given_names', and/or 'number'.";

    // Transliteration
    t[static_cast<int>(M::TRANSLITERATION_ACTIVE)]        = "ASCII-only mode: transliterating non-ASCII characters.";
    t[static_cast<int>(M::TRANSLITERATION_FAILED)]        = "Transliteration failed for string: %s";
    t[static_cast<int>(M::ICONV_OPEN_FAILED)]             = "iconv_open() failed for conversion %s -> %s: %s";

    // PCSC errors
    t[static_cast<int>(M::PCSC_ESTABLISH_CONTEXT_FAILED)] = "SCardEstablishContext failed: %s (0x%08X)";
    t[static_cast<int>(M::PCSC_LIST_READERS_FAILED)]      = "SCardListReaders failed: %s (0x%08X)";
    t[static_cast<int>(M::PCSC_CONNECT_FAILED)]           = "SCardConnect failed: %s (0x%08X)";
    t[static_cast<int>(M::PCSC_TRANSMIT_FAILED)]          = "SCardTransmit failed: %s (0x%08X)";
    t[static_cast<int>(M::PCSC_DISCONNECT_FAILED)]        = "SCardDisconnect failed: %s (0x%08X)";
    t[static_cast<int>(M::PCSC_GET_ATTRIB_FAILED)]        = "SCardGetAttrib failed: %s (0x%08X)";
    t[static_cast<int>(M::PCSC_BEGIN_TRANSACTION_FAILED)] = "SCardBeginTransaction failed: %s (0x%08X)";
    t[static_cast<int>(M::PCSC_END_TRANSACTION_FAILED)]   = "SCardEndTransaction failed: %s (0x%08X)";

    // PIN status
    t[static_cast<int>(M::PIN_RETRIES_REMAINING)]         = "PIN1 retries remaining: %d";
    t[static_cast<int>(M::PIN_NOT_REQUIRED)]              = "PIN1 is not required.";

    // USIM phonebook (EF_PBR / EF_EXT1)
    t[static_cast<int>(M::PBR_READING)]                   = "Reading EF_PBR (USIM phonebook reference)...";
    t[static_cast<int>(M::PBR_NOT_FOUND)]                 = "EF_PBR not found - using classic EF_ADN path.";
    t[static_cast<int>(M::PBR_PARSE_ERROR)]               = "EF_PBR parse error: %s";
    t[static_cast<int>(M::PBR_ADN_FID)]                   = "EF_PBR: EF_ADN file identifier = 0x%04X";
    t[static_cast<int>(M::PBR_EXT1_FID)]                  = "EF_PBR: EF_EXT1 file identifier = 0x%04X";
    t[static_cast<int>(M::EXT1_READING_CHAIN)]            = "Following EF_EXT1 name extension chain from record %d...";
    t[static_cast<int>(M::EXT1_WRITING_CHAIN)]            = "Writing EF_EXT1 name extension: record %d (%d bytes), next=%d";
    t[static_cast<int>(M::EXT1_CHAIN_TOO_LONG)]           = "Name too long for EF_EXT1 chain (max %d chars) - truncated.";
    t[static_cast<int>(M::EXT1_NO_FREE_SLOTS)]            = "EF_EXT1: no free slots (checked %d slots).";
    t[static_cast<int>(M::EXT1_CLEARING_SLOT)]            = "Clearing %d EF_EXT1 slot(s)...";
    t[static_cast<int>(M::USIM_EXTENDED_PHONEBOOK_ACTIVE)]= "USIM extended phonebook active (EF_PBR + EF_EXT1 name extensions).";
    t[static_cast<int>(M::ADN_ONLY_MODE)]                 = "ADN-only mode: EF_PBR/EF_EXT1 extensions disabled.";
    t[static_cast<int>(M::EXT1_WRITE_FAILED)]             = "EF_EXT1 write failed - continuing with ADN only.";
    t[static_cast<int>(M::EXT1_CHAINS_READ_SUMMARY)]      = "Followed EF_EXT1 name extension chains for %d entries.";
    t[static_cast<int>(M::EXT1_CHAINS_WRITE_SUMMARY)]     = "Wrote EF_EXT1 name extension chains for %d entries.";

    // Name shortening
    t[static_cast<int>(M::SHORTEN_NAMES_ACTIVE)]          = "Name shortening active: names will be truncated to %d characters.";
    t[static_cast<int>(M::NAME_SHORTENED)]                 = "  Entry %d: name shortened: '%s' -> '%s'";

    // Dry-run per-entry write output
    t[static_cast<int>(M::ENTRY_WRITTEN_ADN_ONLY)]        = "  Written  [%d]: '%s' <%s>  (ADN)";
    t[static_cast<int>(M::ENTRY_WRITTEN_EXT1)]            = "  Written  [%d]: '%s' <%s>  (ADN: '%s' + EXT1: '%s')";
    t[static_cast<int>(M::ENTRY_WRITTEN_ADN_TRUNCATED)]   = "  Written  [%d]: '%s' <%s>  (ADN, name truncated - no EXT1 slots)";

    // Help / usage screen
    t[static_cast<int>(M::HELP_USAGE_HEADER)]             = "Usage:";
    t[static_cast<int>(M::HELP_USAGE_LINE_SHOW_READERS)]  = "  simcm --show-readers";
    t[static_cast<int>(M::HELP_USAGE_LINE_OUTPUT)]        = "  simcm --output <csv_file|-> [--reader <idx>] [--ef ADN|FDN|SDN]";
    t[static_cast<int>(M::HELP_USAGE_LINE_INPUT)]         = "  simcm --input  <csv_file>   [--reader <idx>] [--ef ADN|FDN|SDN]";
    t[static_cast<int>(M::HELP_USAGE_LINE_INPUT_CONT1)]   = "                              [--ascii-only] [--shorten-names <N>]";
    t[static_cast<int>(M::HELP_USAGE_LINE_INPUT_CONT2)]   = "                              [--wet-run]";
    t[static_cast<int>(M::HELP_OPTIONS_HEADER)]           = "Options:";
    t[static_cast<int>(M::HELP_OPT_SHOW_READERS)]         = "  --show-readers          List all available PC/SC readers with details.";
    t[static_cast<int>(M::HELP_OPT_READER)]               = "  --reader <idx>          Use reader at zero-based index (default: 0).";
    t[static_cast<int>(M::HELP_OPT_INPUT)]                = "  --input  <file>         Read from CSV and write to SIM.";
    t[static_cast<int>(M::HELP_OPT_OUTPUT)]               = "  --output <file|->       Read from SIM and write to CSV (- = stdout).";
    t[static_cast<int>(M::HELP_OPT_EF)]                   = "  --ef <ADN|FDN|SDN>      Select phonebook EF (default: ADN).";
    t[static_cast<int>(M::HELP_OPT_ASCII_ONLY)]           = "  --ascii-only            Transliterate non-ASCII names before writing.";
    t[static_cast<int>(M::HELP_OPT_SHORTEN_NAMES_L1)]     = "  --shorten-names <N>     Shorten names to at most N characters before";
    t[static_cast<int>(M::HELP_OPT_SHORTEN_NAMES_L2)]     = "                          writing.  Uses 'surname' and 'given_names' CSV columns.";
    t[static_cast<int>(M::HELP_OPT_SHORTEN_NAMES_L3)]     = "                          N=1: take 1 char from surname.  N>=2: surname";
    t[static_cast<int>(M::HELP_OPT_SHORTEN_NAMES_L4)]     = "                          takes up to N-1 chars; given names (joined,";
    t[static_cast<int>(M::HELP_OPT_SHORTEN_NAMES_L5)]     = "                          no spaces) fill the rest.";
    t[static_cast<int>(M::HELP_OPT_WET_RUN)]              = "  --wet-run               Actually write to SIM (default: dry-run).";
    t[static_cast<int>(M::HELP_OPT_ADF_ONLY)]             = "  --adf-only              Disable EF_PBR/EF_EXT1 extensions (plain EF_ADN only).";
    t[static_cast<int>(M::HELP_OPT_DEBUG)]                = "  --debug                 Print raw APDU hex traces to stderr.";
    t[static_cast<int>(M::HELP_OPT_PIN_L1)]               = "  --pin <code>            Verify PIN1 before accessing the phonebook.";
    t[static_cast<int>(M::HELP_OPT_PIN_L2)]               = "                          Omit if the card does not require a PIN.";
    t[static_cast<int>(M::HELP_OPT_MESSAGES_DIR)]         = "  --messages-dir <path>   Override message files directory.";
    t[static_cast<int>(M::HELP_OPT_HELP)]                 = "  --help, -h              Show this help screen.";
    t[static_cast<int>(M::HELP_NOTE_DRY_RUN)]             = "Note: Without --wet-run the write operation is a DRY RUN (no SIM changes).";
    t[static_cast<int>(M::HELP_NOTE_USIM_L1)]             = "Note: On USIM cards EF_PBR/EF_EXT1 extensions are used automatically for";
    t[static_cast<int>(M::HELP_NOTE_USIM_L2)]             = "      longer names.  Use --adf-only to disable this behaviour.";
    t[static_cast<int>(M::HELP_NOTE_SHORTEN_L1)]          = "Note: --shorten-names applies before any encoding; the shortened name is";
    t[static_cast<int>(M::HELP_NOTE_SHORTEN_L2)]          = "      what gets written to both EF_ADN and (if applicable) EF_EXT1.";

    // PIN verification errors
    t[static_cast<int>(M::WRONG_PIN)]                     = "Wrong PIN, %d retries remaining";
    t[static_cast<int>(M::PIN_BLOCKED)]                   = "PIN blocked";

    // Interactive PIN prompt
    t[static_cast<int>(M::PIN_PROMPT)]                    = "Enter PIN1: ";
    t[static_cast<int>(M::PIN_PROMPT_ERROR)]              = "Failed to read PIN from terminal.";

    // Terminal / PIN input errors
    t[static_cast<int>(M::TERMINAL_ECHO_DISABLE_FAILED)]  = "Failed to disable terminal echo: %s";

    // SIM filesystem parse errors
    t[static_cast<int>(M::FCI_RECORDS_EXCEED_255)]        = "FCI parse error: derived number_of_records exceeds 255";
    t[static_cast<int>(M::APDU_RESPONSE_TOO_SHORT)]       = "APDU response too short (< 2 bytes)";

    // BCD encoding errors
    t[static_cast<int>(M::INVALID_PHONE_CHAR)]            = "Invalid character '%c' in phone number";

    // Transliteration / locale errors
    t[static_cast<int>(M::LOCALE_INIT_FAILED)]            = "Warning: setlocale() failed - transliteration may not work correctly.";

    // Phonebook write warnings
    t[static_cast<int>(M::PHONE_NUMBER_TRUNCATED_WARNING)] = "Warning: phone number '%s' was truncated to '%s' (exceeds BCD capacity).";
    t[static_cast<int>(M::NAME_TRUNCATED_WARNING)]         = "Warning: name '%s' was truncated to '%s' (exceeds ADN alpha field capacity).";

    // PIN enable / disable
    t[static_cast<int>(M::PIN_ENABLED)]                    = "PIN1 enabled successfully.";
    t[static_cast<int>(M::PIN_DISABLED)]                   = "PIN1 disabled successfully.";
    t[static_cast<int>(M::PIN_DISABLE_NOT_ALLOWED)]        = "PIN1 disable is not allowed on this card (SW 6985).";
    t[static_cast<int>(M::HELP_USAGE_LINE_ENABLE_PIN)]     = "  simcm --enable-pin  [--reader <idx>] [--pin <code>]";
    t[static_cast<int>(M::HELP_USAGE_LINE_DISABLE_PIN)]    = "  simcm --disable-pin [--reader <idx>] [--pin <code>]";
    t[static_cast<int>(M::HELP_OPT_ENABLE_PIN)]            = "  --enable-pin            Enable PIN1 verification requirement.";
    t[static_cast<int>(M::HELP_OPT_DISABLE_PIN)]           = "  --disable-pin           Disable PIN1 verification requirement.";

    // Argument validation
    t[static_cast<int>(M::CONFLICTING_OPTIONS)]            = "Error: %s and %s cannot be used together.";

    // Help options
    t[static_cast<int>(M::HELP_OPT_VERSION)]               = "  --version, -V           Print version information and exit.";

    // CSV validation
    t[static_cast<int>(M::CSV_INVALID_PHONE_NUMBER)]       = "Error: row %d: invalid phone number '%s' (allowed: digits, +, *, #).";

    // PIN format / state errors
    t[static_cast<int>(M::INVALID_PIN_FORMAT)]             = "PIN must be 4-8 digits (0-9 only)";
    t[static_cast<int>(M::PIN_IS_DISABLED)]                = "PIN verification is disabled on this card";
    t[static_cast<int>(M::CONFLICTING_PIN_OPTIONS)]        = "Error: --enable-pin and --disable-pin cannot be used together.";
    t[static_cast<int>(M::PIN_ALREADY_ENABLED)]            = "PIN is already enabled";
    t[static_cast<int>(M::PIN_ALREADY_DISABLED)]           = "PIN is already disabled";

    // Status word errors (actionable SW codes — §3.9)
    t[static_cast<int>(M::SW_FILE_DEACTIVATED)]            = "File is deactivated (SW 6283)";
    t[static_cast<int>(M::SW_CMD_INCOMPATIBLE_STRUCTURE)]  = "Command incompatible with file structure (SW 6981)";
    t[static_cast<int>(M::SW_WRONG_P1P2)]                  = "Wrong P1/P2 parameters (SW 6B00)";
    t[static_cast<int>(M::SW_INS_NOT_SUPPORTED)]           = "Instruction not supported (SW 6D00)";
    t[static_cast<int>(M::SW_CLASS_NOT_SUPPORTED)]         = "Class not supported — check CLA byte (SW 6E00)";

    // PIN retry count fallback (§3.8.1)
    t[static_cast<int>(M::PIN_RETRY_COUNT_FROM_MF)]        = "GSM SIM: reading CHV1 retry count from SELECT MF response (fallback).";

    // APDU data length
    t[static_cast<int>(M::APDU_DATA_TOO_LONG)]             = "APDU data too long: Lc field overflows uint8_t (max 255 bytes, got %d)";
}

// ---------------------------------------------------------------------------
// Language code extraction
// ---------------------------------------------------------------------------

std::string MessageCatalogue::extractLanguageCode(const std::string& lang_string)
{
    // LANG is typically of the form "en_GB.UTF-8" or just "en"
    // We want the first two characters (ISO 639-1 code)
    if (lang_string.size() >= 2)
    {
        return lang_string.substr(0, 2);
    }
    return "en";
}

// ---------------------------------------------------------------------------
// Test support
// ---------------------------------------------------------------------------

#ifdef SIMCM_TEST_BUILD

void MessageCatalogue::resetForTesting()
{
    message_table_.clear();
    // std::once_flag has no reset method.  Destroy the old flag in-place and
    // construct a fresh one so that std::call_once will fire again on the
    // next initialise() or get() call.
    init_flag_.~once_flag();
    new (&init_flag_) std::once_flag();
}

#endif // SIMCM_TEST_BUILD

} // namespace simcm
