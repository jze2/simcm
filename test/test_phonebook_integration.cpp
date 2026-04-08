/**
 * @file test_phonebook_integration.cpp
 * @brief Integration tests for SimPhonebook record encode/decode.
 *
 * Tests cover:
 *  - decodeAdnRecord: all-0xFF record → is_empty=true
 *  - decodeAdnRecord: GSM7 name + domestic number
 *  - decodeAdnRecord: UCS-2 name (0x80 marker)
 *  - encodeAdnRecord: GSM7-encodable name uses unpacked encoding (no 0x80 marker)
 *  - encodeAdnRecord: non-GSM7 name (Czech chars) uses UCS-2 (0x80 marker)
 *  - encodeAdnRecord: record_length < 14 throws SimException
 *  - encodeAdnRecord: international number → ton_npi = 0x91
 *  - Round-trip: encode then decode preserves name and number
 *  - readPhonebook on USIM with EF_ADN absent under ADF_USIM falls back to
 *    DF_TELECOM and returns entries successfully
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

#include "../src/sim_phonebook.hpp"
#include "../src/sim_filesystem.hpp"  // SimException

using ::testing::_;
using ::testing::DoAll;
using ::testing::Invoke;
using ::testing::Return;
using ::testing::SetArgPointee;
using ::testing::SetArrayArgument;

namespace simcm {

// Constant record length used in all encode/decode tests (standard EF_ADN size)
static constexpr uint8_t STANDARD_RECORD_LENGTH = 28;

// ---------------------------------------------------------------------------
// Test 1: decodeAdnRecord with all-0xFF bytes → is_empty = true
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, DecodeAllFfRecordIsEmpty)
{
    // Arrange
    const std::vector<uint8_t> empty_record(STANDARD_RECORD_LENGTH, 0xFF);

    // Act
    const PhonebookEntry entry = SimPhonebook::decodeAdnRecord(empty_record, 1);

    // Assert
    EXPECT_TRUE(entry.is_empty);
}

// ---------------------------------------------------------------------------
// Test 2: decodeAdnRecord with GSM7 name and domestic number
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, DecodeGsm7NameDomesticNumber)
{
    // Arrange - use encodeAdnRecord to produce a valid 28-byte record for "Alice" / "12345"
    PhonebookEntry source_entry;
    source_entry.surname      = "Alice";
    source_entry.given_names        = "";
    source_entry.number       = "12345";
    source_entry.record_index = 1;
    source_entry.is_empty     = false;

    const std::vector<uint8_t> raw_record =
        SimPhonebook::encodeAdnRecord(source_entry, STANDARD_RECORD_LENGTH);

    // Act
    const PhonebookEntry decoded = SimPhonebook::decodeAdnRecord(raw_record, 1);

    // Assert
    EXPECT_FALSE(decoded.is_empty);
    EXPECT_EQ(decoded.surname, "Alice");
    EXPECT_EQ(decoded.given_names,   "");
    EXPECT_EQ(decoded.number,  "12345");
}

// ---------------------------------------------------------------------------
// Test 3: decodeAdnRecord with UCS-2 name - compact form emitted for Czech name
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, DecodeUcs2NameWithMarker)
{
    // Arrange - "Novák" (has á=U+00E1 - not in GSM7 → must be UCS-2)
    // á is the only non-GSM7 codepoint; it fits inside window U+0080..U+00FF,
    // so the encoder will choose the 0x81 compact form (1-byte shorter than 0x80).
    const std::string czech_name = "Nov\xc3\xa1k";  // "Novák"

    PhonebookEntry source_entry;
    source_entry.surname      = czech_name;
    source_entry.given_names        = "";
    source_entry.number       = "00420123456";
    source_entry.record_index = 2;
    source_entry.is_empty     = false;

    const std::vector<uint8_t> raw_record =
        SimPhonebook::encodeAdnRecord(source_entry, STANDARD_RECORD_LENGTH);

    // The name field first byte must be a UCS-2 compact marker (0x81 or 0x82),
    // not raw 0x80, because á fits inside a single 128-codepoint window.
    ASSERT_GE(raw_record.size(), 1u);
    EXPECT_TRUE(raw_record[0] == 0x81u || raw_record[0] == 0x82u)
        << "Expected compact UCS-2 marker (0x81 or 0x82) as first byte of name field, got "
        << static_cast<unsigned>(raw_record[0]);

    // Act
    const PhonebookEntry decoded = SimPhonebook::decodeAdnRecord(raw_record, 2);

    // Assert: round-trip preserves the name
    EXPECT_FALSE(decoded.is_empty);
    EXPECT_EQ(decoded.surname, czech_name);
}

// ---------------------------------------------------------------------------
// Test 4: encodeAdnRecord with GSM7-encodable name → no 0x80 marker
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, EncodeGsm7NameNoMarkerByte)
{
    // Arrange
    PhonebookEntry entry;
    entry.surname      = "Test";
    entry.given_names        = "";
    entry.number       = "12345";
    entry.record_index = 1;
    entry.is_empty     = false;

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeAdnRecord(entry, STANDARD_RECORD_LENGTH);

    // Assert - first byte of name field must NOT be 0x80 (not UCS-2)
    ASSERT_EQ(encoded.size(), STANDARD_RECORD_LENGTH);
    EXPECT_NE(encoded[0], 0x80u)
        << "GSM7-encodable name should not have UCS-2 marker";

    // Also verify number_length_byte at offset (record_length - 14)
    // "12345" → 3 BCD bytes, bcd_length_byte = bcd_bytes.size() + 1 (TON/NPI) = 4
    const std::size_t num_len_offset = STANDARD_RECORD_LENGTH - 14;
    EXPECT_EQ(encoded[num_len_offset], 4u);  // 3 BCD bytes + 1 TON/NPI byte
}

// ---------------------------------------------------------------------------
// Test 4b: verify number_length_byte for "12345" is 4 (3 BCD + 1 TON/NPI)
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, EncodeNumberLengthByteCorrect)
{
    // Arrange
    PhonebookEntry entry;
    entry.surname      = "Test";
    entry.given_names        = "";
    entry.number       = "12345";   // 5 digits → 3 BCD bytes
    entry.record_index = 1;
    entry.is_empty     = false;

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeAdnRecord(entry, STANDARD_RECORD_LENGTH);

    // Assert
    const std::size_t num_len_offset = STANDARD_RECORD_LENGTH - 14;
    // bcd_bytes.size() = 3; bcd_length_byte = 3 + 1 = 4
    EXPECT_EQ(encoded[num_len_offset], 4u)
        << "number_length_byte should be BCD byte count + 1 (for TON/NPI)";

    // TON/NPI for domestic number should be 0x81
    const std::size_t ton_npi_offset = STANDARD_RECORD_LENGTH - 13;
    EXPECT_EQ(encoded[ton_npi_offset], 0x81u)
        << "Domestic number should have TON/NPI = 0x81";
}

// ---------------------------------------------------------------------------
// Test 5: encodeAdnRecord with Czech name spanning two windows → raw 0x80
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, EncodeNonGsm7NameUsesUcs2Marker)
{
    // Arrange - "Dvořák" contains ř=U+0159 and á=U+00E1 as non-GSM7 codepoints.
    // Their span (U+0159 - U+00E1 = 0x78 = 120) fits within 128, but the
    // 128-aligned window starting at U+0080 only reaches U+00FF, which does NOT
    // cover ř (U+0159).  Neither compact form applies → falls back to raw 0x80.
    const std::string czech_name = "Dvo\xc5\x99\xc3\xa1k";  // "Dvořák"

    PhonebookEntry entry;
    entry.surname      = czech_name;
    entry.given_names        = "";
    entry.number       = "123";
    entry.record_index = 1;
    entry.is_empty     = false;

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeAdnRecord(entry, STANDARD_RECORD_LENGTH);

    // Assert - codepoints span two 128-windows → raw UCS-2 0x80 fallback
    ASSERT_EQ(encoded.size(), STANDARD_RECORD_LENGTH);
    EXPECT_EQ(encoded[0], 0x80u)
        << "Name whose non-GSM7 codepoints span two windows must fall back to 0x80";
}

// ---------------------------------------------------------------------------
// Test 6: encodeAdnRecord with record_length < 14 throws SimException
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, EncodeRecordLengthTooSmallThrows)
{
    // Arrange
    PhonebookEntry entry;
    entry.surname      = "Test";
    entry.given_names        = "";
    entry.number       = "123";
    entry.record_index = 1;
    entry.is_empty     = false;

    // Act & Assert
    EXPECT_THROW(
        { [[maybe_unused]] auto r = SimPhonebook::encodeAdnRecord(entry, /*record_length=*/13); },
        SimException);
}

// ---------------------------------------------------------------------------
// Test 7: encodeAdnRecord with international number → ton_npi = 0x91
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, EncodeInternationalNumberTonNpi)
{
    // Arrange
    PhonebookEntry entry;
    entry.surname      = "Test";
    entry.given_names        = "";
    entry.number       = "+441234567890";  // international: starts with '+'
    entry.record_index = 1;
    entry.is_empty     = false;

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeAdnRecord(entry, STANDARD_RECORD_LENGTH);

    // Assert - TON/NPI byte at offset (record_length - 13) must be 0x91
    const std::size_t ton_npi_offset = STANDARD_RECORD_LENGTH - 13;
    EXPECT_EQ(encoded[ton_npi_offset], 0x91u)
        << "International number must have TON/NPI = 0x91";
}

// ---------------------------------------------------------------------------
// Test 8: Full round-trip - encode then decode preserves name and number
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, RoundTripEncodeDecodePreservesData)
{
    // Arrange
    PhonebookEntry original;
    original.surname      = "Alice";
    original.given_names        = "";
    original.number       = "+441234567890";
    original.record_index = 1;
    original.is_empty     = false;

    // Act
    const std::vector<uint8_t> raw_record =
        SimPhonebook::encodeAdnRecord(original, STANDARD_RECORD_LENGTH);

    const PhonebookEntry decoded =
        SimPhonebook::decodeAdnRecord(raw_record, 1);

    // Assert
    EXPECT_FALSE(decoded.is_empty);
    EXPECT_EQ(decoded.surname, original.surname);
    EXPECT_EQ(decoded.given_names,   original.given_names);
    EXPECT_EQ(decoded.number,  original.number);
}

// ---------------------------------------------------------------------------
// Test 9: readPhonebook on USIM falls back to DF_TELECOM when EF_ADN is absent
//         under ADF_USIM (SW 6A82 on the third SELECT triggers the retry).
// ---------------------------------------------------------------------------

// Helper: build flat response bytes = data_bytes + sw1 + sw2
static std::vector<uint8_t> make_pb_response(
    std::vector<uint8_t> data_bytes, uint8_t sw1, uint8_t sw2)
{
    data_bytes.push_back(sw1);
    data_bytes.push_back(sw2);
    return data_bytes;
}

// Helper: build a minimal UICC FCP buffer for a LINEAR_FIXED EF
// with record_length and number_of_records encoded in tag 0x82 (5 bytes).
static std::vector<uint8_t> make_fci(uint8_t record_length,
                                     uint8_t num_records,
                                     uint16_t file_id)
{
    const uint16_t file_size = static_cast<uint16_t>(record_length) * num_records;

    // Tag 0x80: file size (2 bytes)
    std::vector<uint8_t> tag_80 = {
        0x80, 0x02,
        static_cast<uint8_t>(file_size >> 8),
        static_cast<uint8_t>(file_size & 0xFF)
    };
    // Tag 0x82: descriptor (5 bytes per ETSI TS 102 221 §11.1.1.4.3):
    //   byte[0] = descriptor byte, byte[1] = data coding,
    //   bytes[2-3] = record length big-endian, byte[4] = num_records (1 byte)
    std::vector<uint8_t> tag_82 = {
        0x82, 0x05,
        0x02,          // LINEAR_FIXED
        0x21,          // data coding
        0x00,          // record length high byte
        record_length, // record length low byte
        num_records    // number of records (1 byte per spec)
    };
    // Tag 0x83: file id (2 bytes)
    std::vector<uint8_t> tag_83 = {
        0x83, 0x02,
        static_cast<uint8_t>(file_id >> 8),
        static_cast<uint8_t>(file_id & 0xFF)
    };

    const uint8_t template_len = static_cast<uint8_t>(
        tag_80.size() + tag_82.size() + tag_83.size());

    std::vector<uint8_t> fcp;
    fcp.push_back(0x62);
    fcp.push_back(template_len);
    fcp.insert(fcp.end(), tag_80.begin(), tag_80.end());
    fcp.insert(fcp.end(), tag_82.begin(), tag_82.end());
    fcp.insert(fcp.end(), tag_83.begin(), tag_83.end());
    return fcp;
}

TEST(PhonebookIntegration, UsimAdfPathFailsFallsBackToTelecom)
{
    // Arrange
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    // Build a valid 28-byte record for "Bob" / "1234" to be returned by READ RECORD
    PhonebookEntry source_entry;
    source_entry.surname      = "Bob";
    source_entry.given_names        = "";
    source_entry.number       = "1234";
    source_entry.record_index = 1;
    source_entry.is_empty     = false;
    const std::vector<uint8_t> record_bytes =
        SimPhonebook::encodeAdnRecord(source_entry, STANDARD_RECORD_LENGTH);

    // Build FCI for a 1-record EF_ADN with record_length=28
    const std::vector<uint8_t> fci_bytes =
        make_fci(STANDARD_RECORD_LENGTH, /*num_records=*/1, 0x6F3A);

    // Sequence of APDU responses (one per transmit call):
    //   Call 1: SELECT MF (3F00, no FCI)     → SW 90 00
    //   Call 2: SELECT ADF_USIM (7FFF, no FCI) → SW 90 00
    //   Call 3: SELECT EF_ADN (6F3A, FCI)    → SW 6A 82  ← triggers fallback
    //   Call 4: SELECT MF (3F00, no FCI)     → SW 90 00  (retry path starts)
    //   Call 5: SELECT DF_TELECOM (7F10, no FCI) → SW 90 00
    //   Call 6: SELECT EF_ADN (6F3A, FCI)    → SW 90 00 + FCI data
    //   Call 7: READ RECORD 1                → record bytes + SW 90 00

    const auto sw_9000       = make_pb_response({},         0x90, 0x00);
    const auto sw_6a82       = make_pb_response({},         0x6A, 0x82);
    const auto fci_response  = make_pb_response(fci_bytes,  0x90, 0x00);
    const auto rec_response  = make_pb_response(record_bytes, 0x90, 0x00);

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(   // Call 1: SELECT MF
            SetArrayArgument<5>(sw_9000.data(), sw_9000.data() + sw_9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw_9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(   // Call 2: SELECT ADF_USIM
            SetArrayArgument<5>(sw_9000.data(), sw_9000.data() + sw_9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw_9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(   // Call 3: SELECT EF_ADN under ADF_USIM → file not found
            SetArrayArgument<5>(sw_6a82.data(), sw_6a82.data() + sw_6a82.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw_6a82.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(   // Call 4: SELECT MF (fallback path)
            SetArrayArgument<5>(sw_9000.data(), sw_9000.data() + sw_9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw_9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(   // Call 5: SELECT DF_TELECOM
            SetArrayArgument<5>(sw_9000.data(), sw_9000.data() + sw_9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw_9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(   // Call 6: SELECT EF_ADN under DF_TELECOM → success + FCI
            SetArrayArgument<5>(fci_response.data(), fci_response.data() + fci_response.size()),
            SetArgPointee<6>(static_cast<DWORD>(fci_response.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(   // Call 7: READ RECORD 1
            SetArrayArgument<5>(rec_response.data(), rec_response.data() + rec_response.size()),
            SetArgPointee<6>(static_cast<DWORD>(rec_response.size())),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);
    SimPhonebook  pb(fs, /*is_usim=*/true);

    // Act
    std::vector<PhonebookEntry> entries;
    ASSERT_NO_THROW(entries = pb.readPhonebook(PhonebookEfType::ADN));

    // Assert - one non-empty entry decoded correctly
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_FALSE(entries[0].is_empty);
    EXPECT_EQ(entries[0].surname, "Bob");
    EXPECT_EQ(entries[0].given_names,   "");
    EXPECT_EQ(entries[0].number,  "1234");
}

// ---------------------------------------------------------------------------
// Test 10: parsePbrRecords - record with both tag 0xC0 (ADN) and 0xC2 (EXT1)
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, ParsePbrRecordsBothTags)
{
    // Arrange - synthesise a TLV record containing both tags
    // Tag 0xC0, len 2, FID 0x6F3A  (EF_ADN)
    // Tag 0xC2, len 2, FID 0x6F4A  (EF_EXT1)
    const std::vector<uint8_t> pbr_record = {
        0xC0, 0x02, 0x6F, 0x3A,
        0xC2, 0x02, 0x6F, 0x4A
    };
    const std::vector<std::vector<uint8_t>> pbr_records = { pbr_record };

    // Act
    const PbrInfo info = SimPhonebook::parsePbrRecords(pbr_records);

    // Assert
    EXPECT_TRUE(info.valid);
    EXPECT_EQ(info.ef_adn_fid,  0x6F3Au);
    EXPECT_EQ(info.ef_ext1_fid, 0x6F4Au);
}

// ---------------------------------------------------------------------------
// Test 11: parsePbrRecords - record with no relevant tags → FIDs stay 0
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, ParsePbrRecordsNoRelevantTags)
{
    // Arrange - a TLV record with unrelated tags only
    const std::vector<uint8_t> pbr_record = {
        0xA0, 0x02, 0xDE, 0xAD,   // unknown tag
        0xFF, 0x00                  // end padding
    };
    const std::vector<std::vector<uint8_t>> pbr_records = { pbr_record };

    // Act
    const PbrInfo info = SimPhonebook::parsePbrRecords(pbr_records);

    // Assert
    EXPECT_FALSE(info.valid);
    EXPECT_EQ(info.ef_adn_fid,  0x0000u);
    EXPECT_EQ(info.ef_ext1_fid, 0x0000u);
}

// ---------------------------------------------------------------------------
// Test 12: readExt1Chain - single-record chain (next pointer = 0xFF)
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, ReadExt1ChainSingleRecord)
{
    // Arrange - one EXT1 record with 5 payload bytes and end-of-chain marker
    // Record layout per TS 151 011 §10.5.10:
    //   byte[0]  = type (0x02 = additional data)
    //   byte[1]  = length of valid data in payload (0..11)
    //   byte[2..12] = payload (up to 11 bytes) + next-record pointer
    std::vector<uint8_t> ext1_record(13, 0xFF);
    ext1_record[0]  = 0x02;   // type: additional data
    ext1_record[1]  = 0x05;   // length: 5 valid bytes
    ext1_record[2]  = 'H';
    ext1_record[3]  = 'e';
    ext1_record[4]  = 'l';
    ext1_record[5]  = 'l';
    ext1_record[6]  = 'o';
    // bytes 7-11 remain 0xFF (padding, not read because length=5)
    ext1_record[12] = 0xFF;   // end of chain

    const std::vector<std::vector<uint8_t>> ext1_records = { ext1_record };

    // Act - first_record_num = 1
    const std::vector<uint8_t> result =
        SimPhonebook::readExt1Chain(ext1_records, /*first_record_num=*/1);

    // Assert
    ASSERT_EQ(result.size(), 5u);
    EXPECT_EQ(result[0], static_cast<uint8_t>('H'));
    EXPECT_EQ(result[1], static_cast<uint8_t>('e'));
    EXPECT_EQ(result[2], static_cast<uint8_t>('l'));
    EXPECT_EQ(result[3], static_cast<uint8_t>('l'));
    EXPECT_EQ(result[4], static_cast<uint8_t>('o'));
}

// ---------------------------------------------------------------------------
// Test 13: readExt1Chain - two-record chain
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, ReadExt1ChainTwoRecords)
{
    // Arrange - record 1 points to record 2; record 2 is end-of-chain
    // New EXT1 layout (TS 151 011 §10.5.10):
    //   byte[0]  = type (0x02 = additional data)
    //   byte[1]  = length of valid data in payload
    //   byte[2..2+len-1] = payload
    //   byte[12] = next-record pointer (0xFF = end of chain)
    std::vector<uint8_t> rec1(13, 0xFF);
    rec1[0]  = 0x02;
    rec1[1]  = 0x03;   // 3 valid bytes in payload
    rec1[2]  = 'A'; rec1[3] = 'B'; rec1[4] = 'C';
    rec1[12] = 0x02;   // points to record 2

    std::vector<uint8_t> rec2(13, 0xFF);
    rec2[0]  = 0x02;
    rec2[1]  = 0x02;   // 2 valid bytes in payload
    rec2[2]  = 'D'; rec2[3] = 'E';
    rec2[12] = 0xFF;   // end of chain

    const std::vector<std::vector<uint8_t>> ext1_records = { rec1, rec2 };

    // Act
    const std::vector<uint8_t> result =
        SimPhonebook::readExt1Chain(ext1_records, /*first_record_num=*/1);

    // Assert - should concatenate "ABC" + "DE" = 5 bytes
    ASSERT_EQ(result.size(), 5u);
    EXPECT_EQ(result[0], static_cast<uint8_t>('A'));
    EXPECT_EQ(result[1], static_cast<uint8_t>('B'));
    EXPECT_EQ(result[2], static_cast<uint8_t>('C'));
    EXPECT_EQ(result[3], static_cast<uint8_t>('D'));
    EXPECT_EQ(result[4], static_cast<uint8_t>('E'));
}

// ---------------------------------------------------------------------------
// Test 14: readExt1Chain - first_record_num = 0xFF → empty result
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, ReadExt1ChainInvalidFirstRecord)
{
    // Arrange - any non-empty ext1_records
    std::vector<uint8_t> rec(13, 0xFF);
    rec[0] = 0x02;
    const std::vector<std::vector<uint8_t>> ext1_records = { rec };

    // Act - passing 0xFF as the first record number means "no chain"
    const std::vector<uint8_t> result =
        SimPhonebook::readExt1Chain(ext1_records, /*first_record_num=*/0xFF);

    // Assert
    EXPECT_TRUE(result.empty());
}

// ---------------------------------------------------------------------------
// Test 15: writeExt1Chain - allocates consecutive free slots correctly
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, WriteExt1ChainAllocatesSlots)
{
    // Arrange - 3 free EXT1 slots (all 0xFF), 12 extra bytes → needs 2 records
    // New EXT1 layout: byte[1]=length, byte[2..11]=payload (10 bytes max), byte[12]=next.
    // 12 bytes → record 1 holds 10 bytes, record 2 holds 2 bytes.
    std::vector<std::vector<uint8_t>> ext1_records(3, std::vector<uint8_t>(13, 0xFF));

    const std::vector<uint8_t> extra_bytes = {
        0x01, 0x02, 0x03, 0x04, 0x05,
        0x06, 0x07, 0x08, 0x09, 0x0A,
        0x0B, 0x0C   // 12 bytes → 2 records (10 + 2)
    };

    // Act
    const uint8_t first_slot = SimPhonebook::writeExt1Chain(extra_bytes, ext1_records);

    // Assert - first slot = record 1 (1-based)
    EXPECT_EQ(first_slot, 1u);

    // Record 1 (new layout): type=0x02, byte[1]=10 (length), byte[2..11]=first 10 bytes, byte[12]=next
    EXPECT_EQ(ext1_records[0][0],  0x02u);
    EXPECT_EQ(ext1_records[0][1],  10u);     // length field: 10 valid payload bytes
    for (int i = 0; i < 10; ++i)
    {
        EXPECT_EQ(ext1_records[0][static_cast<std::size_t>(2 + i)],
                  extra_bytes[static_cast<std::size_t>(i)])
            << "Mismatch at payload byte " << i;
    }
    EXPECT_EQ(ext1_records[0][12], 0x02u);   // next = record 2

    // Record 2 (new layout): type=0x02, byte[1]=2 (length), byte[2..3]=last 2 bytes, rest=0xFF, next=0xFF
    EXPECT_EQ(ext1_records[1][0],  0x02u);
    EXPECT_EQ(ext1_records[1][1],  0x02u);   // length field: 2 valid payload bytes
    EXPECT_EQ(ext1_records[1][2],  0x0Bu);   // payload byte 0 (extra_bytes[10])
    EXPECT_EQ(ext1_records[1][3],  0x0Cu);   // payload byte 1 (extra_bytes[11])
    EXPECT_EQ(ext1_records[1][4],  0xFFu);   // padding
    EXPECT_EQ(ext1_records[1][12], 0xFFu);   // end of chain

    // Record 3 must remain untouched (all 0xFF)
    for (const uint8_t b : ext1_records[2])
    {
        EXPECT_EQ(b, 0xFFu) << "Slot 3 should be untouched";
    }
}

// ---------------------------------------------------------------------------
// Test 16: readPhonebook with EF_EXT1 chain - full integration with MockSCardApi
//
// Simulates a USIM card where EF_ADN record 1 has a name "Hello" in the alpha
// field and an EXT1 pointer in the last alpha byte, followed by an EXT1 record
// that extends the name with " World".
// ---------------------------------------------------------------------------

TEST(PhonebookIntegration, ReadPhonebookWithExt1Chain)
{
    // -----------------------------------------------------------------------
    // Build the EF_ADN record
    // The name field is 14 bytes (record_length=28, 28-14=14).
    // Bytes 0..12 hold "Hello" (5 bytes) + 0xFF padding, byte 13 = EXT1 ptr=1.
    // -----------------------------------------------------------------------
    static constexpr uint8_t ADN_RECORD_LEN  = 28u;
    static constexpr uint8_t NAME_FIELD_LEN  = 14u;  // 28 - 14 = 14

    std::vector<uint8_t> adn_record(ADN_RECORD_LEN, 0xFF);
    // Name: "Hello" in unpacked GSM-7 (H=0x48,e=0x65,l=0x6C,l=0x6C,o=0x6F)
    adn_record[0] = 0x48; adn_record[1] = 0x65;
    adn_record[2] = 0x6C; adn_record[3] = 0x6C;
    adn_record[4] = 0x6F;
    // bytes 5..12 are 0xFF (padding within the name prefix)
    adn_record[NAME_FIELD_LEN - 1u] = 0x01u;  // EXT1 pointer → record 1

    // Phone number: "123" → BCD 0x21 0x30; length byte = 2+1=3
    adn_record[NAME_FIELD_LEN]      = 0x03u;  // bcd_length_byte = 2+1
    adn_record[NAME_FIELD_LEN + 1u] = 0x81u;  // TON/NPI domestic
    adn_record[NAME_FIELD_LEN + 2u] = 0x21u;  // BCD: '1','2'
    adn_record[NAME_FIELD_LEN + 3u] = 0xF3u;  // BCD: '3', padding

    // -----------------------------------------------------------------------
    // Build the EF_EXT1 record: " World" = 6 bytes, all in one EXT1 record
    // (space=0x20, W=0x57, o=0x6F, r=0x72, l=0x6C, d=0x64)
    // New EXT1 layout (TS 151 011 §10.5.10):
    //   byte[0]  = 0x02 (type: additional data)
    //   byte[1]  = 6    (length of valid payload)
    //   byte[2..7] = " World" bytes
    //   byte[8..11] = 0xFF padding
    //   byte[12] = 0xFF (end of chain)
    // -----------------------------------------------------------------------
    std::vector<uint8_t> ext1_record(13, 0xFF);
    ext1_record[0] = 0x02u;  // type: additional data
    ext1_record[1] = 0x06u;  // length: 6 valid bytes
    ext1_record[2] = 0x20u;  ext1_record[3] = 0x57u;
    ext1_record[4] = 0x6Fu;  ext1_record[5] = 0x72u;
    ext1_record[6] = 0x6Cu;  ext1_record[7] = 0x64u;
    // bytes 8..11 are 0xFF padding
    ext1_record[12] = 0xFFu; // end of chain

    // -----------------------------------------------------------------------
    // Build FCI blocks
    // -----------------------------------------------------------------------
    const std::vector<uint8_t> adn_fci =
        make_fci(ADN_RECORD_LEN, /*num_records=*/1, 0x6F3A);

    // EF_PBR: single record with tag 0xC0 (ADN FID) + tag 0xC2 (EXT1 FID)
    const std::vector<uint8_t> pbr_record_data = {
        0xC0, 0x02, 0x6F, 0x3A,
        0xC2, 0x02, 0x6F, 0x4A
    };
    const std::vector<uint8_t> pbr_fci =
        make_fci(static_cast<uint8_t>(pbr_record_data.size()),
                 /*num_records=*/1,
                 0x4F30);

    const std::vector<uint8_t> ext1_fci =
        make_fci(13u, /*num_records=*/1, 0x6F4A);

    // -----------------------------------------------------------------------
    // Set up mock
    // -----------------------------------------------------------------------
    MockSCardApi mock_api;
    EXPECT_CALL(mock_api, activeProtocol())
        .WillRepeatedly(Return(SCARD_PROTOCOL_T0));

    const auto sw9000      = make_pb_response({},               0x90, 0x00);
    const auto pbr_fci_r   = make_pb_response(pbr_fci,          0x90, 0x00);
    const auto pbr_rec_r   = make_pb_response(pbr_record_data,  0x90, 0x00);
    const auto ext1_fci_r  = make_pb_response(ext1_fci,         0x90, 0x00);
    const auto ext1_rec_r  = make_pb_response(ext1_record,      0x90, 0x00);
    const auto adn_fci_r   = make_pb_response(adn_fci,          0x90, 0x00);
    const auto adn_rec_r   = make_pb_response(adn_record,       0x90, 0x00);

    // APDU sequence for readPhonebook(ADN, use_ext1=true) on a USIM:
    //
    // selectEfWithFallback (EF_ADN, USIM path - succeeds first try):
    //   1  SELECT MF
    //   2  SELECT ADF_USIM
    //   3  SELECT EF_ADN      (returns FCI)
    //
    // loadExt1Records():
    //   4  SELECT MF         (EF_PBR path step 1)
    //   5  SELECT ADF_USIM   (EF_PBR path step 2)
    //   6  SELECT EF_PBR     (EF_PBR path step 3, returns FCI)
    //   7  READ RECORD 1     (EF_PBR record)
    //   8  SELECT MF         (EF_EXT1 path step 1)
    //   9  SELECT ADF_USIM   (EF_EXT1 path step 2)
    //  10  SELECT EF_EXT1    (EF_EXT1 path step 3, returns FCI)
    //  11  READ RECORD 1     (EF_EXT1 record)
    //
    // re-select EF_ADN (after loadExt1Records() navigated away):
    //  12  SELECT MF
    //  13  SELECT ADF_USIM
    //  14  SELECT EF_ADN      (no FCI needed)
    //
    // readRecord:
    //  15  READ RECORD 1      (ADN record)

    EXPECT_CALL(mock_api, transmit(_, _, _, _, _, _, _))
        .WillOnce(DoAll(  // 1: SELECT MF (ADN path)
            SetArrayArgument<5>(sw9000.data(),     sw9000.data()     + sw9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 2: SELECT ADF_USIM (ADN path)
            SetArrayArgument<5>(sw9000.data(),     sw9000.data()     + sw9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 3: SELECT EF_ADN (returns FCI)
            SetArrayArgument<5>(adn_fci_r.data(),  adn_fci_r.data()  + adn_fci_r.size()),
            SetArgPointee<6>(static_cast<DWORD>(adn_fci_r.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 4: SELECT MF (PBR path)
            SetArrayArgument<5>(sw9000.data(),     sw9000.data()     + sw9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 5: SELECT ADF_USIM (PBR path)
            SetArrayArgument<5>(sw9000.data(),     sw9000.data()     + sw9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 6: SELECT EF_PBR
            SetArrayArgument<5>(pbr_fci_r.data(),  pbr_fci_r.data()  + pbr_fci_r.size()),
            SetArgPointee<6>(static_cast<DWORD>(pbr_fci_r.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 7: READ RECORD 1 of EF_PBR
            SetArrayArgument<5>(pbr_rec_r.data(),  pbr_rec_r.data()  + pbr_rec_r.size()),
            SetArgPointee<6>(static_cast<DWORD>(pbr_rec_r.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 8: SELECT MF (EXT1 path)
            SetArrayArgument<5>(sw9000.data(),     sw9000.data()     + sw9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 9: SELECT ADF_USIM (EXT1 path)
            SetArrayArgument<5>(sw9000.data(),     sw9000.data()     + sw9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 10: SELECT EF_EXT1
            SetArrayArgument<5>(ext1_fci_r.data(), ext1_fci_r.data() + ext1_fci_r.size()),
            SetArgPointee<6>(static_cast<DWORD>(ext1_fci_r.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 11: READ RECORD 1 of EF_EXT1
            SetArrayArgument<5>(ext1_rec_r.data(), ext1_rec_r.data() + ext1_rec_r.size()),
            SetArgPointee<6>(static_cast<DWORD>(ext1_rec_r.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 12: SELECT MF (re-select EF_ADN after loadExt1Records)
            SetArrayArgument<5>(sw9000.data(),     sw9000.data()     + sw9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 13: SELECT ADF_USIM (re-select EF_ADN)
            SetArrayArgument<5>(sw9000.data(),     sw9000.data()     + sw9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 14: SELECT EF_ADN (no FCI)
            SetArrayArgument<5>(sw9000.data(),     sw9000.data()     + sw9000.size()),
            SetArgPointee<6>(static_cast<DWORD>(sw9000.size())),
            Return(SCARD_S_SUCCESS)))
        .WillOnce(DoAll(  // 15: READ RECORD 1 of EF_ADN
            SetArrayArgument<5>(adn_rec_r.data(),  adn_rec_r.data()  + adn_rec_r.size()),
            SetArgPointee<6>(static_cast<DWORD>(adn_rec_r.size())),
            Return(SCARD_S_SUCCESS)));

    SimFilesystem fs(mock_api);
    SimPhonebook  pb(fs, /*is_usim=*/true);

    // Act
    std::vector<PhonebookEntry> entries;
    ASSERT_NO_THROW(entries = pb.readPhonebook(PhonebookEfType::ADN, /*use_ext1=*/true));

    // Assert
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_FALSE(entries[0].is_empty);
    // The EXT1 chain reassembly path in readPhonebook() does split the decoded
    // full name on the first space to populate surname and names separately.
    // (Note: the base decodeAdnRecord() path places the entire name in surname
    // and leaves names empty; the split only occurs here in the EXT1 chain path.)
    // "Hello World" → surname="Hello", names="World"
    EXPECT_EQ(entries[0].surname, "Hello");
    EXPECT_EQ(entries[0].given_names,   "World");
    EXPECT_EQ(entries[0].number,  "123");
}

// ---------------------------------------------------------------------------
// ShortenName tests
//
// shortenName(surname, names, max_chars) rules:
//   N=0 or surname empty → ""
//   N=1                  → first character of surname (even when names present)
//   Case A - names is empty (N >= 2):
//     surname limit = max_chars   (full budget to surname)
//   Case B - names is non-empty (N >= 2):
//     surname limit = max_chars - 1   (one char reserved for given names)
//     given-name limit = max_chars - surname_chars_taken
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Case A: surname only - full N budget goes to surname
// ---------------------------------------------------------------------------

TEST(ShortenName, SurnameOnly_WithinLimit)
{
    // "Smith" is 5 chars; N=8 → fits entirely, returned unchanged
    EXPECT_EQ(SimPhonebook::shortenName("Smith", "", 8), "Smith");
}

TEST(ShortenName, SurnameOnly_ExactlyAtLimit)
{
    // "Smith" is 5 chars; N=5 → exactly at limit, returned unchanged
    EXPECT_EQ(SimPhonebook::shortenName("Smith", "", 5), "Smith");
}

TEST(ShortenName, SurnameOnly_ExceedsLimit)
{
    // "Johnson" is 7 chars; N=4 → truncated to "John" (4 chars)
    // surname limit = N = 4 (no given names present)
    EXPECT_EQ(SimPhonebook::shortenName("Johnson", "", 4), "John");
}

// ---------------------------------------------------------------------------
// N=1: single character always comes from surname
// ---------------------------------------------------------------------------

TEST(ShortenName, N1_SurnameOnly)
{
    // N=1, no given names → first char of surname
    EXPECT_EQ(SimPhonebook::shortenName("Smith", "", 1), "S");
}

TEST(ShortenName, N1_WithNames_TakesFromSurname)
{
    // N=1 with given names present → still takes from surname, not from names
    EXPECT_EQ(SimPhonebook::shortenName("Jones", "Alice", 1), "J");
}

TEST(ShortenName, N1_WithNames_MultibyteSurname)
{
    // surname="Čech" = Č(2 bytes) e c h = 4 code points
    // N=1, names="Jan" → first code point of surname = "Č"
    const std::string cech = "\xC4\x8C" "ech";  // "Čech"
    const std::string c    = "\xC4\x8C";       // "Č"
    EXPECT_EQ(SimPhonebook::shortenName(cech, "Jan", 1), c);
}

// ---------------------------------------------------------------------------
// Case B: surname + given names - surname limit is N-1 (N >= 2)
// ---------------------------------------------------------------------------

TEST(ShortenName, WithNames_SurnameWithinBudget)
{
    // surname="Li" (2 chars), names="Wei" (3 chars), N=6
    // surname budget = min(N-1, 2) = min(5, 2) = 2  → "Li"  (fits fully)
    // names  budget  = N - 2 = 4                    → "Wei" (fits fully)
    // result = "Li" + "Wei" = "LiWei"
    EXPECT_EQ(SimPhonebook::shortenName("Li", "Wei", 6), "LiWei");
}

TEST(ShortenName, WithNames_SurnameExactlyAtBudget)
{
    // surname="Jones" (5 chars), names="Alice" (5 chars), N=6
    // surname budget = min(N-1, 5) = min(5, 5) = 5  → "Jones" (full surname)
    // names  budget  = N - 5 = 1                    → "A"
    // result = "JonesA"
    EXPECT_EQ(SimPhonebook::shortenName("Jones", "Alice", 6), "JonesA");
}

TEST(ShortenName, WithNames_SurnameExceedsBudget)
{
    // surname="Johnson" (7 chars), names="Bob" (3 chars), N=6
    // surname budget = min(N-1, 7) = min(5, 7) = 5  → "Johns"  (truncated)
    // names  budget  = N - 5 = 1                    → "B"
    // result = "JohnsB"
    EXPECT_EQ(SimPhonebook::shortenName("Johnson", "Bob", 6), "JohnsB");
}

// ---------------------------------------------------------------------------
// Multi-byte UTF-8: code points counted, not bytes
// ---------------------------------------------------------------------------

TEST(ShortenName, SurnameOnly_MultibyteChars)
{
    // "Novák" = N(1) o(1) v(1) á(2 bytes) k(1) = 5 code points, 6 UTF-8 bytes
    // N=4 → first 4 code points = "Nova" (á is the 4th code point → "Nová")
    // UTF-8: N=0x4E o=0x6F v=0x76 á=0xC3 0xA1  →  "Nov\xC3\xA1"
    const std::string novak = "Nov\xC3\xA1k";   // "Novák"
    const std::string nova  = "Nov\xC3\xA1";    // "Nová"
    EXPECT_EQ(SimPhonebook::shortenName(novak, "", 4), nova);
}

TEST(ShortenName, WithNames_MultibyteChars)
{
    // surname="Dvořák" = D v o ř á k = 6 code points (8 UTF-8 bytes)
    //   UTF-8: D=0x44 v=0x76 o=0x6F ř=0xC5 0x99 á=0xC3 0xA1 k=0x6B
    // names="Jan" = 3 code points, N=5
    // surname budget = min(N-1, 6) = min(4, 6) = 4  → "Dvoř"
    //   UTF-8 of "Dvoř": D=0x44 v=0x76 o=0x6F ř=0xC5 0x99
    // names  budget  = N - 4 = 1                    → "J"
    // result = "DvořJ"
    const std::string dvorak = "Dvo\xC5\x99\xC3\xA1k";  // "Dvořák"
    const std::string dvorj  = "Dvo\xC5\x99J";           // "DvořJ"
    EXPECT_EQ(SimPhonebook::shortenName(dvorak, "Jan", 5), dvorj);
}

} // namespace simcm
