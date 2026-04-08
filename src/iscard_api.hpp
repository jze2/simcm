/**
 * @file iscard_api.hpp
 * @brief Abstract interface for the PC/SC SCardTransmit API.
 *
 * Decouples SimFilesystem from the raw WinSCard C API so that unit tests
 * can inject a mock implementation without a physical smart-card reader.
 *
 * Only the single function that SimFilesystem uses - SCardTransmit - is
 * represented here.  PcscManager continues to call the real pcsclite API
 * directly (reader enumeration and connection management are not
 * exercised by the SIM-filesystem unit tests).
 *
 * @see sim_filesystem.hpp
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

#include <cstdint>
#include <vector>

// In production builds winscard.h is available via the PCSC package.
// In test builds the types come from the stub header included by the
// test harness before this file is pulled in.
#ifndef SCARD_S_SUCCESS
#  include <winscard.h>
#endif

namespace simcm {

/**
 * @brief Thin abstraction over SCardTransmit for dependency injection.
 *
 * Production code uses RealSCardApi (forwards straight to SCardTransmit).
 * Test code uses MockSCardApi (GMock implementation in test/).
 */
class ISCardApi
{
public:
    virtual ~ISCardApi() = default;

    /**
     * @brief Send an APDU to the card and receive the response.
     *
     * Mirrors the pcsclite SCardTransmit signature exactly so that
     * RealSCardApi is a trivial one-liner.
     *
     * @param card_handle       Active card handle.
     * @param send_pci          Protocol PCI for the outgoing APDU.
     * @param send_buffer       APDU command bytes.
     * @param send_length       Number of command bytes.
     * @param recv_pci          Protocol PCI for the reply (may be nullptr).
     * @param recv_buffer       Caller-allocated buffer for the response.
     * @param recv_length       In: buffer size; Out: actual response length.
     * @return                  SCARD_S_SUCCESS or a pcsclite error code.
     */
    virtual LONG transmit(
        SCARDHANDLE              card_handle,
        const SCARD_IO_REQUEST*  send_pci,
        const uint8_t*           send_buffer,
        DWORD                    send_length,
        SCARD_IO_REQUEST*        recv_pci,
        uint8_t*                 recv_buffer,
        DWORD*                   recv_length) = 0;

    /**
     * @brief Return the active protocol constant (SCARD_PROTOCOL_T0 / T1).
     *
     * SimFilesystem needs this to select the correct PCI pointer.
     */
    [[nodiscard]] virtual DWORD activeProtocol() const noexcept = 0;

    /**
     * @brief Begin an exclusive transaction on the card.
     *
     * Wraps SCardBeginTransaction.  The caller must call endTransaction()
     * when the atomic operation is complete (or on error).
     *
     * @return  SCARD_S_SUCCESS or a pcsclite error code.
     */
    virtual LONG beginTransaction() = 0;

    /**
     * @brief End the exclusive transaction started by beginTransaction().
     *
     * Wraps SCardEndTransaction with SCARD_LEAVE_CARD disposition.
     *
     * @return  SCARD_S_SUCCESS or a pcsclite error code.
     */
    virtual LONG endTransaction() = 0;
};

// ---------------------------------------------------------------------------
// Production implementation - delegates straight to SCardTransmit
// Excluded from test builds (SCardTransmit is not available in the stub).
// ---------------------------------------------------------------------------
#ifndef SIMCM_TEST_BUILD

/**
 * @brief Concrete ISCardApi that calls the real pcsclite SCardTransmit.
 *
 * Constructed with the already-negotiated card handle and protocol from
 * PcscManager.  Thin wrapper - zero logic, zero error handling.
 */
class RealSCardApi final : public ISCardApi
{
public:
    /**
     * @param card_handle      Active SCARDHANDLE obtained from SCardConnect.
     * @param active_protocol  SCARD_PROTOCOL_T0 or SCARD_PROTOCOL_T1.
     */
    RealSCardApi(SCARDHANDLE card_handle, DWORD active_protocol) noexcept
        : card_handle_(card_handle)
        , active_protocol_(active_protocol)
    {}

    LONG transmit(
        SCARDHANDLE              card_handle,
        const SCARD_IO_REQUEST*  send_pci,
        const uint8_t*           send_buffer,
        DWORD                    send_length,
        SCARD_IO_REQUEST*        recv_pci,
        uint8_t*                 recv_buffer,
        DWORD*                   recv_length) override
    {
        return ::SCardTransmit(
            card_handle_,   // use stored handle; SimFilesystem passes 0 as placeholder
            send_pci,
            send_buffer,
            send_length,
            recv_pci,
            recv_buffer,
            recv_length);
    }

    [[nodiscard]] DWORD activeProtocol() const noexcept override
    {
        return active_protocol_;
    }

    LONG beginTransaction() override
    {
        return ::SCardBeginTransaction(card_handle_);
    }

    LONG endTransaction() override
    {
        return ::SCardEndTransaction(card_handle_, SCARD_LEAVE_CARD);
    }

private:
    SCARDHANDLE card_handle_;
    DWORD       active_protocol_;
};

#endif // SIMCM_TEST_BUILD

} // namespace simcm
