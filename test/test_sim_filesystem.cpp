/**
 * @file test_sim_filesystem.cpp
 * @brief Unit tests for SimFilesystem using MockSCardApi.
 *
 * Tests cover:
 *  - selectByFileId success (SW 90 00)
 *  - selectByFileId file-not-found throws SimException (SW 6A 82)
 *  - T=0 GET RESPONSE chaining (SW1=61)
 *  - SW 6C Le-correction retry
 *  - readRecord sends correct APDU bytes
 *  - updateRecord sends correct APDU bytes
 *  - describeStatusWord for common status words
 *  - queryPinRetries returns -2 on unexpected SW 6984 (PIN disabled — caller must gate on isPinRequired)
 *  - verifyPin throws SimException on SW 6984 (PIN disabled — must not be called when PIN is off)
 *  - isPinRequired: UICC FCP tag 0xC6 present, PS_DO bit set → true
 *  - isPinRequired: UICC FCP tag 0xC6 present, PS_DO bit clear → false
 *  - isPinRequired: UICC FCP tag 0xC6 absent → true (safe default)
 *  - isPinRequired: GSM SIM no fill byte, CHV1 b8 set → true
 *  - isPinRequired: GSM SIM no fill byte, CHV1 b8 clear → false
 *  - isPinRequired: GSM SIM with fill byte, CHV1 b8 set → true
 *  - isPinRequired: GSM SIM with fill byte, CHV1 b8 clear → false
 *  - isPinRequired: GSM SIM no MF anchor → true (safe default)
 *  - CLA=0xA0 used for selectByFileId on CardType::SIM (§3.1)
 *  - CLA=0x00 used for selectByFileId on CardType::USIM (§3.1)
 *  - CLA=0xA0 used for readRecord on CardType::SIM (§3.1)
 *  - CLA=0x00 used for readRecord on CardType::USIM (§3.1)
 *  - CLA=0xA0 used for updateRecord on CardType::SIM (§3.1)
 *  - CLA=0x00 used for updateRecord on CardType::USIM (§3.1)
 *  - queryPinRetries falls back to SELECT MF on GSM SIM with SW 6984 (§3.8.1)
 *  - selectByFileId SW 6E00 throws SimException (§3.9)
 *  - selectByFileId SW 6283 throws SimException (§3.9)
 *  - readRecord SW 6981 throws SimException (§3.9)
 *  - updateRecord SW 6E00 throws SimException (§3.9)
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "pcsc_types_stub.hpp"   // MUST be first - suppresses real <winscard.h>
#include "mock_scard_api.hpp"

#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include <cstdint>
#include <vector>
#include <string>
#include <algorithm>

#include "../src/sim_filesystem.hpp"

using ::testing::_;
using ::testing::DoAll;
using ::testing::Invoke;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::SetArgPointee;
using ::testing::SetArrayArgument;

namespace simcm {

// ---------------------------------------------------------------------------
// Helper: fill recv_buffer with bytes and set recv_length
// ---------------------------------------------------------------------------

/**
 * @brief Build a flat response vector: data bytes followed by sw1, sw2.
 */
static std::vector<uint8_t> make_response(
    std::vector<uint8_t> data_bytes, uint8_t sw1, uint8_t sw2)
{
    // Pre-allocate room for the two status bytes so that GCC's inliner can
    // see the buffer is large enough — without this, -O2 inlines the copy
    // constructor (which allocates exactly data_bytes.size() bytes) followed
    // by push_back and emits a spurious -Warray-bounds warning because the
    // write appears to land one past the original allocation.
    data_bytes.reserve(data_bytes.size() + 2);
    data_bytes.push_back(sw1);
    data_bytes.push_back(sw2);
    return data_bytes;
}

// ===========================================================================
// Test suite
// ===========================================================================

// ---------------------------------------------------------------------------
// Test 1: selectByFileId succeeds when card returns SW 90 00
// ---------------------------------------------------------------------------

TEST(SimFilesystem, SelectByFileIdSuccess)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x90, 0x00);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert - should not throw
    EXPECT_NO_THROW({ [[maybe_unused]] auto r = fs.selectByFileId(0x3F00, /*return_fci=*/false); });
}

// ---------------------------------------------------------------------------
// Test 2: selectByFileId throws SimException with SW 6A82 (file not found)
// ---------------------------------------------------------------------------

TEST(SimFilesystem, SelectByFileIdNotFoundThrows)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x6A, 0x82);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    try
    {
        [[maybe_unused]] auto r = fs.selectByFileId(0x6F3A, /*return_fci=*/false);
        FAIL() << "Expected SimException was not thrown";
    }
    catch (const SimException& ex)
    {
        EXPECT_EQ(ex.statusWord(), static_cast<uint16_t>(0x6A82));
    }
}

// ---------------------------------------------------------------------------
// Test 3: T=0 GET RESPONSE chaining - SW1=61 triggers a second transmit
// ---------------------------------------------------------------------------

TEST(SimFilesystem, T0GetResponseChainingSwitch61)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // First response: SW 61 0A → 10 data bytes pending
    const std::vector<uint8_t> first_response = make_response({}, 0x61, 0x0A);
    const DWORD first_length = static_cast<DWORD>(first_response.size());

    // Second response (GET RESPONSE): 10 data bytes + SW 90 00
    const std::vector<uint8_t> payload(10, 0xAB);
    const std::vector<uint8_t> second_response = make_response(payload, 0x90, 0x00);
    const DWORD second_length = static_cast<DWORD>(second_response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(first_response.data(),
                                first_response.data() + first_response.size()),
            SetArgPointee<6>(first_length),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(
            SetArrayArgument<5>(second_response.data(),
                                second_response.data() + second_response.size()),
            SetArgPointee<6>(second_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Use transmitApdu directly via selectByFileId (which calls transmitApdu)
    // We need a path that returns SW 61; easiest is selectByFileId with FCI return
    // so the SELECT triggers a 61 and then GET RESPONSE returns SW 90 00.
    // But selectByFileId checks isSuccess(), and 61 xx is considered success.
    // Actually transmitApdu handles 61 internally, so the final response seen by
    // selectByFileId will be the GET RESPONSE result (90 00).
    EXPECT_NO_THROW({ [[maybe_unused]] auto r = fs.selectByFileId(0x3F00, /*return_fci=*/true); });
}

// ---------------------------------------------------------------------------
// Test 4: SW 6C Le-correction retry
// ---------------------------------------------------------------------------

TEST(SimFilesystem, LeCorrection6CRetry)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // First response: SW 6C 10 → retry with Le=16
    const std::vector<uint8_t> first_response = make_response({}, 0x6C, 0x10);
    const DWORD first_length = static_cast<DWORD>(first_response.size());

    // Second response: 16 data bytes + SW 90 00
    const std::vector<uint8_t> payload(16, 0xCC);
    const std::vector<uint8_t> second_response = make_response(payload, 0x90, 0x00);
    const DWORD second_length = static_cast<DWORD>(second_response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(first_response.data(),
                                first_response.data() + first_response.size()),
            SetArgPointee<6>(first_length),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(
            SetArrayArgument<5>(second_response.data(),
                                second_response.data() + second_response.size()),
            SetArgPointee<6>(second_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act - transmitApdu handles the 6C internally; selectByFileId should succeed
    ApduResponse result;
    EXPECT_NO_THROW(result = fs.selectByFileId(0x3F00, /*return_fci=*/true));

    // Assert - final data should be the 16-byte payload
    EXPECT_EQ(result.data.size(), 16u);
    EXPECT_EQ(result.sw1, 0x90u);
    EXPECT_EQ(result.sw2, 0x00u);
}

// ---------------------------------------------------------------------------
// Test 5: readRecord sends APDU {00 B2 record_num 04 record_len}
// ---------------------------------------------------------------------------

TEST(SimFilesystem, ReadRecordSendsCorrectApdu)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const uint8_t expected_record_number = 3;
    const uint8_t expected_record_length = 28;

    // Response: 28 data bytes + SW 90 00
    const std::vector<uint8_t> record_payload(expected_record_length, 0xFF);
    const std::vector<uint8_t> response = make_response(record_payload, 0x90, 0x00);

    // Capture the APDU bytes sent by copying them (the vector is local to
    // transmitRaw and would be destroyed before the assertions run).
    std::vector<uint8_t> captured_apdu;

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(Invoke(
            [&](SCARDHANDLE, const SCARD_IO_REQUEST*,
                const uint8_t* send_buf, DWORD send_len,
                SCARD_IO_REQUEST*,
                uint8_t* recv_buf, DWORD* recv_len)
            {
                // Deep-copy the APDU bytes before the vector is freed
                captured_apdu.assign(send_buf, send_buf + send_len);

                // Fill the response buffer
                DWORD fill = static_cast<DWORD>(response.size());
                std::copy(response.begin(), response.end(), recv_buf);
                *recv_len = fill;
                return SCARD_S_SUCCESS;
            }));

    SimFilesystem fs(mock_api);

    // Act
    ASSERT_NO_THROW({ [[maybe_unused]] auto r = fs.readRecord(expected_record_number, expected_record_length); });

    // Assert - APDU must be: CLA=00 INS=B2 P1=record_num P2=04 Le=record_len
    ASSERT_GE(captured_apdu.size(), 5u);
    EXPECT_EQ(captured_apdu[0], 0x00u);  // CLA
    EXPECT_EQ(captured_apdu[1], 0xB2u);  // INS READ RECORD
    EXPECT_EQ(captured_apdu[2], expected_record_number);  // P1
    EXPECT_EQ(captured_apdu[3], 0x04u);  // P2 absolute mode
    EXPECT_EQ(captured_apdu[4], expected_record_length);  // Le
}

// ---------------------------------------------------------------------------
// Test 6: updateRecord sends APDU {00 DC record_num 04 data_len data...}
// ---------------------------------------------------------------------------

TEST(SimFilesystem, UpdateRecordSendsCorrectApdu)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const uint8_t expected_record_number = 5;
    const std::vector<uint8_t> record_data(28, 0xAA);

    // Response: SW 90 00 only
    const std::vector<uint8_t> response = make_response({}, 0x90, 0x00);

    std::vector<uint8_t> captured_apdu;

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(Invoke(
            [&](SCARDHANDLE, const SCARD_IO_REQUEST*,
                const uint8_t* send_buf, DWORD send_len,
                SCARD_IO_REQUEST*,
                uint8_t* recv_buf, DWORD* recv_len)
            {
                captured_apdu.assign(send_buf, send_buf + send_len);
                DWORD fill = static_cast<DWORD>(response.size());
                std::copy(response.begin(), response.end(), recv_buf);
                *recv_len = fill;
                return SCARD_S_SUCCESS;
            }));

    SimFilesystem fs(mock_api);

    // Act
    ASSERT_NO_THROW(fs.updateRecord(expected_record_number, record_data));

    // Assert - APDU: CLA=00 INS=DC P1=record_num P2=04 Lc=data_len data...
    // Format: [CLA][INS][P1][P2][Lc][data...]
    ASSERT_GE(captured_apdu.size(), 5u + record_data.size());
    EXPECT_EQ(captured_apdu[0], 0x00u);   // CLA
    EXPECT_EQ(captured_apdu[1], 0xDCu);   // INS UPDATE RECORD
    EXPECT_EQ(captured_apdu[2], expected_record_number);  // P1
    EXPECT_EQ(captured_apdu[3], 0x04u);   // P2 absolute mode
    EXPECT_EQ(captured_apdu[4], static_cast<uint8_t>(record_data.size()));  // Lc
    // First data byte should be 0xAA
    EXPECT_EQ(captured_apdu[5], 0xAAu);
}

// ---------------------------------------------------------------------------
// Test 7: describeStatusWord(0x90, 0x00) → "Normal ending of command"
// ---------------------------------------------------------------------------

TEST(SimFilesystem, DescribeStatusWordNormalEnd)
{
    // Act
    const std::string description = SimFilesystem::describeStatusWord(0x90, 0x00);

    // Assert
    EXPECT_EQ(description, "Normal ending of command");
}

// ---------------------------------------------------------------------------
// Test 8: describeStatusWord(0x6A, 0x82) → "File not found"
// ---------------------------------------------------------------------------

TEST(SimFilesystem, DescribeStatusWordFileNotFound)
{
    // Act
    const std::string description = SimFilesystem::describeStatusWord(0x6A, 0x82);

    // Assert
    EXPECT_EQ(description, "File not found");
}

// ---------------------------------------------------------------------------
// Test 9: describeStatusWord(0x61, 0x0A) → contains "10" and "response byte"
// ---------------------------------------------------------------------------

TEST(SimFilesystem, DescribeStatusWord61ContainsBytesAvailable)
{
    // Act
    const std::string description = SimFilesystem::describeStatusWord(0x61, 0x0A);

    // Assert - should mention "10" (decimal of 0x0A) and "response byte"
    EXPECT_NE(description.find("10"), std::string::npos);
    EXPECT_NE(description.find("response byte"), std::string::npos);
}

// ---------------------------------------------------------------------------
// Test 10: queryPinRetries returns -2 on SW 6984
//
// SW 6984 ("Referenced data invalidated") should not reach queryPinRetries()
// in normal flow because isPinRequired() is the gate.  If it does, the
// function must return -2 (unexpected SW) rather than -1 (already verified),
// so the caller can distinguish "PIN verified" from "something went wrong".
// ---------------------------------------------------------------------------

TEST(SimFilesystem, QueryPinRetriesReturnsMinusTwoOnSw6984)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x69, 0x84);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act
    int retries = 999;
    ASSERT_NO_THROW(retries = fs.queryPinRetries(0x01));

    // Assert - must be -2 (unexpected SW), not -1 (already verified)
    EXPECT_EQ(retries, -2);
}

// ---------------------------------------------------------------------------
// Test 11: verifyPin throws SimException on SW 6984
//
// SW 6984 ("Referenced data invalidated") means the CHV has been disabled
// via DISABLE CHV.  verifyPin() must not be called when the PIN is disabled
// (isPinRequired() is the gate); if it is called anyway, the card rejects
// the VERIFY CHV with SW 6984 and verifyPin() must throw SimException so
// the caller is informed of the programming error, not silently succeed.
// ---------------------------------------------------------------------------

TEST(SimFilesystem, VerifyPinThrowsOnSw6984)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x69, 0x84);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert - SW 6984 must throw SimException with the correct SW
    try
    {
        fs.verifyPin(0x01, "1234");
        FAIL() << "Expected SimException was not thrown";
    }
    catch (const SimException& ex)
    {
        EXPECT_EQ(ex.statusWord(), static_cast<uint16_t>(0x6984));
    }
}

// ===========================================================================
// isPinRequired() tests
//
// All eight tests call isPinRequired(0x01) which internally calls
// selectByFileId(MF, return_fci=true).  selectByFileId() sends:
//   CLA=00, INS=A4, P1=00, P2=00 (GSM default; USIM would be 0x04
//   but card_type_ is left as UNKNOWN so P2=0x00 is used), Data=3F 00
// and then does T=0 GET RESPONSE chaining if SW1=61.
//
// For UICC tests we return SW 61 xx then supply the FCP data via GET
// RESPONSE (two transmit calls total).  For GSM SIM tests we return
// the fixed-format block directly with SW 90 00 (one transmit call).
// ===========================================================================

// Helper: build a two-call sequence — first call returns SW 61 <data_len>,
// second call (GET RESPONSE) returns data + SW 90 00.
// Returns a pair of response byte vectors in call order.
static std::pair<std::vector<uint8_t>, std::vector<uint8_t>>
make_get_response_sequence(const std::vector<uint8_t>& fcp_data)
{
    // First response: SW 61 <len> — data length fits in uint8_t for tests
    const uint8_t data_len = static_cast<uint8_t>(fcp_data.size());
    const std::vector<uint8_t> first_response = { 0x61, data_len };

    // Second response: fcp_data + SW 90 00
    std::vector<uint8_t> second_response = fcp_data;
    second_response.push_back(0x90);
    second_response.push_back(0x00);

    return { first_response, second_response };
}

// ---------------------------------------------------------------------------
// Test 13: isPinRequired returns true when UICC FCP tag 0xC6 has PS_DO
//          bit 7 set (PIN1 enabled)
//
// FCP structure (tag 0x62):
//   C6 07           PinStatusTemplate_DO
//     90 01 80      PS_DO: 0x80 = bit 7 set → PIN1 enabled
//     83 01 01      KeyReference: 0x01 = PIN1
// ---------------------------------------------------------------------------

TEST(SimFilesystem, IsPinRequiredUsimEnabledReturnsTrue)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // Minimal UICC FCP: tag 0x62, containing one tag 0xC6 entry for PIN1
    // with PS_DO byte 0x80 (bit 7 set → enabled).
    const std::vector<uint8_t> fcp_data = {
        0x62, 0x09,          // FCP template, length 9
        0xC6, 0x07,          // PinStatusTemplate_DO, length 7
        0x90, 0x01, 0x80,    // PS_DO: 0x80 → PIN1 bit set → enabled
        0x95, 0x01, 0x08,    // UsageQualifier (user auth) - present but ignored
        0x83, 0x01, 0x01     // KeyReference: 0x01 = PIN1
    };

    auto [first_resp, second_resp] = make_get_response_sequence(fcp_data);
    const DWORD first_len  = static_cast<DWORD>(first_resp.size());
    const DWORD second_len = static_cast<DWORD>(second_resp.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(first_resp.data(),
                                first_resp.data() + first_resp.size()),
            SetArgPointee<6>(first_len),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(
            SetArrayArgument<5>(second_resp.data(),
                                second_resp.data() + second_resp.size()),
            SetArgPointee<6>(second_len),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    EXPECT_TRUE(fs.isPinRequired(0x01));
}

// ---------------------------------------------------------------------------
// Test 14: isPinRequired returns false when UICC FCP tag 0xC6 has PS_DO
//          bit 7 clear (PIN1 disabled)
//
// FCP structure (tag 0x62):
//   C6 05           PinStatusTemplate_DO
//     90 01 00      PS_DO: 0x00 = bit 7 clear → PIN1 disabled
//     83 01 01      KeyReference: 0x01 = PIN1
// ---------------------------------------------------------------------------

TEST(SimFilesystem, IsPinRequiredUsimDisabledReturnsFalse)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> fcp_data = {
        0x62, 0x07,          // FCP template, length 7
        0xC6, 0x05,          // PinStatusTemplate_DO, length 5
        0x90, 0x01, 0x00,    // PS_DO: 0x00 → bit 7 clear → disabled
        0x83, 0x01, 0x01     // KeyReference: 0x01 = PIN1
    };

    auto [first_resp, second_resp] = make_get_response_sequence(fcp_data);
    const DWORD first_len  = static_cast<DWORD>(first_resp.size());
    const DWORD second_len = static_cast<DWORD>(second_resp.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(first_resp.data(),
                                first_resp.data() + first_resp.size()),
            SetArgPointee<6>(first_len),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(
            SetArrayArgument<5>(second_resp.data(),
                                second_resp.data() + second_resp.size()),
            SetArgPointee<6>(second_len),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    EXPECT_FALSE(fs.isPinRequired(0x01));
}

// ---------------------------------------------------------------------------
// Test 15: isPinRequired returns true (safe default) when the UICC FCP
//          does not contain tag 0xC6 (PinStatusTemplate_DO absent)
//
// FCP structure (tag 0x62) with only a file-size tag (0x80), no 0xC6.
// ---------------------------------------------------------------------------

TEST(SimFilesystem, IsPinRequiredUsimNoPinStatusTemplateReturnsTrue)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // FCP with only tag 0x80 (file size) — no 0xC6 at all.
    const std::vector<uint8_t> fcp_data = {
        0x62, 0x04,          // FCP template, length 4
        0x80, 0x02, 0x00, 0x40  // File size: 64 bytes
    };

    auto [first_resp, second_resp] = make_get_response_sequence(fcp_data);
    const DWORD first_len  = static_cast<DWORD>(first_resp.size());
    const DWORD second_len = static_cast<DWORD>(second_resp.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(first_resp.data(),
                                first_resp.data() + first_resp.size()),
            SetArgPointee<6>(first_len),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(
            SetArrayArgument<5>(second_resp.data(),
                                second_resp.data() + second_resp.size()),
            SetArgPointee<6>(second_len),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert — safe default when 0xC6 is absent
    EXPECT_TRUE(fs.isPinRequired(0x01));
}

// ---------------------------------------------------------------------------
// Test 16: isPinRequired returns true when GSM SIM SELECT MF response
//          contains CHV1 status with b8 set (CHV1 enabled), no fill byte
//
// GSM SIM fixed-format response (TS 151 011 v4.15.0 §9.2.1):
//
//   Standard layout (no leading fill byte, spec byte N → data[N − 1]):
//     data[4-5] = 0x3F 0x00  (File ID = MF, spec bytes 5-6)
//     data[6]   = 0x01       (Type of file = MF, spec byte 7)
//     data[18]  = 0x87       (CHV1 status, spec byte 19:
//                              b8=1 → enabled, b4-b1=7 retries)
//
//   Anchor detection: anchorMatchesAt(0) finds 0x3F,0x00,0x01 at data[4-6]
//   → base=0 → CHV1 at data[0 + 19 − 1] = data[18].
// ---------------------------------------------------------------------------

TEST(SimFilesystem, IsPinRequiredGsmEnabledReturnsTrue)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // Build a 22-byte GSM SIM SELECT MF response (standard, no fill byte).
    // Byte positions follow TS 151 011 §9.2.1 Table 9 + Table 10, with
    // spec byte N at data[N − 1].
    std::vector<uint8_t> gsm_response(22, 0x00);
    gsm_response[4]  = 0x3F;   // spec byte 5: File ID high (MF = 0x3F00)
    gsm_response[5]  = 0x00;   // spec byte 6: File ID low
    gsm_response[6]  = 0x01;   // spec byte 7: Type of file (0x01 = MF)
    gsm_response[18] = 0x87;   // spec byte 19: CHV1 status — b8=1 (enabled), 7 retries
    gsm_response.push_back(0x90);
    gsm_response.push_back(0x00);

    const DWORD resp_len = static_cast<DWORD>(gsm_response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(gsm_response.data(),
                                gsm_response.data() + gsm_response.size()),
            SetArgPointee<6>(resp_len),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    EXPECT_TRUE(fs.isPinRequired(0x01));
}

// ---------------------------------------------------------------------------
// Test 17: isPinRequired returns false when GSM SIM SELECT MF response
//          contains CHV1 status with b8 clear (CHV1 disabled), no fill byte
//
// GSM SIM fixed-format response (TS 151 011 v4.15.0 §9.2.1):
//   Same standard layout as Test 16, but data[18] = 0x07 (b8=0 → disabled).
// ---------------------------------------------------------------------------

TEST(SimFilesystem, IsPinRequiredGsmDisabledReturnsFalse)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    std::vector<uint8_t> gsm_response(22, 0x00);
    gsm_response[4]  = 0x3F;   // spec byte 5: File ID high (MF = 0x3F00)
    gsm_response[5]  = 0x00;   // spec byte 6: File ID low
    gsm_response[6]  = 0x01;   // spec byte 7: Type of file (0x01 = MF)
    gsm_response[18] = 0x07;   // spec byte 19: CHV1 status — b8=0 (disabled), 7 retries
    gsm_response.push_back(0x90);
    gsm_response.push_back(0x00);

    const DWORD resp_len = static_cast<DWORD>(gsm_response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(gsm_response.data(),
                                gsm_response.data() + gsm_response.size()),
            SetArgPointee<6>(resp_len),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    EXPECT_FALSE(fs.isPinRequired(0x01));
}

// ---------------------------------------------------------------------------
// Test 18: isPinRequired returns true when GSM SIM SELECT MF response
//          contains a leading fill byte and CHV1 status with b8 set (enabled)
//
// Some GSM SIM implementations prepend a leading fill byte (0x00 or 0xFF)
// before the Table 9 mandatory data — the same behaviour documented in
// parseFci()'s GSM path.  The anchor-based detection handles this by trying
// base=1 when base=0 fails:
//
//   data[0]   = 0xFF       (fill byte — not part of TS 151 011 Table 9)
//   data[5-6] = 0x3F 0x00  (File ID = MF, spec bytes 5-6, shifted by +1)
//   data[7]   = 0x01       (Type of file = MF, spec byte 7, shifted by +1)
//   data[19]  = 0x87       (CHV1 status, spec byte 19:
//                            base + 19 − 1 = 1 + 18 = data[19])
// ---------------------------------------------------------------------------

TEST(SimFilesystem, IsPinRequiredGsmFillByteEnabledReturnsTrue)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // Build a 23-byte GSM SIM SELECT MF response with leading fill byte.
    // The fill byte at data[0] shifts all spec offsets by +1:
    //   spec byte N → data[1 + N − 1] = data[N].
    std::vector<uint8_t> gsm_response(23, 0x00);
    gsm_response[0]  = 0xFF;   // leading fill byte (not in spec)
    gsm_response[5]  = 0x3F;   // spec byte 5: File ID high (MF = 0x3F00)
    gsm_response[6]  = 0x00;   // spec byte 6: File ID low
    gsm_response[7]  = 0x01;   // spec byte 7: Type of file (0x01 = MF)
    gsm_response[19] = 0x87;   // spec byte 19: CHV1 status — b8=1 (enabled), 7 retries
    gsm_response.push_back(0x90);
    gsm_response.push_back(0x00);

    const DWORD resp_len = static_cast<DWORD>(gsm_response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(gsm_response.data(),
                                gsm_response.data() + gsm_response.size()),
            SetArgPointee<6>(resp_len),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    EXPECT_TRUE(fs.isPinRequired(0x01));
}

// ---------------------------------------------------------------------------
// Test 19: isPinRequired returns false when GSM SIM SELECT MF response
//          contains a leading fill byte and CHV1 status with b8 clear
//          (disabled)
//
// Same fill-byte layout as Test 18, but data[19] = 0x07 (b8=0 → disabled).
// ---------------------------------------------------------------------------

TEST(SimFilesystem, IsPinRequiredGsmFillByteDisabledReturnsFalse)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    std::vector<uint8_t> gsm_response(23, 0x00);
    gsm_response[0]  = 0xFF;   // leading fill byte (not in spec)
    gsm_response[5]  = 0x3F;   // spec byte 5: File ID high (MF = 0x3F00)
    gsm_response[6]  = 0x00;   // spec byte 6: File ID low
    gsm_response[7]  = 0x01;   // spec byte 7: Type of file (0x01 = MF)
    gsm_response[19] = 0x07;   // spec byte 19: CHV1 status — b8=0 (disabled), 7 retries
    gsm_response.push_back(0x90);
    gsm_response.push_back(0x00);

    const DWORD resp_len = static_cast<DWORD>(gsm_response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(gsm_response.data(),
                                gsm_response.data() + gsm_response.size()),
            SetArgPointee<6>(resp_len),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    EXPECT_FALSE(fs.isPinRequired(0x01));
}

// ---------------------------------------------------------------------------
// Test 20: isPinRequired returns true (safe default) when GSM SIM SELECT MF
//          response does not contain a recognisable MF anchor
//
// If the response is non-UICC (data[0] ≠ 0x62) and does not contain the
// expected MF signature (File ID 0x3F00 + Type 0x01) at either candidate
// position, the function cannot safely determine PIN status.  It returns
// true (assume PIN required) — the correct conservative behaviour, because
// the worst case is an unnecessary PIN prompt rather than a skipped
// verification.
// ---------------------------------------------------------------------------

TEST(SimFilesystem, IsPinRequiredGsmNoAnchorReturnsTrueSafeDefault)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // Build a 22-byte response with no MF signature at either position.
    // All bytes zero except data[0] ≠ 0x62 to ensure the GSM branch is taken.
    // data[4-6] and data[5-7] are all 0x00 → neither anchor matches.
    std::vector<uint8_t> gsm_response(22, 0x00);
    gsm_response.push_back(0x90);
    gsm_response.push_back(0x00);

    const DWORD resp_len = static_cast<DWORD>(gsm_response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(gsm_response.data(),
                                gsm_response.data() + gsm_response.size()),
            SetArgPointee<6>(resp_len),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert — safe default: assume PIN required.
    EXPECT_TRUE(fs.isPinRequired(0x01));
}

// ===========================================================================
// validatePin() tests  (T-2)
//
// validatePin() is a const public method — it does not touch the card,
// so no mock expectations are needed beyond construction.
// ===========================================================================

TEST(SimFilesystemValidatePin, RejectsEmptyPin)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol()).WillRepeatedly(Return(SCARD_PROTOCOL_T0));
    SimFilesystem fs(mock_api);

    // Act & Assert
    EXPECT_FALSE(fs.validatePin(""));
}

TEST(SimFilesystemValidatePin, RejectsThreeDigitPin)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol()).WillRepeatedly(Return(SCARD_PROTOCOL_T0));
    SimFilesystem fs(mock_api);

    // Act & Assert — 3 digits is one short of the minimum (4)
    EXPECT_FALSE(fs.validatePin("123"));
}

TEST(SimFilesystemValidatePin, RejectsNineDigitPin)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol()).WillRepeatedly(Return(SCARD_PROTOCOL_T0));
    SimFilesystem fs(mock_api);

    // Act & Assert — 9 digits exceeds the maximum (8)
    EXPECT_FALSE(fs.validatePin("123456789"));
}

TEST(SimFilesystemValidatePin, RejectsNonDigitCharacters)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol()).WillRepeatedly(Return(SCARD_PROTOCOL_T0));
    SimFilesystem fs(mock_api);

    // Act & Assert — letters are not valid PIN digits
    EXPECT_FALSE(fs.validatePin("abcd"));
    EXPECT_FALSE(fs.validatePin("12a4"));
    EXPECT_FALSE(fs.validatePin("1234!"));
}

TEST(SimFilesystemValidatePin, AcceptsMinimumLengthPin)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol()).WillRepeatedly(Return(SCARD_PROTOCOL_T0));
    SimFilesystem fs(mock_api);

    // Act & Assert — 4 digits: minimum valid length
    EXPECT_TRUE(fs.validatePin("1234"));
}

TEST(SimFilesystemValidatePin, AcceptsMaximumLengthPin)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol()).WillRepeatedly(Return(SCARD_PROTOCOL_T0));
    SimFilesystem fs(mock_api);

    // Act & Assert — 8 digits: maximum valid length
    EXPECT_TRUE(fs.validatePin("12345678"));
}

TEST(SimFilesystemValidatePin, AcceptsIntermediateLengthPins)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol()).WillRepeatedly(Return(SCARD_PROTOCOL_T0));
    SimFilesystem fs(mock_api);

    // Act & Assert — 5, 6, 7 digits are all valid
    EXPECT_TRUE(fs.validatePin("12345"));
    EXPECT_TRUE(fs.validatePin("123456"));
    EXPECT_TRUE(fs.validatePin("1234567"));
}

// ---------------------------------------------------------------------------
// verifyPin() rejects invalid PIN format before touching the card  (T-2)
// ---------------------------------------------------------------------------

TEST(SimFilesystemValidatePin, VerifyPinThrowsOnInvalidFormat)
{
    // Arrange — no transmit call expected: validation fires before APDU
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol()).WillRepeatedly(Return(SCARD_PROTOCOL_T0));
    SimFilesystem fs(mock_api);

    // Act & Assert
    EXPECT_THROW(fs.verifyPin(0x01, ""), SimException);
    EXPECT_THROW(fs.verifyPin(0x01, "123"), SimException);
    EXPECT_THROW(fs.verifyPin(0x01, "123456789"), SimException);
    EXPECT_THROW(fs.verifyPin(0x01, "abcd"), SimException);
}

// ===========================================================================
// enablePin() / disablePin() tests  (P-7)
// ===========================================================================

// ---------------------------------------------------------------------------
// enablePin() succeeds: card returns SW 9000
// ---------------------------------------------------------------------------

TEST(SimFilesystemPinToggle, EnablePinSuccessReturnsWithoutThrow)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // SW 90 00 — success
    const std::vector<uint8_t> response = make_response({}, 0x90, 0x00);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert — must not throw
    EXPECT_NO_THROW(fs.enablePin(0x01, "1234"));
}

// ---------------------------------------------------------------------------
// enablePin() wrong PIN: card returns SW 63 C2 (2 retries remaining)
// ---------------------------------------------------------------------------

TEST(SimFilesystemPinToggle, EnablePinWrongPinThrows)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // SW 63 C2 — wrong PIN, 2 retries left
    const std::vector<uint8_t> response = make_response({}, 0x63, 0xC2);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert — wrong PIN must throw SimException with SW 63C2
    try
    {
        fs.enablePin(0x01, "9999");
        FAIL() << "Expected SimException was not thrown";
    }
    catch (const SimException& ex)
    {
        EXPECT_EQ(ex.statusWord(), static_cast<uint16_t>(0x63C2));
    }
}

// ---------------------------------------------------------------------------
// enablePin() blocked: card returns SW 6983 (PIN blocked)
// ---------------------------------------------------------------------------

TEST(SimFilesystemPinToggle, EnablePinBlockedThrows)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // SW 69 83 — authentication method blocked
    const std::vector<uint8_t> response = make_response({}, 0x69, 0x83);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    try
    {
        fs.enablePin(0x01, "1234");
        FAIL() << "Expected SimException was not thrown";
    }
    catch (const SimException& ex)
    {
        EXPECT_EQ(ex.statusWord(), static_cast<uint16_t>(0x6983));
    }
}

// ---------------------------------------------------------------------------
// disablePin() succeeds: card returns SW 9000
// ---------------------------------------------------------------------------

TEST(SimFilesystemPinToggle, DisablePinSuccessReturnsWithoutThrow)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x90, 0x00);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    EXPECT_NO_THROW(fs.disablePin(0x01, "1234"));
}

// ---------------------------------------------------------------------------
// disablePin() wrong PIN: card returns SW 63 C1 (1 retry remaining)
// ---------------------------------------------------------------------------

TEST(SimFilesystemPinToggle, DisablePinWrongPinThrows)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x63, 0xC1);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    try
    {
        fs.disablePin(0x01, "9999");
        FAIL() << "Expected SimException was not thrown";
    }
    catch (const SimException& ex)
    {
        EXPECT_EQ(ex.statusWord(), static_cast<uint16_t>(0x63C1));
    }
}

// ---------------------------------------------------------------------------
// disablePin() not allowed: card returns SW 6985 (conditions of use not met)
// ---------------------------------------------------------------------------

TEST(SimFilesystemPinToggle, DisablePinNotAllowedThrows)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // SW 69 85 — conditions of use not satisfied (card forbids PIN disable)
    const std::vector<uint8_t> response = make_response({}, 0x69, 0x85);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    try
    {
        fs.disablePin(0x01, "1234");
        FAIL() << "Expected SimException was not thrown";
    }
    catch (const SimException& ex)
    {
        EXPECT_EQ(ex.statusWord(), static_cast<uint16_t>(0x6985));
    }
}

// ---------------------------------------------------------------------------
// enablePin()/disablePin() reject invalid PIN format before touching card
// ---------------------------------------------------------------------------

TEST(SimFilesystemPinToggle, EnablePinRejectsInvalidFormat)
{
    // Arrange — no transmit call expected
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol()).WillRepeatedly(Return(SCARD_PROTOCOL_T0));
    SimFilesystem fs(mock_api);

    // Act & Assert
    EXPECT_THROW(fs.enablePin(0x01, ""), SimException);
    EXPECT_THROW(fs.enablePin(0x01, "123"), SimException);
    EXPECT_THROW(fs.enablePin(0x01, "abcd"), SimException);
}

TEST(SimFilesystemPinToggle, DisablePinRejectsInvalidFormat)
{
    // Arrange — no transmit call expected
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol()).WillRepeatedly(Return(SCARD_PROTOCOL_T0));
    SimFilesystem fs(mock_api);

    // Act & Assert
    EXPECT_THROW(fs.disablePin(0x01, ""), SimException);
    EXPECT_THROW(fs.disablePin(0x01, "123"), SimException);
    EXPECT_THROW(fs.disablePin(0x01, "abcd"), SimException);
}

// ===========================================================================
// §3.1 — CLA byte selection tests
//
// On a CardType::SIM (GSM 2G) card all APDUs must use CLA=0xA0.
// On a CardType::USIM card all APDUs must use CLA=0x00.
// These tests capture the raw APDU byte[0] and verify the correct value.
// ===========================================================================

// ---------------------------------------------------------------------------
// selectByFileId: CLA=0xA0 on CardType::SIM
// ---------------------------------------------------------------------------

TEST(SimFilesystemCla, SelectByFileIdUsesClaA0OnSim)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x90, 0x00);
    std::vector<uint8_t> captured_apdu;

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(Invoke(
            [&](SCARDHANDLE, const SCARD_IO_REQUEST*,
                const uint8_t* send_buf, DWORD send_len,
                SCARD_IO_REQUEST*,
                uint8_t* recv_buf, DWORD* recv_len)
            {
                captured_apdu.assign(send_buf, send_buf + send_len);
                std::copy(response.begin(), response.end(), recv_buf);
                *recv_len = static_cast<DWORD>(response.size());
                return SCARD_S_SUCCESS;
            }));

    SimFilesystem fs(mock_api);
    fs.setCardType(CardType::SIM);

    // Act
    ASSERT_NO_THROW({ [[maybe_unused]] auto r = fs.selectByFileId(0x3F00, false); });

    // Assert — CLA must be 0xA0 for GSM SIM
    ASSERT_GE(captured_apdu.size(), 1u);
    EXPECT_EQ(captured_apdu[0], 0xA0u);
}

// ---------------------------------------------------------------------------
// selectByFileId: CLA=0x00 on CardType::USIM
// ---------------------------------------------------------------------------

TEST(SimFilesystemCla, SelectByFileIdUsesCla00OnUsim)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x90, 0x00);
    std::vector<uint8_t> captured_apdu;

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(Invoke(
            [&](SCARDHANDLE, const SCARD_IO_REQUEST*,
                const uint8_t* send_buf, DWORD send_len,
                SCARD_IO_REQUEST*,
                uint8_t* recv_buf, DWORD* recv_len)
            {
                captured_apdu.assign(send_buf, send_buf + send_len);
                std::copy(response.begin(), response.end(), recv_buf);
                *recv_len = static_cast<DWORD>(response.size());
                return SCARD_S_SUCCESS;
            }));

    SimFilesystem fs(mock_api);
    fs.setCardType(CardType::USIM);

    // Act
    ASSERT_NO_THROW({ [[maybe_unused]] auto r = fs.selectByFileId(0x3F00, false); });

    // Assert — CLA must be 0x00 for USIM
    ASSERT_GE(captured_apdu.size(), 1u);
    EXPECT_EQ(captured_apdu[0], 0x00u);
}

// ---------------------------------------------------------------------------
// readRecord: CLA=0xA0 on CardType::SIM
// ---------------------------------------------------------------------------

TEST(SimFilesystemCla, ReadRecordUsesClaA0OnSim)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> payload(28, 0xFF);
    const std::vector<uint8_t> response = make_response(payload, 0x90, 0x00);
    std::vector<uint8_t> captured_apdu;

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(Invoke(
            [&](SCARDHANDLE, const SCARD_IO_REQUEST*,
                const uint8_t* send_buf, DWORD send_len,
                SCARD_IO_REQUEST*,
                uint8_t* recv_buf, DWORD* recv_len)
            {
                captured_apdu.assign(send_buf, send_buf + send_len);
                std::copy(response.begin(), response.end(), recv_buf);
                *recv_len = static_cast<DWORD>(response.size());
                return SCARD_S_SUCCESS;
            }));

    SimFilesystem fs(mock_api);
    fs.setCardType(CardType::SIM);

    // Act
    ASSERT_NO_THROW({ [[maybe_unused]] auto r = fs.readRecord(1, 28); });

    // Assert — CLA must be 0xA0 for GSM SIM
    ASSERT_GE(captured_apdu.size(), 1u);
    EXPECT_EQ(captured_apdu[0], 0xA0u);
}

// ---------------------------------------------------------------------------
// readRecord: CLA=0x00 on CardType::USIM
// ---------------------------------------------------------------------------

TEST(SimFilesystemCla, ReadRecordUsesCla00OnUsim)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> payload(28, 0xFF);
    const std::vector<uint8_t> response = make_response(payload, 0x90, 0x00);
    std::vector<uint8_t> captured_apdu;

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(Invoke(
            [&](SCARDHANDLE, const SCARD_IO_REQUEST*,
                const uint8_t* send_buf, DWORD send_len,
                SCARD_IO_REQUEST*,
                uint8_t* recv_buf, DWORD* recv_len)
            {
                captured_apdu.assign(send_buf, send_buf + send_len);
                std::copy(response.begin(), response.end(), recv_buf);
                *recv_len = static_cast<DWORD>(response.size());
                return SCARD_S_SUCCESS;
            }));

    SimFilesystem fs(mock_api);
    fs.setCardType(CardType::USIM);

    // Act
    ASSERT_NO_THROW({ [[maybe_unused]] auto r = fs.readRecord(1, 28); });

    // Assert — CLA must be 0x00 for USIM
    ASSERT_GE(captured_apdu.size(), 1u);
    EXPECT_EQ(captured_apdu[0], 0x00u);
}

// ---------------------------------------------------------------------------
// updateRecord: CLA=0xA0 on CardType::SIM
// ---------------------------------------------------------------------------

TEST(SimFilesystemCla, UpdateRecordUsesClaA0OnSim)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x90, 0x00);
    std::vector<uint8_t> captured_apdu;

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(Invoke(
            [&](SCARDHANDLE, const SCARD_IO_REQUEST*,
                const uint8_t* send_buf, DWORD send_len,
                SCARD_IO_REQUEST*,
                uint8_t* recv_buf, DWORD* recv_len)
            {
                captured_apdu.assign(send_buf, send_buf + send_len);
                std::copy(response.begin(), response.end(), recv_buf);
                *recv_len = static_cast<DWORD>(response.size());
                return SCARD_S_SUCCESS;
            }));

    SimFilesystem fs(mock_api);
    fs.setCardType(CardType::SIM);

    // Act
    ASSERT_NO_THROW(fs.updateRecord(1, std::vector<uint8_t>(28, 0xFF)));

    // Assert — CLA must be 0xA0 for GSM SIM
    ASSERT_GE(captured_apdu.size(), 1u);
    EXPECT_EQ(captured_apdu[0], 0xA0u);
}

// ---------------------------------------------------------------------------
// updateRecord: CLA=0x00 on CardType::USIM
// ---------------------------------------------------------------------------

TEST(SimFilesystemCla, UpdateRecordUsesCla00OnUsim)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x90, 0x00);
    std::vector<uint8_t> captured_apdu;

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(Invoke(
            [&](SCARDHANDLE, const SCARD_IO_REQUEST*,
                const uint8_t* send_buf, DWORD send_len,
                SCARD_IO_REQUEST*,
                uint8_t* recv_buf, DWORD* recv_len)
            {
                captured_apdu.assign(send_buf, send_buf + send_len);
                std::copy(response.begin(), response.end(), recv_buf);
                *recv_len = static_cast<DWORD>(response.size());
                return SCARD_S_SUCCESS;
            }));

    SimFilesystem fs(mock_api);
    fs.setCardType(CardType::USIM);

    // Act
    ASSERT_NO_THROW(fs.updateRecord(1, std::vector<uint8_t>(28, 0xFF)));

    // Assert — CLA must be 0x00 for USIM
    ASSERT_GE(captured_apdu.size(), 1u);
    EXPECT_EQ(captured_apdu[0], 0x00u);
}

// ===========================================================================
// §3.8.1 — queryPinRetries GSM SIM fallback via SELECT MF
//
// On a CardType::SIM card, when the zero-data VERIFY CHV returns an
// unexpected SW (e.g. SW 6984 — "referenced data invalidated" — which some
// GSM SIM implementations return instead of 63Cx), queryPinRetries() must
// fall back to SELECT MF and parse the CHV1 retry count from spec byte 19
// (bits 3-0, TS 151 011 §9.2.1 Table 10).
// ===========================================================================

TEST(SimFilesystemGsmFallback, QueryPinRetriesFallsBackToSelectMfOnSim)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // First transmit (VERIFY CHV with no data): unexpected SW 6984
    const std::vector<uint8_t> verify_response = make_response({}, 0x69, 0x84);

    // Second transmit (SELECT MF fallback): fixed-format GSM MF response.
    // Standard layout (no fill byte): spec byte 19 → data[18].
    // CHV1 status byte: 0x83 = b8=1 (enabled) | bits 3-0 = 3 retries remaining.
    std::vector<uint8_t> mf_data(22, 0x00);
    mf_data[4]  = 0x3F;   // spec byte 5: File ID high (MF = 0x3F00)
    mf_data[5]  = 0x00;   // spec byte 6: File ID low
    mf_data[6]  = 0x01;   // spec byte 7: Type of file (0x01 = MF)
    mf_data[18] = 0x83;   // spec byte 19: CHV1 enabled (b8=1), 3 retries (bits 3-0)
    const std::vector<uint8_t> mf_response = make_response(mf_data, 0x90, 0x00);

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(verify_response.data(),
                                verify_response.data() + verify_response.size()),
            SetArgPointee<6>(static_cast<DWORD>(verify_response.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(
            SetArrayArgument<5>(mf_response.data(),
                                mf_response.data() + mf_response.size()),
            SetArgPointee<6>(static_cast<DWORD>(mf_response.size())),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);
    fs.setCardType(CardType::SIM);

    // Act
    int retries = -99;
    ASSERT_NO_THROW(retries = fs.queryPinRetries(0x01));

    // Assert — should return 3 (from MF CHV1 status byte bits 3-0)
    EXPECT_EQ(retries, 3);
}

// ===========================================================================
// §3.9 — Explicit SW throws from selectByFileId / readRecord / updateRecord
// ===========================================================================

// ---------------------------------------------------------------------------
// selectByFileId: SW 6E00 (class not supported) throws SimException
// ---------------------------------------------------------------------------

TEST(SimFilesystemSwThrows, SelectByFileIdSw6E00ThrowsSimException)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x6E, 0x00);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    try
    {
        [[maybe_unused]] auto r = fs.selectByFileId(0x3F00, false);
        FAIL() << "Expected SimException was not thrown";
    }
    catch (const SimException& ex)
    {
        EXPECT_EQ(ex.statusWord(), static_cast<uint16_t>(0x6E00));
    }
}

// ---------------------------------------------------------------------------
// selectByFileId: SW 6283 (file deactivated) throws SimException
// ---------------------------------------------------------------------------

TEST(SimFilesystemSwThrows, SelectByFileIdSw6283ThrowsSimException)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x62, 0x83);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    try
    {
        [[maybe_unused]] auto r = fs.selectByFileId(0x3F00, false);
        FAIL() << "Expected SimException was not thrown";
    }
    catch (const SimException& ex)
    {
        EXPECT_EQ(ex.statusWord(), static_cast<uint16_t>(0x6283));
    }
}

// ---------------------------------------------------------------------------
// readRecord: SW 6981 (command incompatible with file structure) throws SimException
// ---------------------------------------------------------------------------

TEST(SimFilesystemSwThrows, ReadRecordSw6981ThrowsSimException)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x69, 0x81);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    try
    {
        [[maybe_unused]] auto r = fs.readRecord(1, 28);
        FAIL() << "Expected SimException was not thrown";
    }
    catch (const SimException& ex)
    {
        EXPECT_EQ(ex.statusWord(), static_cast<uint16_t>(0x6981));
    }
}

// ---------------------------------------------------------------------------
// updateRecord: SW 6E00 (class not supported) throws SimException
// ---------------------------------------------------------------------------

TEST(SimFilesystemSwThrows, UpdateRecordSw6E00ThrowsSimException)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const std::vector<uint8_t> response = make_response({}, 0x6E, 0x00);
    const DWORD response_length = static_cast<DWORD>(response.size());

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(
            SetArrayArgument<5>(response.data(), response.data() + response.size()),
            SetArgPointee<6>(response_length),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);

    // Act & Assert
    try
    {
        fs.updateRecord(1, std::vector<uint8_t>(28, 0xFF));
        FAIL() << "Expected SimException was not thrown";
    }
    catch (const SimException& ex)
    {
        EXPECT_EQ(ex.statusWord(), static_cast<uint16_t>(0x6E00));
    }
}

} // namespace simcm
