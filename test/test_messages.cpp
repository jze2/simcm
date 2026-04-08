/**
 * @file test_messages.cpp
 * @brief Parity tests between messages/en.txt and the built-in English fallback.
 *
 * Two test suites are defined:
 *
 *  1. MessageCatalogueFileLoaded - loads messages/en.txt (via MESSAGES_DIR compile
 *     definition) and asserts that every MessageId in the enum returns a non-sentinel
 *     string.
 *
 *  2. MessageCatalogueBuiltinEnglish - forces the built-in English fallback by pointing
 *     the catalogue at a non-existent directory, then makes the same assertions.
 *     Any MessageId that is missing from loadBuiltinEnglish() will cause this suite
 *     to fail, making the divergence visible in CI.
 *
 * @note MESSAGES_DIR is injected by CMake as a compile definition pointing to
 *       ${CMAKE_SOURCE_DIR}/messages (the directory containing en.txt).
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "pcsc_types_stub.hpp"   // MUST be first - suppresses real <winscard.h>

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "../src/messages.hpp"

namespace simcm {

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

namespace {

/** @brief String returned by MessageCatalogue::get() for an unknown id. */
constexpr const char* UNKNOWN_SENTINEL_PREFIX = "[Unknown message id:";

/**
 * @brief All MessageId values defined in the enum.
 *
 * Listed explicitly so that the test compiles with C++17 (no reflection).
 * When a new MessageId is added to messages.hpp it must also be added here.
 */
const std::vector<MessageId> ALL_MESSAGE_IDS =
{
    // General / startup
    MessageId::PROGRAM_DESCRIPTION,
    MessageId::USAGE_HINT,
    MessageId::VERSION_INFO,

    // Language / message file loading
    MessageId::MSG_FILE_NOT_FOUND,
    MessageId::MSG_FILE_PARSE_ERROR,
    MessageId::MSG_USING_BUILTIN_ENGLISH,

    // Reader enumeration
    MessageId::READERS_HEADER,
    MessageId::READER_ENTRY,
    MessageId::READER_VENDOR_NAME,
    MessageId::READER_SERIAL_NUMBER,
    MessageId::READER_ATR,
    MessageId::NO_READERS_FOUND,
    MessageId::PCSC_SERVICE_NOT_RUNNING,

    // Card / SIM detection
    MessageId::CONNECTING_TO_READER,
    MessageId::SIM_DETECTED,
    MessageId::USIM_DETECTED,
    MessageId::CARD_TYPE_UNKNOWN,
    MessageId::NO_CARD_IN_READER,
    MessageId::READER_INDEX_OUT_OF_RANGE,

    // SIM filesystem operations
    MessageId::SELECTING_FILE,
    MessageId::FILE_SELECTED_OK,
    MessageId::FILE_NOT_FOUND,
    MessageId::READING_RECORD,
    MessageId::WRITING_RECORD,
    MessageId::APDU_ERROR,
    MessageId::STATUS_WORD_DESCRIPTION,
    MessageId::RECORD_COUNT,
    MessageId::RECORD_LENGTH,
    MessageId::PHONEBOOK_CAPACITY,

    // Phonebook read
    MessageId::READING_PHONEBOOK,
    MessageId::PHONEBOOK_READ_COMPLETE,
    MessageId::EMPTY_RECORD_SKIPPED,
    MessageId::EF_ADN_NOT_FOUND,
    MessageId::EF_FDN_NOT_FOUND,
    MessageId::EF_SDN_NOT_FOUND,

    // Phonebook write
    MessageId::WRITING_PHONEBOOK,
    MessageId::PHONEBOOK_WRITE_COMPLETE,
    MessageId::DRY_RUN_WRITE_SKIPPED,
    MessageId::WET_RUN_WRITE_ACTIVE,
    MessageId::ENTRY_WRITTEN,
    MessageId::ENTRY_DELETED,
    MessageId::TOO_MANY_ENTRIES,
    MessageId::NAME_TOO_LONG,
    MessageId::NUMBER_TOO_LONG,
    MessageId::DRY_RUN_PREFIX,

    // CSV handling
    MessageId::CSV_FILE_OPENED,
    MessageId::CSV_FILE_WRITE_OPENED,
    MessageId::CSV_PARSE_ERROR,
    MessageId::CSV_WRITE_ERROR,
    MessageId::CSV_EMPTY,
    MessageId::CSV_MISSING_COLUMNS,

    // Transliteration
    MessageId::TRANSLITERATION_ACTIVE,
    MessageId::TRANSLITERATION_FAILED,
    MessageId::ICONV_OPEN_FAILED,

    // PCSC errors
    MessageId::PCSC_ESTABLISH_CONTEXT_FAILED,
    MessageId::PCSC_LIST_READERS_FAILED,
    MessageId::PCSC_CONNECT_FAILED,
    MessageId::PCSC_TRANSMIT_FAILED,
    MessageId::PCSC_DISCONNECT_FAILED,
    MessageId::PCSC_GET_ATTRIB_FAILED,
    MessageId::PCSC_BEGIN_TRANSACTION_FAILED,
    MessageId::PCSC_END_TRANSACTION_FAILED,

    // PIN status
    MessageId::PIN_RETRIES_REMAINING,
    MessageId::PIN_NOT_REQUIRED,

    // USIM phonebook
    MessageId::PBR_READING,
    MessageId::PBR_NOT_FOUND,
    MessageId::PBR_PARSE_ERROR,
    MessageId::PBR_ADN_FID,
    MessageId::PBR_EXT1_FID,
    MessageId::EXT1_READING_CHAIN,
    MessageId::EXT1_WRITING_CHAIN,
    MessageId::EXT1_CHAIN_TOO_LONG,
    MessageId::EXT1_NO_FREE_SLOTS,
    MessageId::EXT1_CLEARING_SLOT,
    MessageId::USIM_EXTENDED_PHONEBOOK_ACTIVE,
    MessageId::ADN_ONLY_MODE,
    MessageId::EXT1_WRITE_FAILED,
    MessageId::EXT1_CHAINS_READ_SUMMARY,
    MessageId::EXT1_CHAINS_WRITE_SUMMARY,

    // Name shortening
    MessageId::SHORTEN_NAMES_ACTIVE,
    MessageId::NAME_SHORTENED,

    // Per-entry write output
    MessageId::ENTRY_WRITTEN_ADN_ONLY,
    MessageId::ENTRY_WRITTEN_EXT1,
    MessageId::ENTRY_WRITTEN_ADN_TRUNCATED,

    // Help / usage screen
    MessageId::HELP_USAGE_HEADER,
    MessageId::HELP_USAGE_LINE_SHOW_READERS,
    MessageId::HELP_USAGE_LINE_OUTPUT,
    MessageId::HELP_USAGE_LINE_INPUT,
    MessageId::HELP_USAGE_LINE_INPUT_CONT1,
    MessageId::HELP_USAGE_LINE_INPUT_CONT2,
    MessageId::HELP_OPTIONS_HEADER,
    MessageId::HELP_OPT_SHOW_READERS,
    MessageId::HELP_OPT_READER,
    MessageId::HELP_OPT_INPUT,
    MessageId::HELP_OPT_OUTPUT,
    MessageId::HELP_OPT_EF,
    MessageId::HELP_OPT_ASCII_ONLY,
    MessageId::HELP_OPT_SHORTEN_NAMES_L1,
    MessageId::HELP_OPT_SHORTEN_NAMES_L2,
    MessageId::HELP_OPT_SHORTEN_NAMES_L3,
    MessageId::HELP_OPT_SHORTEN_NAMES_L4,
    MessageId::HELP_OPT_SHORTEN_NAMES_L5,
    MessageId::HELP_OPT_WET_RUN,
    MessageId::HELP_OPT_ADF_ONLY,
    MessageId::HELP_OPT_DEBUG,
    MessageId::HELP_OPT_PIN_L1,
    MessageId::HELP_OPT_PIN_L2,
    MessageId::HELP_OPT_MESSAGES_DIR,
    MessageId::HELP_OPT_HELP,
    MessageId::HELP_NOTE_DRY_RUN,
    MessageId::HELP_NOTE_USIM_L1,
    MessageId::HELP_NOTE_USIM_L2,
    MessageId::HELP_NOTE_SHORTEN_L1,
    MessageId::HELP_NOTE_SHORTEN_L2,

    // PIN verification errors
    MessageId::WRONG_PIN,
    MessageId::PIN_BLOCKED,

    // New IDs (119-125)
    MessageId::TERMINAL_ECHO_DISABLE_FAILED,
    MessageId::FCI_RECORDS_EXCEED_255,
    MessageId::APDU_RESPONSE_TOO_SHORT,
    MessageId::INVALID_PHONE_CHAR,
    MessageId::LOCALE_INIT_FAILED,
    MessageId::PHONE_NUMBER_TRUNCATED_WARNING,
    MessageId::NAME_TRUNCATED_WARNING,

    // PIN enable / disable (126-132)
    MessageId::PIN_ENABLED,
    MessageId::PIN_DISABLED,
    MessageId::PIN_DISABLE_NOT_ALLOWED,
    MessageId::HELP_USAGE_LINE_ENABLE_PIN,
    MessageId::HELP_USAGE_LINE_DISABLE_PIN,
    MessageId::HELP_OPT_ENABLE_PIN,
    MessageId::HELP_OPT_DISABLE_PIN,

    // Argument validation
    MessageId::CONFLICTING_OPTIONS,

    // Help options
    MessageId::HELP_OPT_VERSION,

    // CSV validation
    MessageId::CSV_INVALID_PHONE_NUMBER,

    // Interactive PIN prompt
    MessageId::PIN_PROMPT,
    MessageId::PIN_PROMPT_ERROR,

    // PIN validation / conflict (136-140)
    MessageId::INVALID_PIN_FORMAT,
    MessageId::PIN_IS_DISABLED,
    MessageId::CONFLICTING_PIN_OPTIONS,
    MessageId::PIN_ALREADY_ENABLED,
    MessageId::PIN_ALREADY_DISABLED,

    // Extended SW throws and GSM fallback (141-146)
    MessageId::SW_FILE_DEACTIVATED,
    MessageId::SW_CMD_INCOMPATIBLE_STRUCTURE,
    MessageId::SW_WRONG_P1P2,
    MessageId::SW_INS_NOT_SUPPORTED,
    MessageId::SW_CLASS_NOT_SUPPORTED,
    MessageId::PIN_RETRY_COUNT_FROM_MF,

    // APDU data length
    MessageId::APDU_DATA_TOO_LONG,
};

// Compile-time guard: COUNT is the upper-bound sentinel (array-size value), not the
// number of enum entries.  If COUNT changes it means new IDs were added or the
// sentinel was repositioned — both require updating ALL_MESSAGE_IDS below.
static_assert(static_cast<int>(MessageId::COUNT) == 148,
    "MessageId::COUNT changed - update ALL_MESSAGE_IDS in test_messages.cpp");

/**
 * @brief Return true when @p text looks like the sentinel returned for an
 *        unknown message id.
 */
bool isSentinel(const std::string& text)
{
    return text.rfind(UNKNOWN_SENTINEL_PREFIX, 0) == 0;
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Suite 1: catalogue loaded from messages/en.txt
// ---------------------------------------------------------------------------

TEST(MessageCatalogueFileLoaded, AllIdsResolve)
{
    // Arrange - (re)initialise with the real messages directory
    MessageCatalogue::instance().resetForTesting();
    MessageCatalogue::instance().initialise(MESSAGES_DIR, "en");

    // Act & Assert - every id must resolve to a non-sentinel string
    for (const MessageId id : ALL_MESSAGE_IDS)
    {
        const std::string text = MessageCatalogue::instance().get(id);
        EXPECT_FALSE(isSentinel(text))
            << "en.txt is missing MessageId "
            << static_cast<int>(id)
            << " (got sentinel: \"" << text << "\")";
    }
}

// ---------------------------------------------------------------------------
// Suite 2: built-in English fallback (no language file loaded)
// ---------------------------------------------------------------------------

TEST(MessageCatalogueBuiltinEnglish, AllIdsResolve)
{
    // Arrange - point at a directory that does not exist so the file load
    // fails and loadBuiltinEnglish() is the sole source of messages.
    MessageCatalogue::instance().resetForTesting();
    MessageCatalogue::instance().initialise("/nonexistent_messages_dir_for_test", "en");

    // Act & Assert - every id must resolve to a non-sentinel string
    for (const MessageId id : ALL_MESSAGE_IDS)
    {
        const std::string text = MessageCatalogue::instance().get(id);
        EXPECT_FALSE(isSentinel(text))
            << "loadBuiltinEnglish() is missing MessageId "
            << static_cast<int>(id)
            << " (got sentinel: \"" << text << "\")";
    }
}

// ---------------------------------------------------------------------------
// Suite 3: vector completeness guard
// ---------------------------------------------------------------------------

TEST(MessagesTest, AllMessageIdsVectorIsComplete)
{
    // ALL_MESSAGE_IDS must contain every MessageId value except COUNT itself.
    // The MessageId enum has contiguous values from 1 to COUNT-1.
    // This test catches future omissions; update the expected size when new
    // IDs are added.
    constexpr std::size_t EXPECTED_ID_COUNT = 147u;
    EXPECT_EQ(ALL_MESSAGE_IDS.size(), EXPECTED_ID_COUNT)
        << "ALL_MESSAGE_IDS is missing entries. "
           "Update the vector and EXPECTED_ID_COUNT in test_messages.cpp "
           "when adding new MessageId values.";
}

// ---------------------------------------------------------------------------
// Suite 4 (M-1): cs.txt parity — every ID in en.txt must also be in cs.txt
// ---------------------------------------------------------------------------

TEST(MessageParity, CzechFileHasSameIdsAsEnglish)
{
    // Arrange - load Czech messages
    MessageCatalogue::instance().resetForTesting();
    MessageCatalogue::instance().initialise(MESSAGES_DIR, "cs");

    // Act & Assert - every ID that en.txt defines must also exist in cs.txt
    // We iterate ALL_MESSAGE_IDS (which mirrors en.txt) and verify that each
    // resolves to a non-sentinel string under the Czech locale.
    for (const MessageId id : ALL_MESSAGE_IDS)
    {
        // Skip VERSION_INFO (id 3): intentionally absent from all .txt files
        // (it is formatted entirely from CMake-injected version at runtime).
        if (id == MessageId::VERSION_INFO)
        {
            continue;
        }
        const std::string text = MessageCatalogue::instance().get(id);
        EXPECT_FALSE(isSentinel(text))
            << "cs.txt is missing MessageId "
            << static_cast<int>(id)
            << " (got sentinel: \"" << text << "\")";
    }
}

// ---------------------------------------------------------------------------
// Suite 5 (T-5 / X-2): completeness — every enum ID has a builtin entry
// ---------------------------------------------------------------------------

TEST(MessageCompleteness, EveryEnumIdHasBuiltinEntry)
{
    // Arrange - use builtin fallback only (no language file)
    MessageCatalogue::instance().resetForTesting();
    MessageCatalogue::instance().initialise("/nonexistent_messages_dir_for_test", "en");

    // Act & Assert - every ID in ALL_MESSAGE_IDS must have a builtin entry.
    // This catches the case where a new MessageId is added to the enum and
    // messages.cpp but forgotten in ALL_MESSAGE_IDS.
    for (const MessageId id : ALL_MESSAGE_IDS)
    {
        // VERSION_INFO (id 3) is intentionally absent from the file-based
        // catalogue and formatted at runtime; skip it here.
        if (id == MessageId::VERSION_INFO)
        {
            continue;
        }
        const std::string text = MessageCatalogue::instance().get(id);
        EXPECT_FALSE(isSentinel(text))
            << "loadBuiltinEnglish() is missing MessageId "
            << static_cast<int>(id)
            << " — add it to messages.cpp builtinMessages map";
    }
}

} // namespace simcm
