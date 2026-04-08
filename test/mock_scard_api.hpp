/**
 * @file mock_scard_api.hpp
 * @brief GMock implementation of ISCardApi for unit tests.
 *
 * Include this header in test translation units AFTER including
 * pcsc_types_stub.hpp (to suppress the real <winscard.h>).
 *
 * Usage:
 * @code
 *   #include "pcsc_types_stub.hpp"   // MUST come first
 *   #include "mock_scard_api.hpp"
 *   ...
 *   simcm::MockSCardApi mock_api;
 *   EXPECT_CALL(mock_api, activeProtocol()).WillRepeatedly(Return(SCARD_PROTOCOL_T0));
 *   EXPECT_CALL(mock_api, transmit(...)).WillOnce(...)
 *   simcm::SimFilesystem fs(mock_api);
 * @endcode
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

#include <gmock/gmock.h>

// pcsc_types_stub.hpp must already be included before this header
// to ensure SCARD_S_SUCCESS etc. are defined before iscard_api.hpp.
#include "../src/iscard_api.hpp"

namespace simcm {

/**
 * @brief GMock mock of ISCardApi.
 *
 * Every method corresponds to a pure virtual in ISCardApi; all are mocked
 * with the current MOCK_METHOD macro syntax.
 */
class MockSCardApi : public ISCardApi
{
public:
    MOCK_METHOD(LONG, transmit,
        (SCARDHANDLE              card_handle,
         const SCARD_IO_REQUEST*  send_pci,
         const uint8_t*           send_buffer,
         DWORD                    send_length,
         SCARD_IO_REQUEST*        recv_pci,
         uint8_t*                 recv_buffer,
         DWORD*                   recv_length),
        (override));

    MOCK_METHOD(DWORD, activeProtocol, (), (const, noexcept, override));

    MOCK_METHOD(LONG, beginTransaction, (), (override));

    MOCK_METHOD(LONG, endTransaction, (), (override));
};

} // namespace simcm
