/**
 * @file sim_filesystem.hpp
 * @brief SIM card filesystem access: MF/DF/EF traversal, APDU execution,
 *        status word decoding.
 *
 * Implements the minimal subset of ETSI TS 102 221 (UICC) and
 * ETSI TS 151 011 (GSM SIM) required to:
 *  - SELECT files by file identifier (FID) or path.
 *  - READ/UPDATE records in linear-fixed EFs.
 *  - Decode all defined status words (SW1/SW2).
 *  - Detect record length and record count from the FCI (File Control Information).
 *
 * References:
 *  - ETSI TS 102 221 v16 - UICC-Terminal Interface
 *  - ETSI TS 151 011 v4   - GSM SIM Application Specification
 *  - ETSI TS 131 102 v16 - USIM Application Specification
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "card_type.hpp"
#include "iscard_api.hpp"

namespace simcm {

// ---------------------------------------------------------------------------
// Constant file identifiers used by simcm
// ---------------------------------------------------------------------------

/**
 * @brief Well-known SIM/USIM file identifiers (FIDs).
 *
 * Values from ETSI TS 151 011 clause 10 and ETSI TS 131 102 clause 4.
 */
namespace SimFileId
{
    // Master File and Dedicated Files
    constexpr uint16_t MF              = 0x3F00; ///< Master File
    constexpr uint16_t DF_TELECOM      = 0x7F10; ///< DF Telecom
    constexpr uint16_t DF_GSM          = 0x7F20; ///< DF GSM (SIM)
    constexpr uint16_t ADF_USIM        = 0x7FFF; ///< USIM Application DF (well-known short FID per TS 131 102 §4.2)

    // Elementary Files under DF_TELECOM / ADF_USIM
    constexpr uint16_t EF_ADN          = 0x6F3A; ///< Abbreviated Dialling Numbers
    constexpr uint16_t EF_FDN          = 0x6F3B; ///< Fixed Dialling Numbers
    constexpr uint16_t EF_SDN          = 0x6F49; ///< Service Dialling Numbers
    constexpr uint16_t EF_EXT1         = 0x6F4A; ///< Extension 1 (for ADN)
    constexpr uint16_t EF_EXT2         = 0x6F4B; ///< Extension 2 (for FDN)
    constexpr uint16_t EF_EXT3         = 0x6F4C; ///< Extension 3 (for SDN)
    constexpr uint16_t EF_PBR          = 0x4F30; ///< USIM Phone Book Reference
}

// ---------------------------------------------------------------------------
// APDU construction helpers
// ---------------------------------------------------------------------------

/**
 * @brief Represents a complete APDU command (header + optional body).
 */
struct ApduCommand
{
    uint8_t  cla;                   ///< Class byte
    uint8_t  ins;                   ///< Instruction byte
    uint8_t  p1;                    ///< Parameter 1
    uint8_t  p2;                    ///< Parameter 2
    std::vector<uint8_t> data;      ///< Command data (Lc + body), may be empty
    uint8_t  le;                    ///< Expected response length (0 = none / use 0xFF)
    bool     has_le;                ///< True when Le byte should be appended
};

/**
 * @brief Represents a parsed APDU response.
 */
struct ApduResponse
{
    std::vector<uint8_t> data;      ///< Response body (may be empty)
    uint8_t              sw1;       ///< Status word byte 1
    uint8_t              sw2;       ///< Status word byte 2

    /** @brief Combined status word as 16-bit value. */
    [[nodiscard]] uint16_t statusWord() const noexcept
    {
        return static_cast<uint16_t>((static_cast<uint16_t>(sw1) << 8) | sw2);
    }

    /** @brief True when the command succeeded (SW = 90 00 or 61 xx). */
    [[nodiscard]] bool isSuccess() const noexcept
    {
        return sw1 == 0x90 || sw1 == 0x61;
    }
};

// ---------------------------------------------------------------------------
// File properties decoded from FCI / FCP TLV
// ---------------------------------------------------------------------------

/**
 * @brief File type as encoded in the SIM filesystem.
 */
enum class SimFileType
{
    TRANSPARENT,        ///< EF - transparent (binary)
    LINEAR_FIXED,       ///< EF - linear fixed records
    CYCLIC,             ///< EF - cyclic records
    DEDICATED,          ///< DF or ADF
    UNKNOWN
};

/**
 * @brief Properties of a selected EF as decoded from the FCI/FCP template.
 */
struct FileProperties
{
    uint16_t    file_id;            ///< File identifier
    SimFileType file_type;          ///< Transparent / linear / cyclic / DF
    uint16_t    file_size;          ///< Total file size in bytes
    uint16_t    record_length;      ///< Length of one record (0 for transparent EF)
    uint16_t    number_of_records;  ///< Number of records (0 for transparent EF)
};

// ---------------------------------------------------------------------------
// SimFilesystem
// ---------------------------------------------------------------------------

/**
 * @brief Provides high-level access to the SIM card filesystem.
 *
 * Relies on an already-established PCSC connection supplied via an
 * ISCardApi reference.  In production code pass a RealSCardApi wrapping
 * the active SCARDHANDLE; in unit tests pass a MockSCardApi.
 */
class SimFilesystem
{
public:
    /**
     * @param card_api   Concrete ISCardApi implementation owning the card
     *                   handle and the active protocol.  The reference must
     *                   remain valid for the lifetime of this object.
     */
    explicit SimFilesystem(ISCardApi& card_api);

    // -----------------------------------------------------------------------
    // File selection
    // -----------------------------------------------------------------------

    /**
     * @brief SELECT a file by its 2-byte FID.
     *
     * Sends the SELECT APDU (ETSI TS 102 221 clause 11.1.1).
     *
     * @param file_id        16-bit file identifier.
     * @param return_fci     When true, request File Control Information (FCI).
     * @return               Parsed APDU response including FCI body if requested.
     * @throws SimException  On APDU failure or card error.
     */
    [[nodiscard]] ApduResponse selectByFileId(uint16_t file_id,
                                              bool return_fci = true);

    /**
     * @brief SELECT a file by absolute path (sequence of FIDs from MF).
     *
     * @param path           Vector of FIDs from MF downward.
     * @param return_fci     When true, request FCI on the last SELECT.
     * @return               FCI response of the final selected file.
     * @throws SimException  On any step failure.
     */
    [[nodiscard]] ApduResponse selectByPath(const std::vector<uint16_t>& path,
                                            bool return_fci = true);

    // -----------------------------------------------------------------------
    // File property parsing
    // -----------------------------------------------------------------------

    /**
     * @brief Parse the FCI / FCP TLV template returned by a SELECT command.
     *
     * Supports both GSM SIM format (TS 151 011) and UICC format (TS 102 221).
     *
     * @param fci_data  Response body from a SELECT with FCI return.
     * @return          Decoded FileProperties.
     */
    [[nodiscard]] static FileProperties parseFci(
        const std::vector<uint8_t>& fci_data);

    // -----------------------------------------------------------------------
    // Record operations
    // -----------------------------------------------------------------------

    /**
     * @brief READ RECORD - read a single record from the currently selected
     *        linear-fixed EF (ETSI TS 102 221 clause 11.1.5).
     *
     * @param record_number  1-based record number.
     * @param record_length  Expected record length in bytes.
     * @param record_count   Total number of records (used for logging/validation).
     * @return               Record data bytes.
     * @throws SimException  On APDU failure.
     */
    [[nodiscard]] std::vector<uint8_t> readRecord(uint16_t record_number,
                                                   uint16_t record_length,
                                                   uint16_t record_count = 0);

    /**
     * @brief UPDATE RECORD - write a single record in the currently selected
     *        linear-fixed EF (ETSI TS 102 221 clause 11.1.6).
     *
     * @param record_number  1-based record number.
     * @param record_data    Bytes to write (must equal record_length of EF).
     * @param record_count   Total number of records (used for logging/validation).
     * @throws SimException  On APDU failure.
     */
    void updateRecord(uint16_t record_number,
                      const std::vector<uint8_t>& record_data,
                      uint16_t record_count = 0);

    // -----------------------------------------------------------------------
    // Transactions
    // -----------------------------------------------------------------------

    /**
     * @brief Begin an exclusive PC/SC transaction on the card.
     *
     * Must be paired with endTransaction().  Throws SimException on failure.
     */
    void beginTransaction();

    /**
     * @brief End the exclusive PC/SC transaction begun by beginTransaction().
     *
     * Throws SimException on failure.
     */
    void endTransaction();

    // -----------------------------------------------------------------------
    // PIN management
    // -----------------------------------------------------------------------

    /**
     * @brief Determine whether a PIN (CHV) verification is required.
     *
     * Sends a side-effect-free SELECT MF (FID 0x3F00) and inspects the
     * card's response to read the current PIN enabled/disabled state
     * without sending any VERIFY CHV — so no retry counter is consumed.
     *
     * **UICC / USIM cards (ETSI TS 102 221 §11.1.1.4):**
     * The SELECT MF response contains an FCP TLV (outer tag 0x62).
     * Nested inside is a PinStatusTemplate_DO (tag 0xC6), which itself
     * contains KeyReference (tag 0x83) and PS_DO (tag 0x90) sub-TLVs.
     * The function finds the 0x83 entry whose value equals @p chv_id and
     * checks the corresponding bit in the 0x90 bitmask:
     *  - bit set   → PIN **enabled** → returns @c true
     *  - bit clear → PIN **disabled** → returns @c false
     *
     * **GSM SIM / 2G cards (ETSI TS 151 011 §9.2.1 / §9.3):**
     * The SELECT MF response is a fixed-format 22+ byte block.
     * Byte 17 (0-indexed) holds the CHV1 status byte: bit 7 = 1 means
     * the CHV is enabled; bit 7 = 0 means it is disabled.
     * (Only chv_id == 0x01 / CHV1 is supported via this path; CHV2 at
     * byte 19 is read if chv_id == 0x02.)
     *
     * **Safe default:** if the PinStatusTemplate_DO tag (0xC6) is absent
     * from the UICC FCP, or if parsing fails for any reason, the function
     * returns @c true (assume PIN required).  This prevents silent
     * authentication bypass on cards whose SELECT MF response is unusual.
     *
     * @param chv_id  CHV identifier: 0x01 = PIN1, 0x02 = PIN2.
     * @return        @c true  when PIN verification is required before
     *                accessing protected files; @c false when the PIN has
     *                been disabled via DISABLE CHV and no verification is
     *                needed.
     * @throws SimException  If the SELECT MF APDU itself fails (e.g. card
     *                       removed, transmission error).
     */
    [[nodiscard]] bool isPinRequired(uint8_t chv_id);

    /**
     * @brief Verify PIN (CHV) - ETSI TS 102 221 clause 11.1.9 /
     *        ETSI TS 151 011 clause 9.2.12.
     *
     * Sends a VERIFY CHV APDU (CLA=00, INS=20, P1=00, P2=chv_id).
     * The PIN is supplied as ASCII digits; it is padded with 0xFF bytes
     * to exactly 8 bytes before transmission, as required by the spec.
     *
     * This function must only be called after isPinRequired() has confirmed
     * that the PIN is enabled.  Callers must not call verifyPin() when the
     * PIN is disabled; the card will reject the attempt with SW 6984.
     *
     * @param chv_id  CHV identifier: 0x01 = PIN1, 0x02 = PIN2.
     * @param pin     ASCII PIN string (typically 4-8 digits).
     * @throws SimException  On wrong PIN (SW 63Cx, reports remaining retries),
     *                       blocked PIN (SW 6983), referenced data invalidated
     *                       (SW 6984 — PIN is disabled, verifyPin() must not
     *                       have been called), or any other non-9000 SW.
     */
    void verifyPin(uint8_t chv_id, const std::string& pin);

    /**
     * @brief Validate PIN format: 4–8 ASCII decimal digits.
     *
     * Does not communicate with the card.  Call this before verifyPin(),
     * enablePin(), or disablePin() to surface format errors early with a
     * user-friendly message rather than a cryptic APDU error.
     *
     * @param pin  PIN string to validate.
     * @return     True when the PIN is 4–8 characters, all '0'–'9'.
     */
    [[nodiscard]] bool validatePin(const std::string& pin) const;

    /**
     * @brief Query remaining PIN retry attempts without consuming one.
     *
     * Sends a VERIFY CHV APDU with no data (Lc absent).  Per ETSI TS 102 221
     * clause 11.1.9 a zero-length VERIFY returns SW 63Cx (retries remaining)
     * or SW 9000 (PIN already verified this session) without decrementing the
     * counter.  This function is only meaningful when isPinRequired() has
     * already confirmed the PIN is enabled; callers must gate on that first.
     *
     * @param chv_id  CHV identifier: 0x01 = PIN1, 0x02 = PIN2.
     * @return        Remaining retry count (0–15) on SW 63Cx;
     *                -1 when PIN has already been verified this session (SW 9000);
     *                -2 on any other unexpected SW (including SW 6984, which
     *                should not occur when isPinRequired() confirmed PIN is enabled).
     * @throws SimException  On PIN blocked (SW 6983).
     */
    [[nodiscard]] int queryPinRetries(uint8_t chv_id);

    /**
     * @brief Enable PIN (CHV) - ETSI TS 102 221 clause 11.1.12 /
     *        ETSI TS 151 011 clause 9.2.10.
     *
     * Sends an ENABLE CHV APDU (CLA=00, INS=28, P1=00, P2=chv_id).
     * The current PIN must be supplied to authorise the change.
     * The PIN is padded with 0xFF bytes to exactly 8 bytes before transmission.
     *
     * After this call the card will require PIN verification before granting
     * access to protected files.
     *
     * @param chv_id  CHV identifier: 0x01 = PIN1, 0x02 = PIN2.
     * @param pin     Current PIN as an ASCII digit string (typically 4-8 digits).
     * @throws SimException  On wrong PIN (SW 63Cx), blocked PIN (SW 6983),
     *                       or any other non-9000 status word.
     */
    void enablePin(uint8_t chv_id, const std::string& pin);

    /**
     * @brief Disable PIN (CHV) - ETSI TS 102 221 clause 11.1.11 /
     *        ETSI TS 151 011 clause 9.2.9.
     *
     * Sends a DISABLE CHV APDU (CLA=00, INS=26, P1=00, P2=chv_id).
     * The current PIN must be supplied to authorise the change.
     * The PIN is padded with 0xFF bytes to exactly 8 bytes before transmission.
     *
     * After this call the card will no longer require PIN verification.
     * Not all SIM/USIM cards support PIN disable; those that do not will
     * return SW 6985 (conditions of use not satisfied).
     *
     * @param chv_id  CHV identifier: 0x01 = PIN1, 0x02 = PIN2.
     * @param pin     Current PIN as an ASCII digit string (typically 4-8 digits).
     * @throws SimException  On wrong PIN (SW 63Cx), blocked PIN (SW 6983),
     *                       PIN disable not allowed (SW 6985),
     *                       or any other non-9000 status word.
     */
    void disablePin(uint8_t chv_id, const std::string& pin);

    // -----------------------------------------------------------------------
    // Debug mode
    // -----------------------------------------------------------------------

    /**
     * @brief Enable or disable raw APDU tracing to stderr.
     *
     * When enabled, every outgoing APDU and every incoming response
     * (including SW1/SW2) is printed as a hex dump to @c stderr.
     * Intended for developer diagnostics; output is always in English.
     *
     * @param enable  True to enable debug output, false to suppress it.
     */
    void setDebug(bool enable) noexcept;

    /**
     * @brief Return the current debug-mode flag.
     *
     * @return  True when APDU tracing is enabled.
     */
    [[nodiscard]] bool debug() const noexcept;

    /**
     * @brief Set the detected card type so that SELECT commands use the
     *        correct P2 byte for the card family.
     *
     * Must be called after PcscManager::detectCardType() and before any
     * selectByFileId() / selectByPath() calls that request FCI.
     *
     * UICC / USIM cards (CardType::USIM) require P2 = 0x04 (return FCI
     * template, ETSI TS 102 221 §11.1.1).  Legacy GSM SIM cards
     * (CardType::SIM / UNKNOWN) require P2 = 0x00 (return FCI, GSM
     * TS 151 011 §9.2.1); they reject P2 = 0x04 with SW 6A 86.
     *
     * @param type  Detected card type.
     */
    void setCardType(CardType type) noexcept;

    // -----------------------------------------------------------------------
    // Status word utilities
    // -----------------------------------------------------------------------

    /**
     * @brief Return a human-readable description of a status word.
     *
     * Covers all status words defined in ETSI TS 102 221 clause 10.2.1.
     *
     * @param sw1  Status word byte 1.
     * @param sw2  Status word byte 2.
     * @return     Descriptive string.
     */
    [[nodiscard]] static std::string describeStatusWord(uint8_t sw1, uint8_t sw2);

    // -----------------------------------------------------------------------
    // Low-level APDU transmission
    // -----------------------------------------------------------------------

    /**
     * @brief Transmit a raw APDU and return the parsed response.
     *
     * Handles T=0 GET RESPONSE chaining (SW1=61) automatically.
     *
     * @param command  APDU to transmit.
     * @return         Parsed response.
     * @throws SimException  On pcsclite-level transmission failure.
     */
    [[nodiscard]] ApduResponse transmitApdu(const ApduCommand& command);

    /**
     * @brief Transmit a raw byte vector as an APDU.
     *
     * @param apdu_bytes  Raw APDU bytes.
     * @return            Parsed response.
     */
    [[nodiscard]] ApduResponse transmitRaw(const std::vector<uint8_t>& apdu_bytes);

private:
    /**
     * @brief Issue GET RESPONSE to retrieve pending data (T=0 protocol).
     *
     * @param expected_length  Number of bytes to retrieve (SW2 from SW1=61).
     * @return                 Response data.
     */
    [[nodiscard]] ApduResponse getResponse(uint8_t expected_length);

    /**
     * @brief Assemble an APDU byte vector from an ApduCommand struct.
     */
    [[nodiscard]] static std::vector<uint8_t> buildApduBytes(
        const ApduCommand& command);

    /**
     * @brief Shared CHV enable/disable helper.
     *
     * Builds and transmits a single ENABLE CHV or DISABLE CHV APDU and
     * handles all response status words uniformly.  The only difference
     * between enablePin() and disablePin() is the instruction byte and
     * whether SW 6985 (conditions of use not satisfied) is checked.
     *
     * @param ins           Instruction byte (APDU_INS_ENABLE_CHV or
     *                      APDU_INS_DISABLE_CHV).
     * @param chv_id        CHV identifier: 0x01 = PIN1, 0x02 = PIN2.
     * @param pin           Current PIN as an ASCII digit string.
     * @param check_6985    When true, throw on SW 6985 with
     *                      MessageId::PIN_DISABLE_NOT_ALLOWED.
     */
    void pinOperation(uint8_t ins, uint8_t chv_id,
                      const std::string& pin, bool check_6985);

    ISCardApi&              card_api_;  ///< Injected API (real or mock)
    bool                    debug_{ false };  ///< True when APDU tracing is enabled
    CardType                card_type_{ CardType::UNKNOWN };  ///< Card family (set via setCardType())
};

// ---------------------------------------------------------------------------
// Exception type for SIM filesystem errors
// ---------------------------------------------------------------------------

/**
 * @brief Exception thrown for SIM-level errors (bad status words, missing files).
 */
class SimException : public std::runtime_error
{
public:
    /**
     * @param description  Human-readable error description.
     * @param sw           Optional 16-bit status word (0 if not applicable).
     */
    explicit SimException(const std::string& description, uint16_t sw = 0)
        : std::runtime_error(description)
        , status_word_(sw)
    {}

    /** @brief The status word that caused this exception (may be 0). */
    [[nodiscard]] uint16_t statusWord() const noexcept { return status_word_; }

private:
    uint16_t status_word_;
};

} // namespace simcm
