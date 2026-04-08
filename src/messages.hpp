/**
 * @file messages.hpp
 * @brief Internationalised message subsystem for simcm.
 *
 * All user-visible strings (errors and informational messages) are identified
 * by a numeric MessageId constant and loaded at runtime from a language-specific
 * text file (e.g. @c messages/en.txt or @c messages/cs.txt).  The language is
 * selected from the @c LANG environment variable.  If the requested language
 * file is absent the English built-in strings are used and a warning is printed
 * to stderr.
 *
 * Message file format:
 * @code
 * # comment line
 * 1 = First message text
 * 2 = Second message text %s with printf-style placeholders
 * @endcode
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

#include <cstddef>
#include <iostream>
#include <mutex>
#include <string>
#include <type_traits>
#include <unordered_map>

namespace simcm {

/**
 * @brief Enumeration of every user-visible message used by simcm.
 *
 * Add a new constant here when adding a new message.  Keep the values
 * contiguous and update both language files accordingly.
 */
enum class MessageId : int
{
    // -----------------------------------------------------------------------
    // General / startup
    // -----------------------------------------------------------------------
    PROGRAM_DESCRIPTION             = 1,
    USAGE_HINT                      = 2,
    VERSION_INFO                    = 3,

    // -----------------------------------------------------------------------
    // Language / message file loading
    // -----------------------------------------------------------------------
    MSG_FILE_NOT_FOUND              = 4,
    MSG_FILE_PARSE_ERROR            = 5,
    MSG_USING_BUILTIN_ENGLISH       = 6,

    // -----------------------------------------------------------------------
    // Reader enumeration
    // -----------------------------------------------------------------------
    READERS_HEADER                  = 7,
    READER_ENTRY                    = 8,
    READER_VENDOR_NAME              = 9,
    READER_SERIAL_NUMBER            = 10,
    READER_ATR                      = 11,
    NO_READERS_FOUND                = 12,
    PCSC_SERVICE_NOT_RUNNING        = 13,

    // -----------------------------------------------------------------------
    // Card / SIM detection
    // -----------------------------------------------------------------------
    CONNECTING_TO_READER            = 14,
    SIM_DETECTED                    = 15,
    USIM_DETECTED                   = 16,
    CARD_TYPE_UNKNOWN               = 17,
    NO_CARD_IN_READER               = 18,
    READER_INDEX_OUT_OF_RANGE       = 19,

    // -----------------------------------------------------------------------
    // SIM filesystem operations
    // -----------------------------------------------------------------------
    SELECTING_FILE                  = 20,
    FILE_SELECTED_OK                = 21,
    FILE_NOT_FOUND                  = 22,
    READING_RECORD                  = 23,
    WRITING_RECORD                  = 24,
    APDU_ERROR                      = 25,
    STATUS_WORD_DESCRIPTION         = 26,
    RECORD_COUNT                    = 27,
    RECORD_LENGTH                   = 28,
    PHONEBOOK_CAPACITY              = 29,

    // -----------------------------------------------------------------------
    // Phonebook read
    // -----------------------------------------------------------------------
    READING_PHONEBOOK               = 30,
    PHONEBOOK_READ_COMPLETE         = 31,
    EMPTY_RECORD_SKIPPED            = 32,
    EF_ADN_NOT_FOUND                = 33,
    EF_FDN_NOT_FOUND                = 34,
    EF_SDN_NOT_FOUND                = 35,

    // -----------------------------------------------------------------------
    // Phonebook write
    // -----------------------------------------------------------------------
    WRITING_PHONEBOOK               = 36,
    PHONEBOOK_WRITE_COMPLETE        = 37,
    DRY_RUN_WRITE_SKIPPED           = 38,
    WET_RUN_WRITE_ACTIVE            = 39,
    ENTRY_WRITTEN                   = 40,
    ENTRY_DELETED                   = 41,
    TOO_MANY_ENTRIES                = 42,
    NAME_TOO_LONG                   = 43,
    NUMBER_TOO_LONG                 = 44,
    DRY_RUN_PREFIX                  = 45,

    // -----------------------------------------------------------------------
    // CSV handling
    // -----------------------------------------------------------------------
    CSV_FILE_OPENED                 = 46,
    CSV_FILE_WRITE_OPENED           = 47,
    CSV_PARSE_ERROR                 = 48,
    CSV_WRITE_ERROR                 = 49,
    CSV_EMPTY                       = 50,
    CSV_MISSING_COLUMNS             = 51,

    // -----------------------------------------------------------------------
    // Transliteration
    // -----------------------------------------------------------------------
    TRANSLITERATION_ACTIVE          = 52,
    TRANSLITERATION_FAILED          = 53,
    ICONV_OPEN_FAILED               = 54,

    // -----------------------------------------------------------------------
    // PCSC errors
    // -----------------------------------------------------------------------
    PCSC_ESTABLISH_CONTEXT_FAILED   = 55,
    PCSC_LIST_READERS_FAILED        = 56,
    PCSC_CONNECT_FAILED             = 57,
    PCSC_TRANSMIT_FAILED            = 58,
    PCSC_DISCONNECT_FAILED          = 59,
    PCSC_GET_ATTRIB_FAILED          = 60,
    PCSC_BEGIN_TRANSACTION_FAILED   = 61,
    PCSC_END_TRANSACTION_FAILED     = 62,

    // -----------------------------------------------------------------------
    // PIN status
    // -----------------------------------------------------------------------
    PIN_RETRIES_REMAINING           = 63,
    PIN_NOT_REQUIRED                = 64,

    // -----------------------------------------------------------------------
    // USIM phonebook (EF_PBR / EF_EXT1)
    // -----------------------------------------------------------------------
    PBR_READING                     = 65,
    PBR_NOT_FOUND                   = 66,
    PBR_PARSE_ERROR                 = 67,
    PBR_ADN_FID                     = 68,
    PBR_EXT1_FID                    = 69,
    EXT1_READING_CHAIN              = 70,
    EXT1_WRITING_CHAIN              = 71,
    EXT1_CHAIN_TOO_LONG             = 72,
    EXT1_NO_FREE_SLOTS              = 73,
    EXT1_CLEARING_SLOT              = 74,
    USIM_EXTENDED_PHONEBOOK_ACTIVE  = 75,
    ADN_ONLY_MODE                   = 76,
    EXT1_WRITE_FAILED               = 77,
    EXT1_CHAINS_READ_SUMMARY        = 78,
    EXT1_CHAINS_WRITE_SUMMARY       = 79,

    // -----------------------------------------------------------------------
    // Name shortening (--shorten-names)
    // -----------------------------------------------------------------------
    SHORTEN_NAMES_ACTIVE            = 80,   ///< Printed once when shortening is applied.
    NAME_SHORTENED                  = 81,   ///< Printed per entry when name was actually shortened.

    // -----------------------------------------------------------------------
    // Dry-run per-entry output (write operation)
    // -----------------------------------------------------------------------
    ENTRY_WRITTEN_ADN_ONLY          = 82,   ///< Entry fits in ADN alpha field.
    ENTRY_WRITTEN_EXT1              = 83,   ///< Entry spans ADN + EXT1 (shows both portions).
    ENTRY_WRITTEN_ADN_TRUNCATED     = 84,   ///< Entry was truncated because EXT1 had no free slots.

    // -----------------------------------------------------------------------
    // Help / usage screen
    // -----------------------------------------------------------------------
    HELP_USAGE_HEADER               = 85,   ///< "Usage:" section header.
    HELP_USAGE_LINE_SHOW_READERS    = 86,   ///< Usage synopsis: --show-readers form.
    HELP_USAGE_LINE_OUTPUT          = 87,   ///< Usage synopsis: --output form.
    HELP_USAGE_LINE_INPUT           = 88,   ///< Usage synopsis: --input form.
    HELP_USAGE_LINE_INPUT_CONT1     = 89,   ///< Usage synopsis: --input continuation line 1.
    HELP_USAGE_LINE_INPUT_CONT2     = 90,   ///< Usage synopsis: --input continuation line 2.
    HELP_OPTIONS_HEADER             = 91,   ///< "Options:" section header.
    HELP_OPT_SHOW_READERS           = 92,   ///< Option description: --show-readers.
    HELP_OPT_READER                 = 93,   ///< Option description: --reader.
    HELP_OPT_INPUT                  = 94,   ///< Option description: --input.
    HELP_OPT_OUTPUT                 = 95,   ///< Option description: --output.
    HELP_OPT_EF                     = 96,   ///< Option description: --ef.
    HELP_OPT_ASCII_ONLY             = 97,   ///< Option description: --ascii-only.
    HELP_OPT_SHORTEN_NAMES_L1       = 98,   ///< Option description: --shorten-names line 1.
    HELP_OPT_SHORTEN_NAMES_L2       = 99,   ///< Option description: --shorten-names line 2.
    HELP_OPT_SHORTEN_NAMES_L3       = 100,  ///< Option description: --shorten-names line 3.
    HELP_OPT_SHORTEN_NAMES_L4       = 101,  ///< Option description: --shorten-names line 4.
    HELP_OPT_SHORTEN_NAMES_L5       = 102,  ///< Option description: --shorten-names line 5.
    HELP_OPT_WET_RUN                = 103,  ///< Option description: --wet-run.
    HELP_OPT_ADF_ONLY               = 104,  ///< Option description: --adf-only.
    HELP_OPT_DEBUG                  = 105,  ///< Option description: --debug.
    HELP_OPT_PIN_L1                 = 106,  ///< Option description: --pin line 1.
    HELP_OPT_PIN_L2                 = 107,  ///< Option description: --pin line 2 (continuation).
    HELP_OPT_MESSAGES_DIR           = 108,  ///< Option description: --messages-dir.
    HELP_OPT_HELP                   = 109,  ///< Option description: --help/-h.
    HELP_NOTE_DRY_RUN               = 110,  ///< Note about dry-run default.
    HELP_NOTE_USIM_L1               = 111,  ///< Note about USIM EF_PBR/EF_EXT1 line 1.
    HELP_NOTE_USIM_L2               = 112,  ///< Note about USIM EF_PBR/EF_EXT1 line 2 (continuation).
    HELP_NOTE_SHORTEN_L1            = 113,  ///< Note about --shorten-names encoding order line 1.
    HELP_NOTE_SHORTEN_L2            = 114,  ///< Note about --shorten-names encoding order line 2 (continuation).

    // -----------------------------------------------------------------------
    // PIN verification errors (thrown as exceptions)
    // -----------------------------------------------------------------------
    WRONG_PIN                       = 115,  ///< Wrong PIN; includes retry count.
    PIN_BLOCKED                     = 116,  ///< PIN blocked (SW 6983).

    // -----------------------------------------------------------------------
    // Interactive PIN prompt
    // -----------------------------------------------------------------------
    PIN_PROMPT                      = 117,  ///< Prompt printed to stderr when PIN is needed interactively.
    PIN_PROMPT_ERROR                = 118,  ///< Printed when reading the PIN from the terminal fails.

    // -----------------------------------------------------------------------
    // Terminal / system errors
    // -----------------------------------------------------------------------
    TERMINAL_ECHO_DISABLE_FAILED    = 119,  ///< tcsetattr() failed when suppressing PIN echo.

    // -----------------------------------------------------------------------
    // FCI / APDU parse errors
    // -----------------------------------------------------------------------
    FCI_RECORDS_EXCEED_255          = 120,  ///< Derived number_of_records > 255 in parseFci().
    APDU_RESPONSE_TOO_SHORT         = 121,  ///< APDU response shorter than 2 bytes.

    // -----------------------------------------------------------------------
    // BCD encoding
    // -----------------------------------------------------------------------
    INVALID_PHONE_CHAR              = 122,  ///< Character in phone number cannot be BCD-encoded.

    // -----------------------------------------------------------------------
    // Transliteration / locale
    // -----------------------------------------------------------------------
    LOCALE_INIT_FAILED              = 123,  ///< Reserved — cannot use catalogue pre-init; main.cpp uses hardcoded English.

    // -----------------------------------------------------------------------
    // Phonebook write warnings
    // -----------------------------------------------------------------------
    PHONE_NUMBER_TRUNCATED_WARNING  = 124,  ///< BCD round-trip differs from original (digits silently lost).
    NAME_TRUNCATED_WARNING          = 125,  ///< Name was silently truncated to fit the ADN alpha field.

    // -----------------------------------------------------------------------
    // PIN enable / disable
    // -----------------------------------------------------------------------
    PIN_ENABLED                     = 126,  ///< Confirmation: PIN1 has been enabled.
    PIN_DISABLED                    = 127,  ///< Confirmation: PIN1 has been disabled.
    PIN_DISABLE_NOT_ALLOWED         = 128,  ///< SW 6985: card does not permit PIN disable.
    HELP_USAGE_LINE_ENABLE_PIN      = 129,  ///< Usage synopsis: --enable-pin form.
    HELP_USAGE_LINE_DISABLE_PIN     = 130,  ///< Usage synopsis: --disable-pin form.
    HELP_OPT_ENABLE_PIN             = 131,  ///< Option description: --enable-pin.
    HELP_OPT_DISABLE_PIN            = 132,  ///< Option description: --disable-pin.

    // -----------------------------------------------------------------------
    // Argument validation
    // -----------------------------------------------------------------------
    CONFLICTING_OPTIONS             = 133,  ///< --input and --output specified simultaneously.

    // -----------------------------------------------------------------------
    // Help options
    // -----------------------------------------------------------------------
    HELP_OPT_VERSION                = 134,  ///< Option description: --version/-V.

    // -----------------------------------------------------------------------
    // CSV validation
    // -----------------------------------------------------------------------
    CSV_INVALID_PHONE_NUMBER        = 135,  ///< Phone number field contains invalid characters.

    // -----------------------------------------------------------------------
    // PIN format / state errors
    // -----------------------------------------------------------------------
    INVALID_PIN_FORMAT              = 136,  ///< PIN must be 4-8 decimal digits.
    PIN_IS_DISABLED                 = 137,  ///< Card reports PIN verification is disabled.
    CONFLICTING_PIN_OPTIONS         = 138,  ///< --enable-pin and --disable-pin used simultaneously.
    PIN_ALREADY_ENABLED             = 139,  ///< enablePin() called but PIN is already enabled.
    PIN_ALREADY_DISABLED            = 140,  ///< disablePin() called but PIN is already disabled.

    // -----------------------------------------------------------------------
    // Status word errors (actionable SW codes from §3.9 analysis)
    // -----------------------------------------------------------------------
    SW_FILE_DEACTIVATED             = 141,  ///< SW 6283: selected file is deactivated/invalidated.
    SW_CMD_INCOMPATIBLE_STRUCTURE   = 142,  ///< SW 6981: command incompatible with file structure.
    SW_WRONG_P1P2                   = 143,  ///< SW 6B00: wrong P1/P2 parameters.
    SW_INS_NOT_SUPPORTED            = 144,  ///< SW 6D00: instruction code not supported or invalid.
    SW_CLASS_NOT_SUPPORTED          = 145,  ///< SW 6E00: class byte not supported (wrong CLA).

    // -----------------------------------------------------------------------
    // PIN retry count fallback (§3.8.1)
    // -----------------------------------------------------------------------
    PIN_RETRY_COUNT_FROM_MF         = 146,  ///< Info: retry count read from SELECT MF response (GSM SIM fallback).

    // -----------------------------------------------------------------------
    // APDU data length
    // -----------------------------------------------------------------------
    APDU_DATA_TOO_LONG              = 147,  ///< Lc field overflows uint8_t (data > 255 bytes).

    // -----------------------------------------------------------------------
    // Sentinel - always keep last
    // -----------------------------------------------------------------------
    COUNT                           = 148,  ///< Array size sentinel (must be > highest MessageId).
};

/**
 * @brief Singleton message catalogue.
 *
 * Loads language-specific messages from a file on first use and provides
 * formatted retrieval via get() / format().
 */
class MessageCatalogue
{
public:
    /**
     * @brief Returns the singleton instance.
     */
    static MessageCatalogue& instance();

    /**
     * @brief Initialise the catalogue.
     *
     * Determines the language from the @p lang_override string or, when
     * empty, from the @c LANG environment variable.  Tries to open
     * @c messages/lang.txt (where @c lang is the two-letter language
     * code).  Falls back to English built-ins if the file is missing.
     *
     * @param messages_directory  Directory that contains the message files.
     * @param lang_override       Optional explicit language code (e.g. "cs").
     */
    void initialise(const std::string& messages_directory,
                    const std::string& lang_override = "");

    /**
     * @brief Retrieve a raw message string by id.
     *
     * @param id  Message identifier.
     * @return    The message text, or a fallback string when id is unknown.
     */
    [[nodiscard]] std::string get(MessageId id) const;

    /**
     * @brief Retrieve a message and substitute printf-style placeholders.
     *
     * @tparam Args  Variadic argument types passed to snprintf.
     * @param  id    Message identifier.
     * @param  args  Values to substitute.
     * @return       Formatted string.
     */
    template<typename... Args>
    [[nodiscard]] std::string format(MessageId id, Args&&... args) const;

#ifdef SIMCM_TEST_BUILD
    /**
     * @brief Reset catalogue state so initialise() can be called again.
     *
     * Only available in test builds (SIMCM_TEST_BUILD defined).
     * std::once_flag cannot be reset normally, so this uses placement-new
     * to reconstruct it, allowing multiple initialise() calls in a single
     * test process.
     */
    void resetForTesting();
#endif

private:
    MessageCatalogue() = default;
    MessageCatalogue(const MessageCatalogue&) = delete;
    MessageCatalogue& operator=(const MessageCatalogue&) = delete;

    /** @brief Load messages from a file; returns false on failure. */
    bool loadFromFile(const std::string& file_path);

    /** @brief Populate with hard-coded English strings (fallback). */
    void loadBuiltinEnglish() const;

    /** @brief Derive a two-letter language code from a LANG string. */
    static std::string extractLanguageCode(const std::string& lang_string);

    mutable std::unordered_map<int, std::string> message_table_;
    mutable std::once_flag                        init_flag_;
};

// ---------------------------------------------------------------------------
// Template implementation (must be in header)
// ---------------------------------------------------------------------------

namespace detail {

/**
 * @brief Count the number of printf-style conversion specifiers in @p fmt.
 *
 * A specifier is a '%' that is NOT immediately followed by another '%'.
 * This is a compile-time-independent runtime check used by format() to
 * validate that the caller supplied the correct number of arguments.
 *
 * @param fmt  The format string to inspect.
 * @return     Number of non-escaped '%' characters.
 */
inline std::size_t countFormatSpecifiers(const std::string& fmt)
{
    std::size_t count = 0u;
    for (std::size_t i = 0u; i < fmt.size(); ++i)
    {
        if (fmt[i] == '%')
        {
            if (i + 1u < fmt.size() && fmt[i + 1u] == '%')
            {
                ++i; // skip escaped %%
            }
            else
            {
                ++count;
            }
        }
    }
    return count;
}

/**
 * @brief Compile-time check: is type T compatible with printf specifier @p spec?
 *
 * Supported specifiers:
 *   'd', 'i'  → integral types
 *   'u'       → unsigned integral types
 *   'f', 'e', 'g'  → floating-point types
 *   's'       → const char* (C string)
 *   'p'       → pointer
 *   'X', 'x'  → integral (hex)
 *   'l'       → not used standalone here (handled via lX, ld patterns at runtime)
 *
 * This is a best-effort static check.  Complex specifiers like %08lX are not
 * decomposed here; only the final format character is checked.
 *
 * @tparam T      The actual argument type (decayed).
 * @param  spec   The printf specifier character.
 * @return        true if T is compatible.
 */
template<typename T>
constexpr bool checkArgType(char spec) noexcept
{
    using U = std::decay_t<T>;
    switch (spec)
    {
        case 'd': case 'i': case 'l':
            return std::is_integral_v<U>;
        case 'u':
            return std::is_integral_v<U> && std::is_unsigned_v<U>;
        case 'f': case 'e': case 'g':
            return std::is_floating_point_v<U>;
        case 's':
            return std::is_same_v<U, const char*> || std::is_same_v<U, char*>;
        case 'p':
            return std::is_pointer_v<U>;
        case 'X': case 'x': case 'o':
            return std::is_integral_v<U>;
        default:
            return true; // unknown specifier - allow by default
    }
}

} // namespace detail

template<typename... Args>
std::string MessageCatalogue::format(MessageId id, Args&&... args) const
{
    // Compile-time guard: each argument must be a type that printf can accept.
    // std::string is a common mistake (use .c_str() instead).
    static_assert(
        (... && (std::is_arithmetic_v<std::decay_t<Args>>
                 || std::is_pointer_v<std::decay_t<Args>>)),
        "All arguments to msgf() must be arithmetic or pointer types. "
        "Did you forget to call .c_str() on a std::string argument?");

    const std::string template_string = get(id);

    // Validate that the number of format specifiers matches the argument count.
    const std::size_t specifier_count = detail::countFormatSpecifiers(template_string);
    constexpr std::size_t arg_count   = sizeof...(Args);
    if (specifier_count != arg_count)
    {
        std::cerr << "[simcm] Warning: format specifier mismatch for message id "
                  << static_cast<int>(id)
                  << ": expected " << specifier_count
                  << " argument(s) but got " << arg_count << ".\n";
        return template_string;
    }

    // Determine required buffer size
    const int required_size = std::snprintf(nullptr, 0,
                                            template_string.c_str(),
                                            std::forward<Args>(args)...);
    if (required_size <= 0)
    {
        return template_string;
    }
    std::string output_buffer(static_cast<std::size_t>(required_size) + 1, '\0');
    std::snprintf(output_buffer.data(),
                  output_buffer.size(),
                  template_string.c_str(),
                  std::forward<Args>(args)...);
    // Remove the trailing NUL that std::string includes in size()
    output_buffer.resize(static_cast<std::size_t>(required_size));
    return output_buffer;
}

// ---------------------------------------------------------------------------
// Convenience free functions
// ---------------------------------------------------------------------------

/**
 * @brief Retrieve a message from the global catalogue.
 * @param id  Message identifier.
 * @return    Message text.
 */
[[nodiscard]] inline std::string msg(MessageId id)
{
    return MessageCatalogue::instance().get(id);
}

/**
 * @brief Retrieve and format a message from the global catalogue.
 * @tparam Args  Variadic argument types.
 * @param  id    Message identifier.
 * @param  args  Substitution values.
 * @return       Formatted message text.
 */
template<typename... Args>
[[nodiscard]] std::string msgf(MessageId id, Args&&... args)
{
    return MessageCatalogue::instance().format(id, std::forward<Args>(args)...);
}

} // namespace simcm
