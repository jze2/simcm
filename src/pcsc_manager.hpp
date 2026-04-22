/**
 * @file pcsc_manager.hpp
 * @brief PC/SC reader management: enumeration, card connection, ATR retrieval.
 *
 * Wraps the pcsclite API to provide:
 *  - Reader discovery with detailed attributes (vendor name, serial, ATR).
 *  - Index-based reader selection.
 *  - Card connection with protocol negotiation (T=0 / T=1).
 *  - Automatic SIM vs USIM detection via ATR analysis.
 *  - RAII lifecycle management of SCARDCONTEXT and SCARDHANDLE.
 *
 * All pcsclite API calls are error-checked and failures throw
 * PcscException with a detailed human-readable explanation.
 *
 * @see https://pcsclite.apdu.fr/api/group__API.html
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

// pcsclite headers
#include <winscard.h>
#include <reader.h>

// CardType is defined in card_type.hpp (shared between PcscManager and
// SimFilesystem so that the detected type can be passed to setCardType()).
#include "card_type.hpp"

namespace simcm {

// ---------------------------------------------------------------------------
// Exception type
// ---------------------------------------------------------------------------

/**
 * @brief Exception thrown when any PC/SC operation fails.
 *
 * Carries the failing function name, the pcsclite error code, and the
 * human-readable error description returned by pcsc_stringify_error().
 */
class PcscException : public std::runtime_error
{
public:
    /**
     * @param function_name   Name of the pcsclite function that failed.
     * @param error_code      LONG error code returned by the function.
     */
    PcscException(const std::string& function_name, LONG error_code);

    /** @brief The raw pcsclite error code. */
    [[nodiscard]] LONG errorCode() const noexcept { return error_code_; }

private:
    LONG error_code_;
};

// ---------------------------------------------------------------------------
// Reader information structure
// ---------------------------------------------------------------------------

/**
 * @brief Describes a single PC/SC reader and the card currently inserted in it.
 */
struct ReaderInfo
{
    int         index;              ///< Zero-based index assigned by simcm.
    std::string name;               ///< Reader name as reported by pcsclite.
    std::string vendor_name;        ///< Vendor name from SCARD_ATTR_VENDOR_NAME.
    std::string serial_number;      ///< Serial from SCARD_ATTR_VENDOR_IFD_SERIAL_NO.
    std::string atr_hex;            ///< ATR as uppercase hex string, or empty if no card.
    bool        card_present;       ///< True when a card is inserted.
};

// ---------------------------------------------------------------------------
// PcscManager
// ---------------------------------------------------------------------------

/**
 * @brief Manages the PC/SC context, reader list, and active card connection.
 *
 * Typical usage:
 * @code
 * PcscManager pcsc;
 * pcsc.establishContext();
 * auto readers = pcsc.enumerateReaders();
 * pcsc.connectToReader(0);
 * // ... use sim_filesystem ...
 * pcsc.disconnect();
 * pcsc.releaseContext();
 * @endcode
 */
class PcscManager
{
public:
    PcscManager();
    ~PcscManager();

    // Non-copyable, non-movable (owns OS handles)
    PcscManager(const PcscManager&)            = delete;
    PcscManager& operator=(const PcscManager&) = delete;
    PcscManager(PcscManager&&)                 = delete;
    PcscManager& operator=(PcscManager&&)      = delete;

    // -----------------------------------------------------------------------
    // Context management
    // -----------------------------------------------------------------------

    /**
     * @brief Establish a connection to the PC/SC Resource Manager.
     *
     * Must be called before any other method.
     * @throws PcscException on failure.
     */
    void establishContext();

    /**
     * @brief Release the PC/SC context and free all associated resources.
     */
    void releaseContext();

    // -----------------------------------------------------------------------
    // Reader enumeration
    // -----------------------------------------------------------------------

    /**
     * @brief Enumerate all available PC/SC readers.
     *
     * Queries pcsclite for reader names, then for each reader attempts to
     * retrieve vendor name, serial number, and ATR.
     *
     * @return Vector of ReaderInfo structs, ordered by pcsclite discovery.
     * @throws PcscException if SCardListReaders fails.
     */
    [[nodiscard]] std::vector<ReaderInfo> enumerateReaders();

    // -----------------------------------------------------------------------
    // Card connection
    // -----------------------------------------------------------------------

    /**
     * @brief Connect to the card in the reader identified by @p reader_index.
     *
     * Negotiates T=0 or T=1 automatically.
     *
     * @param reader_index  Zero-based index from enumerateReaders().
     * @throws PcscException if the connection fails.
     * @throws std::out_of_range if index is invalid.
     */
    void connectToReader(int reader_index);

    /**
     * @brief Disconnect from the currently connected card.
     *
     * Safe to call even if not connected.
     */
    void disconnect();

    // -----------------------------------------------------------------------
    // Card type detection
    // -----------------------------------------------------------------------

    /**
     * @brief Detect whether the inserted card is a SIM or USIM.
     *
     * Uses three strategies in order of increasing invasiveness:
     *
     *  1. **ATR analysis** (non-destructive) — searches the card's ATR
     *     historical bytes for the UICC compact-TLV marker {0x80, 0x31}
     *     per ETSI TS 102 221 Annex F.  No APDU is sent, so the card
     *     state is never disturbed.
     *
     *  2. **AID SELECT probe** — sends SELECT by AID for the USIM ADF
     *     (AID: A0 00 00 00 87 10 02, 3GPP TS 31.102) with CLA=0x00.
     *     Only reached when ATR analysis is inconclusive.  If the card
     *     returns SW 6E/6D/6B xx (CLA/INS/P1P2 not supported), it is
     *     identified as a 2G GSM SIM and a warm reset is issued via
     *     SCardReconnect to restore the card to a known-good state
     *     (some old 2G SIMs enter a fault state on unexpected CLA bytes).
     *
     *  3. **SELECT MF probe** — sends SELECT MF (FID 0x3F00) with the
     *     UICC-style P2=0x04.  A warm reset is issued after the probe
     *     regardless of outcome so that the card is clean for the
     *     subsequent real SELECT MF issued by SimFilesystem.
     *
     * @return CardType enum value (SIM, USIM, or UNKNOWN).
     */
    [[nodiscard]] CardType detectCardType();

    // -----------------------------------------------------------------------
    // Accessors
    // -----------------------------------------------------------------------

    /** @brief Returns the active SCARDCONTEXT (or 0 if not established). */
    [[nodiscard]] SCARDCONTEXT context()        const noexcept { return card_context_; }

    /** @brief Returns the active SCARDHANDLE (or 0 if not connected). */
    [[nodiscard]] SCARDHANDLE  cardHandle()     const noexcept { return card_handle_; }

    /** @brief Returns the negotiated protocol (SCARD_PROTOCOL_T0/T1). */
    [[nodiscard]] DWORD        activeProtocol() const noexcept { return active_protocol_; }

    /** @brief Returns the name of the currently connected reader. */
    [[nodiscard]] const std::string& connectedReaderName() const noexcept
    {
        return connected_reader_name_;
    }

    /** @brief True if a card context has been established. */
    [[nodiscard]] bool hasContext()    const noexcept { return context_established_; }

    /** @brief True if a card is currently connected. */
    [[nodiscard]] bool isConnected()   const noexcept { return card_connected_; }

private:
    /**
     * @brief Retrieve a string attribute from the reader driver.
     *
     * @param reader_name   Reader name string.
     * @param attribute_id  One of the SCARD_ATTR_* constants.
     * @return              Attribute value as string, or empty on failure.
     */
    [[nodiscard]] std::string readReaderAttribute(const std::string& reader_name,
                                                  DWORD attribute_id);

    /**
     * @brief Retrieve the ATR of the card in @p reader_name as a hex string.
     *
     * @return Hex ATR string, or empty if no card / attribute unsupported.
     */
    [[nodiscard]] std::string readAtrHex(const std::string& reader_name);

    /**
     * @brief Convert a byte buffer to an uppercase hex string.
     *
     * @param data    Pointer to byte array.
     * @param length  Number of bytes.
     * @return        Hex string without separators (e.g. "3B9F9681").
     */
    [[nodiscard]] static std::string bytesToHexString(const BYTE* data,
                                                       DWORD length);

    // Internal state
    SCARDCONTEXT card_context_       { 0 };
    SCARDHANDLE  card_handle_        { 0 };
    DWORD        active_protocol_    { SCARD_PROTOCOL_UNDEFINED };
    bool         context_established_{ false };
    bool         card_connected_     { false };
    std::string  connected_reader_name_;

    /// Cached reader name list, populated by enumerateReaders()
    std::vector<std::string> reader_name_list_;
};

} // namespace simcm
