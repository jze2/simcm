/**
 * @file main.cpp
 * @brief simcm - SIM card contact manager.  CLI entry point.
 *
 * Parses command-line arguments, initialises the message catalogue,
 * opens a PC/SC reader, and orchestrates reading or writing of the
 * SIM phonebook via the CSV handler and SIM phonebook modules.
 * Also supports enabling and disabling the PIN1 verification requirement.
 *
 * Synopsis:
 * @code
 * simcm [--show-readers]
 * simcm --input  <csv>  [--reader <idx>] [--ascii-only] [--wet-run]
 * simcm --output <csv>  [--reader <idx>]
 * simcm --output -      [--reader <idx>]    # stdout
 * simcm --enable-pin    [--reader <idx>] [--pin <code>]
 * simcm --disable-pin   [--reader <idx>] [--pin <code>]
 * simcm --version | -V
 * @endcode
 *
 * Dry-run is the DEFAULT.  Pass @c --wet-run to perform actual SIM writes.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "messages.hpp"
#include "pcsc_manager.hpp"
#include "iscard_api.hpp"
#include "sim_filesystem.hpp"
#include "sim_phonebook.hpp"
#include "transliteration.hpp"
#include "csv_handler.hpp"
#include "secure_util.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <clocale>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <string.h>    // explicit_bzero (glibc, requires _DEFAULT_SOURCE + <string.h>)
#include <termios.h>
#include <unistd.h>

namespace simcm {

// ---------------------------------------------------------------------------
// Option parsing helpers
// ---------------------------------------------------------------------------

/**
 * @brief Parsed command-line options produced by parseArguments().
 */
struct ProgramOptions
{
    bool        show_help        { false };
    bool        show_version     { false };   ///< True = print version string and exit.
    bool        show_readers     { false };
    bool        wet_run          { false };   ///< False = dry-run (default).
    bool        ascii_only       { false };
    bool        adf_only         { false };   ///< True = skip EF_PBR/EF_EXT1 even on USIM.
    bool        debug            { false };   ///< True = print raw APDU traces to stderr.
    bool        enable_pin       { false };   ///< True = enable PIN1 verification on the card.
    bool        disable_pin      { false };   ///< True = disable PIN1 verification on the card.
    bool        messages_dir_overridden { false }; ///< True = --messages-dir was explicitly given.
    int         reader_index     { 0 };       ///< Zero-based.
    int         shorten_names    { 0 };       ///< 0 = disabled; > 0 = max Unicode chars per name.
    std::string input_csv;                    ///< Path to input CSV (write mode).
    std::string output_csv;                   ///< Path to output CSV or "-" (read mode).
    std::string pin;                          ///< PIN1 value; empty = no verification.
    std::string messages_dir     { "messages" };
    std::string ef_type_string   { "ADN" };   ///< "ADN", "FDN", or "SDN".
};

/**
 * @brief Return true when @p args contains the flag @p flag anywhere.
 *
 * @param args  Command-line argument vector.
 * @param flag  Flag string to search for (e.g. "--wet-run").
 * @return      True when the flag is present.
 */
[[nodiscard]] static bool hasFlag(const std::vector<std::string>& args,
                                   const std::string&               flag)
{
    return std::find(args.begin(), args.end(), flag) != args.end();
}

/**
 * @brief Return the value that follows @p key in @p args, or empty string.
 *
 * @param args  Command-line argument vector.
 * @param key   Option name (e.g. "--reader").
 * @return      Value string, or empty if key not found or no following token.
 */
[[nodiscard]] static std::string valueAfter(const std::vector<std::string>& args,
                                             const std::string&               key)
{
    for (std::size_t index = 0; index + 1 < args.size(); ++index)
    {
        if (args[index] == key)
        {
            return args[index + 1];
        }
    }
    return {};
}

/**
 * @brief Parse raw argv into a ProgramOptions struct.
 *
 * Exits the process (with usage printed to stdout) on unknown options or
 * invalid values.
 *
 * @param argc  Argument count from main().
 * @param argv  Argument vector from main().
 * @return      Populated ProgramOptions.
 */
[[nodiscard]] static ProgramOptions parseArguments(int argc, char* argv[])
{
    ProgramOptions options;

    // Convert raw argv to a std::string vector for easier inspection.
    const std::vector<std::string> args(argv + 1, argv + argc);

    if (args.empty() || hasFlag(args, "--help") || hasFlag(args, "-h"))
    {
        options.show_help = true;
        return options;
    }

    if (hasFlag(args, "--version") || hasFlag(args, "-V"))
    {
        options.show_version = true;
        return options;
    }

    options.show_readers = hasFlag(args, "--show-readers");
    options.wet_run      = hasFlag(args, "--wet-run");
    options.ascii_only   = hasFlag(args, "--ascii-only");
    options.adf_only     = hasFlag(args, "--adf-only");
    options.debug        = hasFlag(args, "--debug");
    options.enable_pin   = hasFlag(args, "--enable-pin");
    options.disable_pin  = hasFlag(args, "--disable-pin");

    const std::string reader_value = valueAfter(args, "--reader");
    if (!reader_value.empty())
    {
        try
        {
            options.reader_index = std::stoi(reader_value);
        }
        catch (const std::exception&)
        {
            std::cerr << "simcm: --reader requires an integer index.\n";
            options.show_help = true;
            return options;
        }
    }

    options.input_csv  = valueAfter(args, "--input");
    options.output_csv = valueAfter(args, "--output");
    options.pin        = valueAfter(args, "--pin");

    const std::string shorten_value = valueAfter(args, "--shorten-names");
    if (!shorten_value.empty())
    {
        try
        {
            const int n = std::stoi(shorten_value);
            if (n < 1)
            {
                std::cerr << "simcm: --shorten-names requires a positive integer.\n";
                options.show_help = true;
                return options;
            }
            options.shorten_names = n;
        }
        catch (const std::exception&)
        {
            std::cerr << "simcm: --shorten-names requires a positive integer.\n";
            options.show_help = true;
            return options;
        }
    }

    const std::string messages_value = valueAfter(args, "--messages-dir");
    if (!messages_value.empty())
    {
        options.messages_dir = messages_value;
        options.messages_dir_overridden = true;
    }

    const std::string ef_value = valueAfter(args, "--ef");
    if (!ef_value.empty())
    {
        options.ef_type_string = ef_value;
    }

    // Require at least one operational mode.
    if (!options.show_readers
        && options.input_csv.empty()
        && options.output_csv.empty()
        && !options.enable_pin
        && !options.disable_pin)
    {
        options.show_help = true;
    }

    return options;
}

// ---------------------------------------------------------------------------
// Usage / help display
// ---------------------------------------------------------------------------

/**
 * @brief Print the full usage screen to stdout.
 *
 * All text is loaded from the message catalogue so the output is
 * displayed in the language selected by the @c LANG environment variable.
 * Falls back to built-in English when no language file is found.
 */
static void printHelp()
{
    using M = MessageId;

    std::cout << msg(M::PROGRAM_DESCRIPTION) << "\n\n";

    std::cout << msg(M::HELP_USAGE_HEADER)            << "\n";
    std::cout << msg(M::HELP_USAGE_LINE_SHOW_READERS) << "\n";
    std::cout << msg(M::HELP_USAGE_LINE_OUTPUT)       << "\n";
    std::cout << msg(M::HELP_USAGE_LINE_INPUT)        << "\n";
    std::cout << msg(M::HELP_USAGE_LINE_INPUT_CONT1)  << "\n";
    std::cout << msg(M::HELP_USAGE_LINE_INPUT_CONT2)  << "\n";
    std::cout << msg(M::HELP_USAGE_LINE_ENABLE_PIN)   << "\n";
    std::cout << msg(M::HELP_USAGE_LINE_DISABLE_PIN)  << "\n";
    std::cout << "\n";

    std::cout << msg(M::HELP_OPTIONS_HEADER)          << "\n";
    std::cout << msg(M::HELP_OPT_SHOW_READERS)        << "\n";
    std::cout << msg(M::HELP_OPT_READER)              << "\n";
    std::cout << msg(M::HELP_OPT_INPUT)               << "\n";
    std::cout << msg(M::HELP_OPT_OUTPUT)              << "\n";
    std::cout << msg(M::HELP_OPT_EF)                  << "\n";
    std::cout << msg(M::HELP_OPT_ASCII_ONLY)          << "\n";
    std::cout << msg(M::HELP_OPT_SHORTEN_NAMES_L1)    << "\n";
    std::cout << msg(M::HELP_OPT_SHORTEN_NAMES_L2)    << "\n";
    std::cout << msg(M::HELP_OPT_SHORTEN_NAMES_L3)    << "\n";
    std::cout << msg(M::HELP_OPT_SHORTEN_NAMES_L4)    << "\n";
    std::cout << msg(M::HELP_OPT_SHORTEN_NAMES_L5)    << "\n";
    std::cout << msg(M::HELP_OPT_WET_RUN)             << "\n";
    std::cout << msg(M::HELP_OPT_ADF_ONLY)            << "\n";
    std::cout << msg(M::HELP_OPT_DEBUG)               << "\n";
    std::cout << msg(M::HELP_OPT_PIN_L1)              << "\n";
    std::cout << msg(M::HELP_OPT_PIN_L2)              << "\n";
    std::cout << msg(M::HELP_OPT_ENABLE_PIN)          << "\n";
    std::cout << msg(M::HELP_OPT_DISABLE_PIN)          << "\n";
    std::cout << msg(M::HELP_OPT_MESSAGES_DIR)         << "\n";
    std::cout << msg(M::HELP_OPT_HELP)                 << "\n";
    std::cout << msg(M::HELP_OPT_VERSION)              << "\n";
    std::cout << "\n";

    std::cout << msg(M::HELP_NOTE_DRY_RUN)            << "\n";
    std::cout << msg(M::HELP_NOTE_USIM_L1)            << "\n";
    std::cout << msg(M::HELP_NOTE_USIM_L2)            << "\n";
    std::cout << msg(M::HELP_NOTE_SHORTEN_L1)         << "\n";
    std::cout << msg(M::HELP_NOTE_SHORTEN_L2)         << "\n";
}

// ---------------------------------------------------------------------------
// Show-readers operation
// ---------------------------------------------------------------------------

/**
 * @brief Enumerate and display all available PC/SC readers.
 *
 * @param pcsc  Initialised PcscManager with context established.
 */
static void showReaders(PcscManager& pcsc)
{
    const std::vector<ReaderInfo> readers = pcsc.enumerateReaders();

    if (readers.empty())
    {
        std::cout << msg(MessageId::NO_READERS_FOUND) << "\n";
        return;
    }

    std::cout << msg(MessageId::READERS_HEADER) << "\n";
    for (const ReaderInfo& reader : readers)
    {
        std::cout << msgf(MessageId::READER_ENTRY,
                          reader.index, reader.name.c_str()) << "\n";
        std::cout << msgf(MessageId::READER_VENDOR_NAME,
                          reader.vendor_name.c_str()) << "\n";
        std::cout << msgf(MessageId::READER_SERIAL_NUMBER,
                          reader.serial_number.c_str()) << "\n";
        std::cout << msgf(MessageId::READER_ATR,
                          reader.card_present ? reader.atr_hex.c_str() : "(no card)") << "\n";
    }
}

// ---------------------------------------------------------------------------
// EF type string → enum
// ---------------------------------------------------------------------------

/**
 * @brief Convert the string from --ef option to PhonebookEfType enum.
 *
 * @param ef_string  "ADN", "FDN", or "SDN" (case-insensitive).
 * @return           Corresponding enum value, defaulting to ADN on unknown input.
 */
[[nodiscard]] static PhonebookEfType resolveEfType(const std::string& ef_string)
{
    std::string upper = ef_string;
    std::transform(upper.begin(), upper.end(), upper.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });

    if (upper == "FDN") { return PhonebookEfType::FDN; }
    if (upper == "SDN") { return PhonebookEfType::SDN; }
    if (upper != "ADN")
    {
        std::cerr << "simcm: unknown --ef value '" << ef_string
                  << "' - expected ADN, FDN, or SDN. Defaulting to ADN.\n";
    }
    return PhonebookEfType::ADN;
}

// ---------------------------------------------------------------------------
// Shared helpers used by both read and write operations
// ---------------------------------------------------------------------------

/**
 * @brief Prompt the user for PIN1 on the terminal without echoing the input.
 *
 * The prompt is written to stderr so that it appears even when stdout is
 * redirected to a file.  Echo is suppressed via @c tcgetattr / @c tcsetattr
 * for the duration of the read, then unconditionally restored.
 *
 * @return  The PIN string entered by the user (newline stripped).
 * @throws  std::runtime_error  When the terminal cannot be configured or
 *                              the read fails.
 */
[[nodiscard]] static std::string promptForPin()
{
    // Print the prompt to stderr (visible even when stdout is redirected).
    std::cerr << msg(MessageId::PIN_PROMPT) << std::flush;

    // Disable echo on stdin.
    struct termios original_attrs{};
    const bool is_tty = (tcgetattr(STDIN_FILENO, &original_attrs) == 0);

    if (is_tty)
    {
        struct termios silent_attrs = original_attrs;
        silent_attrs.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &silent_attrs) != 0)
        {
            throw SimException(msgf(MessageId::TERMINAL_ECHO_DISABLE_FAILED,
                                    std::strerror(errno)));
        }
    }

    std::string pin;
    const bool read_ok = static_cast<bool>(std::getline(std::cin, pin));

    // Always restore terminal settings before any possible throw.
    if (is_tty)
    {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &original_attrs);
    }

    // Print a newline to advance past the (invisible) typed PIN.
    std::cerr << "\n";

    if (!read_ok)
    {
        throw std::runtime_error(msg(MessageId::PIN_PROMPT_ERROR));
    }

    return pin;
}

/**
 * @brief Print PIN1 status (retries remaining or not required).
 *
 * Uses isPinRequired() (SELECT MF, no retry consumed) as the primary
 * check.  When the PIN is disabled the retries line is suppressed entirely
 * — printing "3 retries remaining" while PIN is off is misleading and was
 * the visible symptom of the original bug on cards that return SW 63Cx
 * even when the PIN has been disabled.
 *
 * @param fs  Initialised SimFilesystem to query PIN status from.
 */
static void printPinStatus(SimFilesystem& fs)
{
    if (!fs.isPinRequired(0x01))
    {
        std::cout << msg(MessageId::PIN_NOT_REQUIRED) << "\n";
        return;
    }

    // PIN is enabled — report remaining retry count.
    const int pin_retries = fs.queryPinRetries(0x01);
    if (pin_retries >= 0)
    {
        std::cout << msgf(MessageId::PIN_RETRIES_REMAINING, pin_retries) << "\n";
    }
    // pin_retries == -1: already verified this session; nothing to print.
    // pin_retries == -2: unexpected SW - silently ignore for status display;
    // the PIN verification step below will surface the error if needed.
}

/**
 * @brief Authenticate with the SIM if a PIN is required.
 *
 * Uses isPinRequired() (SELECT MF, zero side-effects, no retry consumed)
 * as the authoritative check for whether PIN verification is needed.
 * Only when the PIN is enabled does the function obtain it — either from
 * @p opts.pin (command-line) or by prompting the user interactively —
 * and call verifyPin().
 *
 * Both the @p opts.pin field and the local PIN copy are securely erased
 * from memory immediately after use so that the value does not persist on
 * the heap after this function returns.
 *
 * @param fs    Initialised SimFilesystem (isPinRequired / verifyPin).
 * @param opts  Program options; @c opts.pin is erased after use.
 */
static void authenticateIfNeeded(SimFilesystem& fs, ProgramOptions& opts)
{
    // isPinRequired() reads PIN enabled/disabled state from the SELECT MF
    // FCP (UICC: tag 0xC6; GSM SIM: byte 17 bit 7) without sending any
    // VERIFY CHV, so no retry counter is decremented.
    if (!fs.isPinRequired(0x01))
    {
        // PIN has been disabled via DISABLE CHV — no authentication needed.
        secureErase(opts.pin);   // clear any --pin value supplied on the CLI
        return;
    }

    std::string effective_pin;

    if (!opts.pin.empty())
    {
        effective_pin = opts.pin;
        secureErase(opts.pin);          // erase the command-line copy now
    }
    else
    {
        effective_pin = promptForPin();
    }

    if (!effective_pin.empty())
    {
        if (!fs.validatePin(effective_pin))
        {
            secureErase(effective_pin);
            throw SimException(msg(MessageId::INVALID_PIN_FORMAT));
        }
        fs.verifyPin(0x01, effective_pin);
    }

    secureErase(effective_pin);         // erase our local copy after use
}

/**
 * @brief Detect card type, print the result, and return it.
 *
 * Also prints CARD_TYPE_UNKNOWN when the card cannot be identified.
 *
 * @param pcsc     Connected PcscManager.
 * @param options  Parsed program options.
 * @return         Detected CardType (USIM, SIM, or UNKNOWN).
 */
[[nodiscard]] static CardType detectAndAnnounceCardType(PcscManager&          pcsc,
                                                        const ProgramOptions& options)
{
    const CardType card_type = pcsc.detectCardType();
    const bool     is_usim   = (card_type == CardType::USIM);

    if (is_usim)
    {
        std::cout << msg(MessageId::USIM_DETECTED) << "\n";
    }
    else
    {
        std::cout << msg(MessageId::SIM_DETECTED) << "\n";
        if (card_type == CardType::UNKNOWN)
        {
            std::cout << msg(MessageId::CARD_TYPE_UNKNOWN) << "\n";
        }
    }

    if (is_usim && !options.adf_only)
    {
        std::cout << msg(MessageId::USIM_EXTENDED_PHONEBOOK_ACTIVE) << "\n";
    }
    else if (options.adf_only)
    {
        std::cout << msg(MessageId::ADN_ONLY_MODE) << "\n";
    }

    return card_type;
}

/**
 * @brief Print phonebook capacity summary line.
 *
 * @param phonebook       Phonebook object whose lastFileProperties() is read.
 * @param used_count      Number of slots currently in use.
 */
static void printPhonebookCapacity(const SimPhonebook& phonebook, int used_count)
{
    const FileProperties& fp = phonebook.lastFileProperties();
    // record_length includes 14 fixed bytes (TON/NPI + BCD digits + EXT pointer);
    // guard against malformed FCI that reports a record shorter than 14 bytes.
    const int max_name_chars = std::max(0, static_cast<int>(fp.record_length) - 14);
    // BCD number field is always 10 bytes × 2 digits/byte = 20 digits maximum.
    static constexpr int max_bcd_digits = 20;
    std::cout << msgf(MessageId::PHONEBOOK_CAPACITY,
                      used_count,
                      static_cast<int>(fp.number_of_records),
                      max_name_chars,
                      max_bcd_digits) << "\n";
}

// ---------------------------------------------------------------------------
// Read-from-SIM operation
// ---------------------------------------------------------------------------

/**
 * @brief Read the SIM phonebook and write it to a CSV file or stdout.
 *
 * @param options  Parsed program options.
 * @param pcsc     Connected PcscManager.
 */
static void performReadOperation(ProgramOptions& options, PcscManager& pcsc)
{
    RealSCardApi    real_api(pcsc.cardHandle(), pcsc.activeProtocol());
    SimFilesystem   sim_filesystem(real_api);
    sim_filesystem.setDebug(options.debug);

    const CardType card_type = detectAndAnnounceCardType(pcsc, options);
    sim_filesystem.setCardType(card_type);

    printPinStatus(sim_filesystem);
    authenticateIfNeeded(sim_filesystem, options);

    const bool   is_usim = (card_type == CardType::USIM);
    SimPhonebook phonebook(sim_filesystem, is_usim);

    std::cout << msg(MessageId::READING_PHONEBOOK) << "\n";

    const PhonebookEfType ef_type = resolveEfType(options.ef_type_string);
    const std::vector<PhonebookEntry> entries =
        phonebook.readPhonebook(ef_type, /*use_ext1=*/is_usim && !options.adf_only);

    // Count non-empty entries for the completion message.
    int non_empty_count = 0;
    for (const PhonebookEntry& entry : entries)
    {
        if (!entry.is_empty)
        {
            ++non_empty_count;
        }
    }
    std::cout << msgf(MessageId::PHONEBOOK_READ_COMPLETE, non_empty_count) << "\n";

    printPhonebookCapacity(phonebook, non_empty_count);

    // Write to stdout or file.
    if (options.output_csv == "-")
    {
        writeCsvToStream(entries, std::cout);
    }
    else
    {
        std::cout << msgf(MessageId::CSV_FILE_WRITE_OPENED,
                          options.output_csv.c_str()) << "\n";
        writeCsvFile(entries, options.output_csv);
    }
}

// ---------------------------------------------------------------------------
// Write-to-SIM operation
// ---------------------------------------------------------------------------

/**
 * @brief Read a CSV file and write its contents to the SIM phonebook.
 *
 * Applies transliteration when --ascii-only is specified.
 * Defaults to dry-run unless --wet-run was given.
 *
 * @param options  Parsed program options.
 * @param pcsc     Connected PcscManager.
 */
static void performWriteOperation(ProgramOptions& options, PcscManager& pcsc)
{
    std::cout << msgf(MessageId::CSV_FILE_OPENED, options.input_csv.c_str()) << "\n";
    std::vector<PhonebookEntry> entries = readCsvFile(options.input_csv);

    if (entries.empty())
    {
        std::cout << msg(MessageId::CSV_EMPTY) << "\n";
    }

    // Shorten names when --shorten-names is requested.
    if (options.shorten_names > 0)
    {
        std::cout << msgf(MessageId::SHORTEN_NAMES_ACTIVE, options.shorten_names) << "\n";

        for (std::size_t index = 0; index < entries.size(); ++index)
        {
            if (entries[index].is_empty)
            {
                continue;
            }

            const std::string shortened =
                SimPhonebook::shortenName(
                    entries[index].surname,
                    entries[index].given_names,
                    static_cast<std::size_t>(options.shorten_names));

            // Reconstruct original combined name for the log message
            const std::string original_name = entries[index].given_names.empty()
                                              ? entries[index].surname
                                              : entries[index].surname + ' ' + entries[index].given_names;

            if (shortened != original_name)
            {
                std::cout << msgf(MessageId::NAME_SHORTENED,
                                  static_cast<int>(index + 1),
                                  original_name.c_str(),
                                  shortened.c_str()) << "\n";
                // Store shortened name back: put result in surname, clear given_names
                entries[index].surname     = shortened;
                entries[index].given_names = {};
            }
        }
    }

    // Transliterate names when --ascii-only is requested.
    if (options.ascii_only)
    {
        std::cout << msg(MessageId::TRANSLITERATION_ACTIVE) << "\n";

        // Collect surname and names fields separately, transliterate each vector,
        // then write back.
        std::vector<std::string> surnames;
        std::vector<std::string> given_names;
        surnames.reserve(entries.size());
        given_names.reserve(entries.size());
        for (const PhonebookEntry& entry : entries)
        {
            surnames.push_back(entry.surname);
            given_names.push_back(entry.given_names);
        }

        const std::vector<std::string> ascii_surnames    = transliterateNamesToAscii(surnames);
        const std::vector<std::string> ascii_given_names = transliterateNamesToAscii(given_names);

        for (std::size_t index = 0; index < entries.size(); ++index)
        {
            entries[index].surname     = ascii_surnames[index];
            entries[index].given_names = ascii_given_names[index];
        }
    }

    RealSCardApi    real_api(pcsc.cardHandle(), pcsc.activeProtocol());
    SimFilesystem   sim_filesystem(real_api);
    sim_filesystem.setDebug(options.debug);

    const CardType card_type = detectAndAnnounceCardType(pcsc, options);
    sim_filesystem.setCardType(card_type);

    printPinStatus(sim_filesystem);
    authenticateIfNeeded(sim_filesystem, options);

    const bool   is_usim = (card_type == CardType::USIM);
    SimPhonebook phonebook(sim_filesystem, is_usim);
    const PhonebookEfType ef_type = resolveEfType(options.ef_type_string);

    if (!options.wet_run)
    {
        std::cout << msg(MessageId::DRY_RUN_WRITE_SKIPPED) << "\n";
    }
    else
    {
        std::cout << msg(MessageId::WET_RUN_WRITE_ACTIVE) << "\n";
    }

    std::cout << msg(MessageId::WRITING_PHONEBOOK) << "\n";
    phonebook.writePhonebook(entries,
                             ef_type,
                             /*dry_run=*/!options.wet_run,
                             options.ascii_only,
                             /*use_ext1=*/is_usim && !options.adf_only);

    const int written_count = static_cast<int>(
        std::count_if(entries.begin(), entries.end(),
                      [](const PhonebookEntry& e) { return !e.is_empty; }));

    std::cout << msgf(MessageId::PHONEBOOK_WRITE_COMPLETE, written_count) << "\n";

    printPhonebookCapacity(phonebook, written_count);
}

// ---------------------------------------------------------------------------
// PIN enable / disable operation
// ---------------------------------------------------------------------------

/**
 * @brief Enable or disable PIN1 on the SIM card.
 *
 * Obtains the current PIN either from @p opts.pin (command-line) or by
 * prompting interactively, then calls SimFilesystem::enablePin() or
 * disablePin() as requested by the flags in @p opts.
 *
 * Both the command-line PIN copy and the local working copy are securely
 * erased immediately after use.
 *
 * @param options  Parsed program options; opts.pin is erased after use.
 * @param pcsc     Connected PcscManager.
 */
static void performPinToggleOperation(ProgramOptions& options, PcscManager& pcsc)
{
    RealSCardApi  real_api(pcsc.cardHandle(), pcsc.activeProtocol());
    SimFilesystem sim_filesystem(real_api);
    sim_filesystem.setDebug(options.debug);

    const CardType card_type = detectAndAnnounceCardType(pcsc, options);
    sim_filesystem.setCardType(card_type);

    // Check current PIN state to give a clear error when the operation
    // would be a no-op (PIN already enabled / already disabled).
    const bool pin_currently_required = sim_filesystem.isPinRequired(0x01);
    if (options.enable_pin && pin_currently_required)
    {
        throw SimException(msg(MessageId::PIN_ALREADY_ENABLED));
    }
    if (options.disable_pin && !pin_currently_required)
    {
        throw SimException(msg(MessageId::PIN_ALREADY_DISABLED));
    }

    // Obtain the PIN (command-line value or interactive prompt).
    std::string effective_pin;
    if (!options.pin.empty())
    {
        effective_pin = options.pin;
        secureErase(options.pin);
    }
    else
    {
        effective_pin = promptForPin();
    }

    // Validate format before touching the card.
    if (!sim_filesystem.validatePin(effective_pin))
    {
        secureErase(effective_pin);
        throw SimException(msg(MessageId::INVALID_PIN_FORMAT));
    }

    if (options.enable_pin)
    {
        sim_filesystem.enablePin(0x01, effective_pin);
        std::cout << msg(MessageId::PIN_ENABLED) << "\n";
    }
    else
    {
        sim_filesystem.disablePin(0x01, effective_pin);
        std::cout << msg(MessageId::PIN_DISABLED) << "\n";
    }

    secureErase(effective_pin);
}

// ---------------------------------------------------------------------------
// Locate messages directory relative to the executable
// ---------------------------------------------------------------------------

/**
 * @brief Determine the messages directory path.
 *
 * Looks first in the directory explicitly specified in options, then next to
 * the running executable, then falls back to the current working directory.
 *
 * @param options  Parsed program options.
 * @param argv0    The executable path (argv[0]).
 * @return         Path to the messages directory to pass to MessageCatalogue.
 */
[[nodiscard]] static std::string resolveMessagesDirectory(const ProgramOptions& options,
                                                           const char*           argv0)
{
    // Explicit override always wins.
    if (options.messages_dir_overridden)
    {
        return options.messages_dir;
    }

    // Try: directory containing the executable + "/messages"
    // (development / uninstalled layout: ./simcm  →  ./messages/)
    try
    {
        const std::filesystem::path executable_path =
            std::filesystem::canonical(std::filesystem::path(argv0));
        const std::filesystem::path sibling_messages =
            executable_path.parent_path() / "messages";

        if (std::filesystem::is_directory(sibling_messages))
        {
            return sibling_messages.string();
        }

        // Try: <executable-parent>/../share/simcm/messages
        // (installed layout: /usr/bin/simcm  →  /usr/share/simcm/messages/)
        const std::filesystem::path install_messages =
            executable_path.parent_path().parent_path() / "share" / "simcm" / "messages";

        if (std::filesystem::is_directory(install_messages))
        {
            return install_messages.string();
        }
    }
    catch (const std::filesystem::filesystem_error&)
    {
        // Ignore and fall through to compile-time install path.
    }

    // Try the install path baked in at compile time (set by CMakeLists.txt).
#ifdef SIMCM_INSTALL_MESSAGES_DIR
    {
        const std::filesystem::path compiled_path(SIMCM_INSTALL_MESSAGES_DIR);
        if (std::filesystem::is_directory(compiled_path))
        {
            return compiled_path.string();
        }
    }
#endif

    // Last resort: relative "messages" from the current working directory.
    return "messages";
}

} // namespace simcm

// ---------------------------------------------------------------------------
// main()
// ---------------------------------------------------------------------------

int main(int argc, char* argv[])
{
    using namespace simcm;

    // ------------------------------------------------------------------
    // 1. Parse arguments (before message catalogue so we can get
    //    --messages-dir if the user overrides it).
    // ------------------------------------------------------------------
    ProgramOptions options = parseArguments(argc, argv);

    // ------------------------------------------------------------------
    // 1a. Initialise locale from the environment.
    //     Must happen before any call to transliterateToAscii() so that
    //     iconv //TRANSLIT uses the user's LC_CTYPE / LANG setting rather
    //     than the default "C" locale (which has no transliteration tables).
    // ------------------------------------------------------------------
    if (std::setlocale(LC_CTYPE, "") == nullptr)
    {
        // This warning is intentionally hardcoded in English because the
        // message catalogue has not been initialised yet at this point -
        // resolveMessagesDirectory() and MessageCatalogue::initialise() are
        // called further below.  Using msg()/msgf() here would trigger
        // catalogue initialisation with the wrong (default) directory.
        std::cerr << "simcm: warning: setlocale(LC_CTYPE, \"\") failed"
                     " - transliteration may not work correctly.\n";
    }

    // Zero the PIN from argv immediately so it does not linger in /proc/self/cmdline.
    // This covers --pin used with any operation mode (--input, --output, --enable-pin,
    // --disable-pin).
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (std::string_view(argv[i]) == "--pin")
        {
            volatile char* p = argv[i + 1];
            while (*p != '\0') { *p++ = '\0'; }
            break;
        }
    }

    // ------------------------------------------------------------------
    // 2. Initialise message catalogue.
    // ------------------------------------------------------------------
    const std::string messages_directory =
        resolveMessagesDirectory(options, argv[0]);

    MessageCatalogue::instance().initialise(messages_directory);

    // ------------------------------------------------------------------
    // 3. Help / no-args path (no PC/SC needed).
    // ------------------------------------------------------------------
    if (options.show_help)
    {
        printHelp();
        return EXIT_SUCCESS;
    }

    if (options.show_version)
    {
        std::cout << msg(MessageId::VERSION_INFO) << "\n";
        return EXIT_SUCCESS;
    }

    // ------------------------------------------------------------------
    // 4. Establish PC/SC context (needed for all remaining operations).
    // ------------------------------------------------------------------
    PcscManager pcsc;

    try
    {
        pcsc.establishContext();
    }
    catch (const PcscException& exception)
    {
        std::cerr << msg(MessageId::PCSC_SERVICE_NOT_RUNNING) << "\n"
                  << exception.what() << "\n";
        return EXIT_FAILURE;
    }

    // ------------------------------------------------------------------
    // 5. --show-readers: enumerate and exit.
    // ------------------------------------------------------------------
    if (options.show_readers)
    {
        try
        {
            showReaders(pcsc);
        }
        catch (const PcscException& exception)
        {
            std::cerr << exception.what() << "\n";
            pcsc.releaseContext();
            return EXIT_FAILURE;
        }
        pcsc.releaseContext();
        return EXIT_SUCCESS;
    }

    // ------------------------------------------------------------------
    // 6. Connect to the selected reader.
    // ------------------------------------------------------------------
    try
    {
        const auto readers = pcsc.enumerateReaders();

        if (readers.empty())
        {
            std::cerr << msg(MessageId::NO_READERS_FOUND) << "\n";
            pcsc.releaseContext();
            return EXIT_FAILURE;
        }

        const int max_reader_index = static_cast<int>(readers.size()) - 1;
        if (options.reader_index < 0 || options.reader_index > max_reader_index)
        {
            std::cerr << msgf(MessageId::READER_INDEX_OUT_OF_RANGE,
                              options.reader_index, max_reader_index) << "\n";
            pcsc.releaseContext();
            return EXIT_FAILURE;
        }

        std::cout << msgf(MessageId::CONNECTING_TO_READER,
                          readers[static_cast<std::size_t>(options.reader_index)]
                              .name.c_str()) << "\n";

        pcsc.connectToReader(options.reader_index);
    }
    catch (const PcscException& exception)
    {
        std::cerr << exception.what() << "\n";
        pcsc.releaseContext();
        return EXIT_FAILURE;
    }

    // ------------------------------------------------------------------
    // 7. Perform the requested operation.
    // ------------------------------------------------------------------
    int exit_code = EXIT_SUCCESS;

    try
    {
        // Reject the ambiguous combination --input + --output up front so
        // the user gets an explicit error rather than having --input silently
        // ignored (--output would otherwise take priority in the else-if chain).
        if (!options.output_csv.empty() && !options.input_csv.empty())
        {
            std::cerr << msgf(MessageId::CONFLICTING_OPTIONS,
                              "--input", "--output") << "\n";
            pcsc.disconnect();
            pcsc.releaseContext();
            return EXIT_FAILURE;
        }

        // Reject the ambiguous combination --enable-pin + --disable-pin.
        if (options.enable_pin && options.disable_pin)
        {
            std::cerr << msg(MessageId::CONFLICTING_PIN_OPTIONS) << "\n";
            pcsc.disconnect();
            pcsc.releaseContext();
            return EXIT_FAILURE;
        }

        if (!options.output_csv.empty())
        {
            performReadOperation(options, pcsc);
        }
        else if (!options.input_csv.empty())
        {
            performWriteOperation(options, pcsc);
        }
        else if (options.enable_pin || options.disable_pin)
        {
            performPinToggleOperation(options, pcsc);
        }
    }
    catch (const SimException& exception)
    {
        std::cerr << "SIM error: " << exception.what() << "\n";
        exit_code = EXIT_FAILURE;
    }
    catch (const PcscException& exception)
    {
        std::cerr << "PC/SC error: " << exception.what() << "\n";
        exit_code = EXIT_FAILURE;
    }
    catch (const std::runtime_error& exception)
    {
        std::cerr << "Error: " << exception.what() << "\n";
        exit_code = EXIT_FAILURE;
    }

    // ------------------------------------------------------------------
    // 8. Clean up.
    // ------------------------------------------------------------------

    // Defense-in-depth: erase PIN from memory if not already cleared by
    // authenticateIfNeeded().  The empty() check is intentional —
    // authenticateIfNeeded() zeroes and clears options.pin after use,
    // making this a no-op in the normal success path.
    // explicit_bzero is guaranteed not to be elided as a dead-store by the
    // compiler or linker, unlike std::fill or a plain loop.
    if (!options.pin.empty())
    {
        explicit_bzero(options.pin.data(), options.pin.size());
        options.pin.clear();
    }

    pcsc.disconnect();
    pcsc.releaseContext();

    return exit_code;
}
