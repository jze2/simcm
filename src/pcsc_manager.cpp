/**
 * @file pcsc_manager.cpp
 * @brief Implementation of PC/SC reader management.
 */

#include "pcsc_manager.hpp"
#include "messages.hpp"

#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace simcm {

// NOTE: Debug-level messages in this file (e.g. errors formatted inside
// PcscException) are intentionally constructed in English without going
// through the MessageCatalogue.  They are low-level PC/SC diagnostics
// aimed at developers and are not user-facing strings.

// ---------------------------------------------------------------------------
// File-local helpers
// ---------------------------------------------------------------------------

static std::string formatPcscError(LONG error_code)
{
    std::ostringstream ss;
    ss << std::hex << std::uppercase
       << std::setfill('0') << std::setw(8)
       << static_cast<unsigned int>(error_code);
    return ss.str();
}

// ---------------------------------------------------------------------------
// PcscException
// ---------------------------------------------------------------------------

PcscException::PcscException(const std::string& function_name, LONG error_code)
    : std::runtime_error(
          function_name + " failed: " +
          std::string(pcsc_stringify_error(error_code)) +
          " (0x" + formatPcscError(error_code) + ")")
    , error_code_(error_code)
{
}

// ---------------------------------------------------------------------------
// PcscManager constructor / destructor
// ---------------------------------------------------------------------------

PcscManager::PcscManager() = default;

PcscManager::~PcscManager()
{
    // Best-effort cleanup; errors are silently ignored in destructor
    if (card_connected_)
    {
        SCardDisconnect(card_handle_, SCARD_LEAVE_CARD);
        card_connected_ = false;
    }
    if (context_established_)
    {
        SCardReleaseContext(card_context_);
        context_established_ = false;
    }
}

// ---------------------------------------------------------------------------
// Context management
// ---------------------------------------------------------------------------

void PcscManager::establishContext()
{
    const LONG return_value = SCardEstablishContext(SCARD_SCOPE_SYSTEM,
                                                    nullptr,
                                                    nullptr,
                                                    &card_context_);
    if (return_value != SCARD_S_SUCCESS)
    {
        throw PcscException("SCardEstablishContext", return_value);
    }
    context_established_ = true;
}

void PcscManager::releaseContext()
{
    if (!context_established_)
    {
        return;
    }
    SCardReleaseContext(card_context_);
    context_established_ = false;
    card_context_ = 0;
}

// ---------------------------------------------------------------------------
// Reader enumeration
// ---------------------------------------------------------------------------

std::vector<ReaderInfo> PcscManager::enumerateReaders()
{
    // First call: determine the required buffer size
    DWORD required_buffer_length = SCARD_AUTOALLOCATE;
    LPSTR reader_names_buffer    = nullptr;

    LONG return_value = SCardListReaders(card_context_,
                                         nullptr,
                                         reinterpret_cast<LPSTR>(&reader_names_buffer),
                                         &required_buffer_length);

    if (return_value == SCARD_E_NO_READERS_AVAILABLE)
    {
        return {};
    }
    if (return_value != SCARD_S_SUCCESS)
    {
        throw PcscException("SCardListReaders", return_value);
    }

    // Parse the multi-string (NUL-separated, double-NUL terminated) into a vector
    reader_name_list_.clear();
    const char* current_position = reader_names_buffer;
    while (current_position != nullptr && *current_position != '\0')
    {
        reader_name_list_.emplace_back(current_position);
        current_position += std::strlen(current_position) + 1;
    }
    SCardFreeMemory(card_context_, reader_names_buffer);

    // Build ReaderInfo for each reader
    std::vector<ReaderInfo> reader_info_list;
    reader_info_list.reserve(reader_name_list_.size());

    int assigned_index = 0;
    for (const std::string& reader_name : reader_name_list_)
    {
        ReaderInfo info;
        info.index         = assigned_index++;
        info.name          = reader_name;
        info.vendor_name   = readReaderAttribute(reader_name, SCARD_ATTR_VENDOR_NAME);
        info.serial_number = readReaderAttribute(reader_name, SCARD_ATTR_VENDOR_IFD_SERIAL_NO);
        info.atr_hex       = readAtrHex(reader_name);
        info.card_present  = !info.atr_hex.empty();
        reader_info_list.push_back(std::move(info));
    }

    return reader_info_list;
}

// ---------------------------------------------------------------------------
// Card connection
// ---------------------------------------------------------------------------

void PcscManager::connectToReader(int reader_index)
{
    if (reader_name_list_.empty())
    {
        // Enumerate if not already done (result stored in reader_name_list_; ignore return value)
        static_cast<void>(enumerateReaders());
    }

    if (reader_index < 0 ||
        reader_index >= static_cast<int>(reader_name_list_.size()))
    {
        throw std::out_of_range(
            msgf(MessageId::READER_INDEX_OUT_OF_RANGE,
                 reader_index,
                 static_cast<int>(reader_name_list_.size()) - 1));
    }

    connected_reader_name_ = reader_name_list_[static_cast<std::size_t>(reader_index)];

    const LONG return_value = SCardConnect(card_context_,
                                           connected_reader_name_.c_str(),
                                           SCARD_SHARE_SHARED,
                                           SCARD_PROTOCOL_T0 | SCARD_PROTOCOL_T1,
                                           &card_handle_,
                                           &active_protocol_);
    if (return_value != SCARD_S_SUCCESS)
    {
        throw PcscException("SCardConnect", return_value);
    }
    card_connected_ = true;
}

void PcscManager::disconnect()
{
    if (!card_connected_)
    {
        return;
    }
    const LONG return_value = SCardDisconnect(card_handle_, SCARD_LEAVE_CARD);
    if (return_value != SCARD_S_SUCCESS)
    {
        // Log but do not throw from disconnect - caller may be in a cleanup path
        std::cerr << msgf(MessageId::PCSC_DISCONNECT_FAILED,
                          pcsc_stringify_error(return_value),
                          static_cast<unsigned int>(return_value)) << "\n";
    }
    card_connected_  = false;
    card_handle_     = 0;
    active_protocol_ = SCARD_PROTOCOL_UNDEFINED;
}

// ---------------------------------------------------------------------------
// Card type detection
// ---------------------------------------------------------------------------

CardType PcscManager::detectCardType()
{
    if (!card_connected_)
    {
        return CardType::UNKNOWN;
    }

    // ------------------------------------------------------------------
    // Strategy 1: Try SELECT by AID for USIM ADF
    // ETSI TS 102 221 clause 11.1.1 - AID of USIM application
    // AID: A0 00 00 00 87 10 02 (3GPP TS 31.102)
    // ------------------------------------------------------------------
    static const BYTE usim_aid_select_apdu[] = {
        0x00,                               // CLA
        0xA4,                               // INS SELECT
        0x04,                               // P1 = select by AID
        0x0C,                               // P2 = no FCI returned
        0x07,                               // Lc = 7 bytes of AID
        0xA0, 0x00, 0x00, 0x00, 0x87,      // AID bytes 1-5
        0x10, 0x02                          // AID bytes 6-7
    };

    BYTE response_buffer[256] = {};
    DWORD response_length     = sizeof(response_buffer);
    const SCARD_IO_REQUEST* protocol_pci =
        (active_protocol_ == SCARD_PROTOCOL_T0) ? SCARD_PCI_T0 : SCARD_PCI_T1;

    const LONG transmit_return = SCardTransmit(card_handle_,
                                               protocol_pci,
                                               usim_aid_select_apdu,
                                               sizeof(usim_aid_select_apdu),
                                               nullptr,
                                               response_buffer,
                                               &response_length);

    if (transmit_return == SCARD_S_SUCCESS && response_length >= 2)
    {
        const BYTE sw1 = response_buffer[response_length - 2];
        const BYTE sw2 = response_buffer[response_length - 1];

        // 90 00 or 61 xx = success
        if (sw1 == 0x90 || sw1 == 0x61)
        {
            return CardType::USIM;
        }

        // 6A 82 = file not found → definitely not a USIM
        if (sw1 == 0x6A && sw2 == 0x82)
        {
            return CardType::SIM;
        }

        // SW 6B xx / 6D xx / 6E xx: the card did not understand the SELECT
        // command encoding at all (wrong P1/P2, unknown INS, unsupported CLA).
        // These are clear 2G GSM SIM indicators — fall through to ATR analysis
        // rather than incorrectly promoting the card to USIM.
        //
        // SW 62/63/65/69 xx: warning or command-not-allowed — the card parsed
        // the AID SELECT but rejected it for a policy or security reason.
        // The AID was recognised, so treat the card as USIM.
        if (sw1 == 0x6B || sw1 == 0x6D || sw1 == 0x6E)
        {
            // Card does not understand AID SELECT → fall through to ATR analysis.
        }
        else if ((sw1 & 0xF0) == 0x60)
        {
            return CardType::USIM;
        }
    }

    // ------------------------------------------------------------------
    // Strategy 2: ATR analysis
    // GSM SIM ATR historically has specific historical bytes.
    // USIM ATR often contains the compact-TLV "supported protocol" tag
    // 0x31/0x73 in its historical bytes (TS 102 221 clause 11.1.1).
    // ------------------------------------------------------------------
    std::cerr << "detectCardType: Strategy 1 (AID SELECT) inconclusive"
                 " - falling back to ATR analysis.\n";
    BYTE atr_buffer[33] = {};
    DWORD atr_length    = sizeof(atr_buffer);
    char  reader_name_buf[256] = {};
    DWORD reader_name_length   = sizeof(reader_name_buf);
    DWORD card_state         = 0;
    DWORD card_protocol      = 0;

    const LONG status_return = SCardStatus(card_handle_,
                                           reinterpret_cast<LPSTR>(reader_name_buf),
                                           &reader_name_length,
                                           &card_state,
                                           &card_protocol,
                                           atr_buffer,
                                           &atr_length);

    if (status_return == SCARD_S_SUCCESS && atr_length >= 2)
    {
        // Search historical bytes for the UICC compact-TLV indicator.
        // Per ETSI TS 102 221 Annex F, UICC ATRs contain the two-byte
        // sequence {0x80, 0x31} in the historical bytes region, where:
        //   0x80 = category indicator (UICC compact-TLV)
        //   0x31 = life-cycle status + interface byte tag
        // The byte that follows (third byte in the triplet) varies by
        // card profile (e.g. 0x80 for basic UICC, 0xE0 for UICC with
        // extended capabilities).  Requiring an exact third byte of 0x80
        // misses cards that encode 0xE0 or other valid values.
        // Matching {0x80, 0x31} alone is sufficient for UICC detection.
        for (DWORD byte_index = 1; byte_index + 1 < atr_length; ++byte_index)
        {
            if (atr_buffer[byte_index]     == 0x80 &&
                atr_buffer[byte_index + 1] == 0x31)
            {
                return CardType::USIM;
            }
        }
    }

    // ------------------------------------------------------------------
    // Strategy 3: Probe SELECT MF with UICC-style P2=0x04
    // If both Strategy 1 and ATR analysis are inconclusive, try sending
    // SELECT MF (FID 0x3F00) with P2=0x04 (return FCP, UICC style).
    // A card that answers with 90 00 or 61 xx is a UICC; one that
    // answers with 6B 00 / 6A 86 requires P2=0x00 (2G GSM SIM style).
    // ------------------------------------------------------------------
    std::cerr << "detectCardType: ATR analysis also inconclusive"
                 " - trying SELECT MF probe.\n";
    {
        static const BYTE select_mf_uicc[] = {
            0x00,        // CLA
            0xA4,        // INS SELECT
            0x00,        // P1 = select by FID
            0x04,        // P2 = return FCP (UICC / USIM style)
            0x02,        // Lc
            0x3F, 0x00   // FID = MF
        };

        BYTE   probe_buf[256] = {};
        DWORD  probe_len      = sizeof(probe_buf);

        const LONG probe_rv = SCardTransmit(card_handle_,
                                            protocol_pci,
                                            select_mf_uicc,
                                            sizeof(select_mf_uicc),
                                            nullptr,
                                            probe_buf,
                                            &probe_len);

        if (probe_rv == SCARD_S_SUCCESS && probe_len >= 2)
        {
            const BYTE p_sw1 = probe_buf[probe_len - 2];
            // 90 00 or 61 xx → UICC accepts P2=0x04 → treat as USIM
            if (p_sw1 == 0x90 || p_sw1 == 0x61)
            {
                return CardType::USIM;
            }
        }
    }

    std::cerr << "detectCardType: all strategies inconclusive"
                 " - returning UNKNOWN.\n";
    return CardType::UNKNOWN;
}

// ---------------------------------------------------------------------------
// Private helpers
// ---------------------------------------------------------------------------

std::string PcscManager::readReaderAttribute(const std::string& reader_name,
                                             DWORD attribute_id)
{
    // We need a temporary card handle to a reader without a card (SHARE_DIRECT)
    // OR we can use the established handle if we are connected.
    // For enumeration before connect, use a direct connection.
    SCARDHANDLE  temp_handle   = 0;
    DWORD        temp_protocol = 0;
    bool         own_handle    = false;

    SCARDHANDLE handle_to_use = 0;

    if (card_connected_ && connected_reader_name_ == reader_name)
    {
        handle_to_use = card_handle_;
    }
    else
    {
        // Open a transient direct connection to the reader (works even without card)
        const LONG connect_rv = SCardConnect(card_context_,
                                              reader_name.c_str(),
                                              SCARD_SHARE_DIRECT,
                                              0,
                                              &temp_handle,
                                              &temp_protocol);
        if (connect_rv != SCARD_S_SUCCESS)
        {
            return "";
        }
        handle_to_use = temp_handle;
        own_handle    = true;
    }

    DWORD attribute_length = SCARD_AUTOALLOCATE;
    LPBYTE attribute_buffer = nullptr;

    const LONG attrib_rv = SCardGetAttrib(handle_to_use,
                                          attribute_id,
                                          reinterpret_cast<LPBYTE>(&attribute_buffer),
                                          &attribute_length);
    std::string result;
    if (attrib_rv == SCARD_S_SUCCESS && attribute_buffer != nullptr)
    {
        result.assign(reinterpret_cast<const char*>(attribute_buffer),
                      attribute_length);
        // Trim trailing NULs that some drivers add
        while (!result.empty() && result.back() == '\0')
        {
            result.pop_back();
        }
        SCardFreeMemory(card_context_, attribute_buffer);
    }

    if (own_handle)
    {
        SCardDisconnect(temp_handle, SCARD_LEAVE_CARD);
    }

    return result;
}

std::string PcscManager::readAtrHex(const std::string& reader_name)
{
    SCARDHANDLE  temp_handle   = 0;
    DWORD        temp_protocol = 0;

    // Try to connect to the card in the reader (shared, T=0 or T=1)
    const LONG connect_rv = SCardConnect(card_context_,
                                          reader_name.c_str(),
                                          SCARD_SHARE_SHARED,
                                          SCARD_PROTOCOL_T0 | SCARD_PROTOCOL_T1,
                                          &temp_handle,
                                          &temp_protocol);
    if (connect_rv != SCARD_S_SUCCESS)
    {
        // No card present or connection error
        return "";
    }

    BYTE  atr_buffer[33]   = {};
    DWORD atr_length       = sizeof(atr_buffer);
    DWORD attribute_length = SCARD_AUTOALLOCATE;
    LPBYTE attribute_data  = nullptr;

    std::string atr_hex;

    const LONG attrib_rv = SCardGetAttrib(temp_handle,
                                           SCARD_ATTR_ATR_STRING,
                                           reinterpret_cast<LPBYTE>(&attribute_data),
                                           &attribute_length);
    if (attrib_rv == SCARD_S_SUCCESS &&
        attribute_data != nullptr &&
        attribute_length > 0)
    {
        // Path 1: SCardGetAttrib succeeded - use the auto-allocated buffer
        atr_hex = bytesToHexString(attribute_data, attribute_length);
        SCardFreeMemory(card_context_, attribute_data);
    }
    else
    {
        // Path 2: SCardGetAttrib unavailable - fall back to SCardStatus
        char  reader_buf[256]    = {};
        DWORD reader_buf_length  = sizeof(reader_buf);
        DWORD card_state         = 0;
        DWORD card_protocol      = 0;

        const LONG status_rv = SCardStatus(temp_handle,
                                            reader_buf,
                                            &reader_buf_length,
                                            &card_state,
                                            &card_protocol,
                                            atr_buffer,
                                            &atr_length);
        if (status_rv == SCARD_S_SUCCESS && atr_length > 0)
        {
            atr_hex = bytesToHexString(atr_buffer, atr_length);
        }
    }

    SCardDisconnect(temp_handle, SCARD_LEAVE_CARD);
    return atr_hex;
}

std::string PcscManager::bytesToHexString(const BYTE* data, DWORD length)
{
    std::ostringstream hex_stream;
    hex_stream << std::hex << std::uppercase << std::setfill('0');
    for (DWORD byte_index = 0; byte_index < length; ++byte_index)
    {
        hex_stream << std::setw(2) << static_cast<unsigned int>(data[byte_index]);
    }
    return hex_stream.str();
}

} // namespace simcm
