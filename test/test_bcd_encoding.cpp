/**
 * @file test_bcd_encoding.cpp
 * @brief Unit tests for BCD phone number encoding and decoding.
 *
 * Tests SimPhonebook::encodeBcdNumber() and SimPhonebook::decodeBcdNumber()
 * against ETSI TS 151 011 clause 10.5.1.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "pcsc_types_stub.hpp"   // MUST be first - suppresses real <winscard.h>

#include <gtest/gtest.h>

#include "../src/sim_phonebook.hpp"

using namespace simcm;

// ---------------------------------------------------------------------------
// decodeBcdNumber tests
// ---------------------------------------------------------------------------

TEST(BcdDecode, DecodeDomesticNumber)
{
    // Arrange: domestic number 0123456789, TON/NPI = 0x81 (unknown/ISDN)
    const std::vector<uint8_t> bcd_bytes = { 0x10, 0x32, 0x54, 0x76, 0x98 };
    const uint8_t number_length = 10;   // 10 semi-octets
    const uint8_t ton_npi       = 0x81;

    // Act
    const std::string decoded = SimPhonebook::decodeBcdNumber(bcd_bytes,
                                                               number_length,
                                                               ton_npi);
    // Assert: these are the same BCD bytes produced by EncodeDomesticNumber
    EXPECT_EQ(decoded, "0123456789");
}

TEST(BcdDecode, DecodeInternationalNumber)
{
    // Arrange: international number 441234567890, TON = 001 (international)
    // Digits packed as BCD: 44 12 34 56 78 90
    const std::vector<uint8_t> bcd_bytes = { 0x44, 0x21, 0x43, 0x65, 0x87, 0x09 };
    const uint8_t number_length = 12;  // 12 semi-octets
    const uint8_t ton_npi       = 0x91; // TON = international (bits 6-4 = 001)

    // Act
    const std::string decoded = SimPhonebook::decodeBcdNumber(bcd_bytes,
                                                               number_length,
                                                               ton_npi);
    // Assert: international number gets '+' prefix
    EXPECT_EQ(decoded, "+441234567890");
}

TEST(BcdDecode, DecodeNumberWithOddDigitCount)
{
    // Arrange: 7-digit number 1234567 → packed as 21 43 65 F7
    const std::vector<uint8_t> bcd_bytes = { 0x21, 0x43, 0x65, 0xF7 };
    const uint8_t number_length = 7;   // 7 semi-octets (last nibble padded with 0xF)
    const uint8_t ton_npi       = 0x81;

    // Act
    const std::string decoded = SimPhonebook::decodeBcdNumber(bcd_bytes,
                                                               number_length,
                                                               ton_npi);
    // Assert: only 7 digits returned (0xF padding dropped)
    EXPECT_EQ(decoded, "1234567");
}

TEST(BcdDecode, DecodeEmptyWhenNumberLengthIsZero)
{
    // Arrange
    const std::vector<uint8_t> bcd_bytes = { 0x21, 0x43 };
    const uint8_t number_length = 0;
    const uint8_t ton_npi       = 0x81;

    // Act
    const std::string decoded = SimPhonebook::decodeBcdNumber(bcd_bytes,
                                                               number_length,
                                                               ton_npi);
    // Assert
    EXPECT_TRUE(decoded.empty());
}

TEST(BcdDecode, DecodeEmptyWhenNumberLengthIsFF)
{
    // Arrange: 0xFF length means "no number stored"
    const std::vector<uint8_t> bcd_bytes = { 0xFF, 0xFF };
    const uint8_t number_length = 0xFF;
    const uint8_t ton_npi       = 0xFF;

    // Act
    const std::string decoded = SimPhonebook::decodeBcdNumber(bcd_bytes,
                                                               number_length,
                                                               ton_npi);
    // Assert
    EXPECT_TRUE(decoded.empty());
}

// ---------------------------------------------------------------------------
// encodeBcdNumber tests
// ---------------------------------------------------------------------------

TEST(BcdEncode, EncodeDomesticNumber)
{
    // Arrange
    const std::string number_string = "0123456789";
    const std::size_t max_bcd_bytes = 10;
    uint8_t ton_npi = 0;

    // Act
    const std::vector<uint8_t> bcd_bytes =
        SimPhonebook::encodeBcdNumber(number_string, max_bcd_bytes, ton_npi);

    // Assert: domestic → TON/NPI = 0x81
    EXPECT_EQ(ton_npi, 0x81);
    // 10 digits → 5 BCD bytes
    ASSERT_EQ(bcd_bytes.size(), 5u);
    // First byte: low nibble = 0, high nibble = 1 → 0x10
    EXPECT_EQ(bcd_bytes[0], 0x10);
    EXPECT_EQ(bcd_bytes[1], 0x32);
    EXPECT_EQ(bcd_bytes[2], 0x54);
    EXPECT_EQ(bcd_bytes[3], 0x76);
    EXPECT_EQ(bcd_bytes[4], 0x98);
}

TEST(BcdEncode, EncodeInternationalNumber)
{
    // Arrange: '+' prefix triggers TON = international
    const std::string number_string = "+420123456789";
    const std::size_t max_bcd_bytes = 10;
    uint8_t ton_npi = 0;

    // Act
    const std::vector<uint8_t> bcd_bytes =
        SimPhonebook::encodeBcdNumber(number_string, max_bcd_bytes, ton_npi);

    // Assert: international → TON/NPI = 0x91
    EXPECT_EQ(ton_npi, 0x91);
    // Digits: 420123456789 = 12 digits → 6 BCD bytes
    ASSERT_EQ(bcd_bytes.size(), 6u);
    // First two digits '4','2' → low nibble 4, high nibble 2 → byte 0x24
    EXPECT_EQ(bcd_bytes[0], 0x24);
    // Digits '0','1' → 0x10
    EXPECT_EQ(bcd_bytes[1], 0x10);
}

TEST(BcdEncode, EncodeSpecialCharacters)
{
    // Arrange: * → 0x0A, # → 0x0B, p (pause) → 0x0C, w (wait) → 0x0D
    const std::string number_string = "*#pw";
    const std::size_t max_bcd_bytes = 10;
    uint8_t ton_npi = 0;

    // Act
    const std::vector<uint8_t> bcd_bytes =
        SimPhonebook::encodeBcdNumber(number_string, max_bcd_bytes, ton_npi);

    // Assert: 4 special chars → 2 BCD bytes
    ASSERT_EQ(bcd_bytes.size(), 2u);
    // * = 0x0A, # = 0x0B → byte: low=0x0A, high=0x0B → 0xBA
    EXPECT_EQ(bcd_bytes[0], 0xBA);
    // p = 0x0C, w = 0x0D → byte: low=0x0C, high=0x0D → 0xDC
    EXPECT_EQ(bcd_bytes[1], 0xDC);
}

TEST(BcdEncode, EncodeOddDigitNumberHasPaddingNibble)
{
    // Arrange: 3 digits → 2 BCD bytes; last byte has 0xF as high nibble
    const std::string number_string = "123";
    const std::size_t max_bcd_bytes = 10;
    uint8_t ton_npi = 0;

    // Act
    const std::vector<uint8_t> bcd_bytes =
        SimPhonebook::encodeBcdNumber(number_string, max_bcd_bytes, ton_npi);

    // Assert
    ASSERT_EQ(bcd_bytes.size(), 2u);
    // digits '1','2' → low=1, high=2 → 0x21
    EXPECT_EQ(bcd_bytes[0], 0x21);
    // digit '3', padding → low=3, high=0xF → 0xF3
    EXPECT_EQ(bcd_bytes[1], 0xF3);
}

TEST(BcdEncode, EncodeEmptyNumberReturnsEmptyVector)
{
    // Arrange
    const std::string number_string = "";
    const std::size_t max_bcd_bytes = 10;
    uint8_t ton_npi = 0xFF;

    // Act
    const std::vector<uint8_t> bcd_bytes =
        SimPhonebook::encodeBcdNumber(number_string, max_bcd_bytes, ton_npi);

    // Assert: empty input → empty output, TON/NPI unchanged at default 0x81
    EXPECT_TRUE(bcd_bytes.empty());
}

TEST(BcdEncode, EncodeRespectsMaxBcdBytesLimit)
{
    // Arrange: 10 digits but max_bcd_bytes = 3 → only 6 digits encoded
    const std::string number_string = "1234567890";
    const std::size_t max_bcd_bytes = 3;
    uint8_t ton_npi = 0;

    // Act
    const std::vector<uint8_t> bcd_bytes =
        SimPhonebook::encodeBcdNumber(number_string, max_bcd_bytes, ton_npi);

    // Assert: capped at 3 bytes
    EXPECT_EQ(bcd_bytes.size(), max_bcd_bytes);
}

// ---------------------------------------------------------------------------
// Round-trip test
// ---------------------------------------------------------------------------

TEST(BcdRoundTrip, EncodeDecodePreservesNumber)
{
    // Arrange
    const std::string original_number = "+441632960123";
    const std::size_t max_bcd_bytes   = 10;
    uint8_t ton_npi = 0;

    // Act: encode then decode
    const std::vector<uint8_t> bcd_bytes =
        SimPhonebook::encodeBcdNumber(original_number, max_bcd_bytes, ton_npi);
    // num_semi_octets = number of actual digits (strip the leading '+')
    const uint8_t num_semi_octets =
        static_cast<uint8_t>(original_number.size() - 1);
    const std::string decoded_number =
        SimPhonebook::decodeBcdNumber(bcd_bytes, num_semi_octets, ton_npi);

    // Assert: round-trip preserves the number (minus leading '+' which is encoded in ton_npi)
    // The decoded number includes '+' because ton_npi = 0x91
    EXPECT_EQ(decoded_number, original_number);
}

// ---------------------------------------------------------------------------
// BCD nibble 0x0E expansion digit ('e') round-trip tests
// ---------------------------------------------------------------------------

TEST(BcdRoundTrip, EncodeDecodeExpansionDigit)
{
    // ETSI TS 151 011 Table 10.5.1: nibble 0x0E is the "expansion" digit.
    // We encode it as the character 'e' for round-trip fidelity.
    //
    // Synthesise raw BCD bytes where nibble 0x0E appears:
    //   byte 0x1E  → low nibble = 0x01 ('1'), high nibble = 0x0E ('e')
    //   byte 0xF2  → low nibble = 0x02 ('2'), high nibble = 0x0F (padding)
    // number_length = 3 semi-octets → digits: '1', 'e', '2'
    const std::vector<uint8_t> bcd_bytes = { 0xE1, 0xF2 };
    const uint8_t number_length = 3;
    const uint8_t ton_npi       = 0x81;

    // Act: decode
    const std::string decoded = SimPhonebook::decodeBcdNumber(
        bcd_bytes, number_length, ton_npi);

    // Assert: 0x0E is decoded as 'e'
    EXPECT_EQ(decoded, "1e2");
}

TEST(BcdRoundTrip, EncodeThenDecodeExpansionDigitPreserved)
{
    // Verify the full encode → decode round-trip for a number containing 'e'.
    const std::string original  = "1e2";
    const std::size_t max_bytes = 10;
    uint8_t ton_npi = 0x81;

    // Act
    const std::vector<uint8_t> bcd_bytes =
        SimPhonebook::encodeBcdNumber(original, max_bytes, ton_npi);

    // After encoding "1e2" (3 semi-octets):
    //   nibble[0]=0x01, nibble[1]=0x0E, nibble[2]=0x02, nibble[3]=0x0F(pad)
    //   → byte[0] = 0xE1, byte[1] = 0xF2
    ASSERT_EQ(bcd_bytes.size(), 2u);
    EXPECT_EQ(bcd_bytes[0], 0xE1u);
    EXPECT_EQ(bcd_bytes[1], 0xF2u);

    // Decode back
    const std::string decoded = SimPhonebook::decodeBcdNumber(
        bcd_bytes, static_cast<uint8_t>(original.size()), ton_npi);

    EXPECT_EQ(decoded, original);
}
