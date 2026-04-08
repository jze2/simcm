/**
 * @file test_ucs2_encoding.cpp
 * @brief Unit tests for UCS-2 name encoding and decoding.
 *
 * Tests SimPhonebook::encodeUcs2Name() and SimPhonebook::decodeUcs2Name().
 * Covers the 0x80 (raw UCS-2 BE), 0x81 and 0x82 (compact forms) markers
 * as defined in ETSI TS 102 221 Annex A.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "pcsc_types_stub.hpp"   // MUST be first - suppresses real <winscard.h>

#include <gtest/gtest.h>

#include "../src/sim_phonebook.hpp"

using namespace simcm;

// ---------------------------------------------------------------------------
// decodeUcs2Name - 0x80 marker (raw UCS-2 BE)
// ---------------------------------------------------------------------------

TEST(Ucs2Decode, Marker0x80DecodesRawUcs2Be)
{
    // Arrange: 0x80 marker followed by UCS-2 BE code points for "Hi"
    // 'H' = U+0048, 'i' = U+0069
    const std::vector<uint8_t> encoded = {
        0x80,           // UCS-2 BE marker
        0x00, 0x48,     // 'H'
        0x00, 0x69      // 'i'
    };

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, "Hi");
}

TEST(Ucs2Decode, Marker0x80DecodesNonAsciiCodePoints)
{
    // Arrange: 0x80 marker + UCS-2 for U+00E9 ('é') and U+010D ('č')
    const std::vector<uint8_t> encoded = {
        0x80,           // UCS-2 BE marker
        0x00, 0xE9,     // 'é' (U+00E9)
        0x01, 0x0D      // 'č' (U+010D)
    };

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert: output is UTF-8 "\xc3\xa9\xc4\x8d" = "éč"
    EXPECT_EQ(decoded, "\xc3\xa9\xc4\x8d");
}

TEST(Ucs2Decode, Marker0x80StopsAtFFFFPadding)
{
    // Arrange: 0x80 + 'A' + 0xFFFF padding sentinel
    const std::vector<uint8_t> encoded = {
        0x80,
        0x00, 0x41,     // 'A'
        0xFF, 0xFF      // padding sentinel
    };

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert: only 'A' is returned
    EXPECT_EQ(decoded, "A");
}

// ---------------------------------------------------------------------------
// decodeUcs2Name - 0x81 marker (compact form 1)
// ---------------------------------------------------------------------------

TEST(Ucs2Decode, Marker0x81DecodesCompactForm)
{
    // Arrange: compact form 1
    // byte[0] = 0x81
    // byte[1] = 2 (number of characters)
    // byte[2] = 0x04 (base pointer: 0x04 << 7 = 0x0200, i.e. Latin Extended block)
    // byte[3] = 0x01 | 0x80 (high bit set → UCS-2; code = 0x0200 | 0x01 = U+0201 'ȁ')
    // byte[4] = 0x41       (high bit clear → GSM7 code 0x41 = 'A')
    const std::vector<uint8_t> encoded = {
        0x81,
        0x02,           // 2 characters
        0x04,           // base pointer → 0x0200
        0x80 | 0x01,    // UCS-2: 0x0200 | 0x01 = U+0201
        0x41            // GSM7 'A'
    };

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert: U+0201 in UTF-8 is \xC8\x81; then 'A'
    EXPECT_EQ(decoded, "\xc8\x81" "A");
}

// ---------------------------------------------------------------------------
// decodeUcs2Name - 0x82 marker (compact form 2)
// ---------------------------------------------------------------------------

TEST(Ucs2Decode, Marker0x82DecodesCompactForm)
{
    // Arrange: compact form 2
    // byte[0] = 0x82
    // byte[1] = 1 (number of characters)
    // byte[2..3] = 0x01, 0x00 (base pointer = 0x0100, Latin Extended-A)
    // byte[4] = 0x80 | 0x0C (UCS-2: 0x0100 + 0x0C = U+010C 'Č')
    const std::vector<uint8_t> encoded = {
        0x82,
        0x01,           // 1 character
        0x01, 0x00,     // base pointer = 0x0100
        0x80 | 0x0C     // UCS-2: 0x0100 + 0x0C = U+010C
    };

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert: U+010C 'Č' in UTF-8 is \xC4\x8C
    EXPECT_EQ(decoded, "\xc4\x8c");
}

// ---------------------------------------------------------------------------
// decodeUcs2Name - no marker (fallback to GSM7)
// ---------------------------------------------------------------------------

TEST(Ucs2Decode, NoMarkerFallsBackToGsm7Decoding)
{
    // Arrange: 'H','e','l','l','o' as GSM-7 unpacked bytes (one byte per character,
    // ETSI TS 151 011 §10.6.1).  The no-marker path in decodeUcs2Name() treats the
    // raw alpha bytes as an unpacked GSM-7 stream, so we supply the ASCII values
    // directly (they are identical to their GSM-7 code points for basic Latin).
    const std::vector<uint8_t> gsm7_unpacked = { 0x48, 0x65, 0x6C, 0x6C, 0x6F }; // "Hello"

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(gsm7_unpacked);

    // Assert: decoded as GSM-7 unpacked → plain UTF-8 "Hello"
    EXPECT_EQ(decoded, "Hello");
}

// ---------------------------------------------------------------------------
// encodeUcs2Name - 0x80 form
// ---------------------------------------------------------------------------

TEST(Ucs2Encode, EncodeAsciiStringProduces0x80Marker)
{
    // Arrange
    const std::string input = "Hi";
    const std::size_t max_bytes = 32;

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeUcs2Name(input, max_bytes);

    // Assert: first byte is 0x80 marker
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[0], 0x80);
    // 'H' = UCS-2 0x0048
    ASSERT_GE(encoded.size(), 3u);
    EXPECT_EQ(encoded[1], 0x00);
    EXPECT_EQ(encoded[2], 0x48);
    // 'i' = UCS-2 0x0069
    ASSERT_GE(encoded.size(), 5u);
    EXPECT_EQ(encoded[3], 0x00);
    EXPECT_EQ(encoded[4], 0x69);
}

TEST(Ucs2Encode, EncodingRespectsMaxBytesLimit)
{
    // Arrange: "ABCD" → needs 1 + 4*2 = 9 bytes; limit to 5 → only 1 char fits
    const std::string input = "ABCD";
    const std::size_t max_bytes = 5;  // marker + 2 bytes (1 UCS-2 pair)

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeUcs2Name(input, max_bytes);

    // Assert: at most max_bytes
    EXPECT_LE(encoded.size(), max_bytes);
}

TEST(Ucs2Encode, EmptyInputReturnsEmpty)
{
    // Arrange
    const std::string empty;
    const std::size_t max_bytes = 32;

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeUcs2Name(empty, max_bytes);

    // Assert
    EXPECT_TRUE(encoded.empty());
}

// ---------------------------------------------------------------------------
// encodeUcs2Name - 0x81 compact form
// ---------------------------------------------------------------------------

TEST(Ucs2Encode, Compact0x81EmittedForWindowableLatinExtendedString)
{
    // Arrange: "Čeněk" - all non-ASCII code points in Latin Extended-A
    // (U+010C Č, U+0065 e, U+0148 ň, U+0115 ě, U+006B k)
    // Non-GSM-7: Č=U+010C, ň=U+0148, ě=U+0115 - all in window U+0100..U+017F
    // GSM-7: e=0x65, k=0x6B
    const std::string input = "\xc4\x8c""e\xc5\x88\xc4\x95k";  // "Čeněk"
    const std::size_t max_bytes = 32;

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeUcs2Name(input, max_bytes);

    // Assert: compact form 0x81
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[0], 0x81);

    // 0x81 encoded size = 3 + N chars = 3 + 5 = 8 bytes
    // 0x80 encoded size = 1 + 5*2 = 11 bytes - compact wins
    EXPECT_EQ(encoded.size(), 8u);

    // N = 5
    EXPECT_EQ(encoded[1], 5u);
}

TEST(Ucs2Encode, Compact0x81IsShorterThan0x80ForSameName)
{
    // Arrange: "Říha" - Ř=U+0158, í=U+00ED, h, a
    // Non-GSM-7: Ř=U+0158, í=U+00ED - in window U+0080..U+01FF
    // Wait: U+00ED and U+0158 span > 128 codepoints → may need 0x82.
    // Use a name entirely in U+0100..U+017F to guarantee 0x81.
    // "Čšž" - all in U+0100..U+017F
    const std::string input = "\xc4\x8c\xc5\xa1\xc5\xbe";  // "Čšž"
    const std::size_t max_bytes = 32;

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeUcs2Name(input, max_bytes);

    // Assert: compact form chosen
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[0], 0x81);

    // 0x81: 3 + 3 = 6 bytes vs 0x80: 1 + 6 = 7 bytes
    EXPECT_LT(encoded.size(), 1u + 3u * 2u);
}

TEST(Ucs2Encode, Compact0x81RoundTrip)
{
    // Arrange: pure Latin Extended-A name
    const std::string original = "\xc4\x8c\xc5\xa1\xc5\xbe";  // "Čšž"
    const std::size_t max_bytes = 32;

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeUcs2Name(original, max_bytes);
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert: lossless round-trip
    EXPECT_EQ(decoded, original);
}

TEST(Ucs2Encode, Compact0x81MixedGsm7AndUcs2RoundTrip)
{
    // Arrange: "Čeněk" - mix of GSM-7 (e, k) and non-GSM-7 (Č, ň, ě)
    const std::string original = "\xc4\x8c""e\xc5\x88\xc4\x95k";  // "Čeněk"
    const std::size_t max_bytes = 32;

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeUcs2Name(original, max_bytes);
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert: 0x81 form, lossless round-trip
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[0], 0x81);
    EXPECT_EQ(decoded, original);
}

TEST(Ucs2Encode, Compact0x81FitsMoreCharsInSameSpace)
{
    // Demonstrate that 0x81 allows storing a longer name in the same field size.
    // Field size = 11 bytes (typical short EF_ADN alpha field).
    //   0x80 fits: (11 - 1) / 2 = 5 characters
    //   0x81 fits: 11 - 3      = 8 characters
    // Use an 8-character Latin Extended-A name that would truncate under 0x80.
    const std::string eight_char_name =
        "\xc4\x8c\xc5\xa1\xc5\xbe\xc4\x8d\xc5\x99\xc5\xbe\xc4\xbe\xc5\xa4";
        // "ČšžčřžľŤ" - 8 chars all in U+0100..U+017F

    // Act: 0x81 encoding in 11-byte field
    const std::vector<uint8_t> encoded_compact =
        SimPhonebook::encodeUcs2Name(eight_char_name, 11);

    // Assert: compact form fits all 8 chars
    ASSERT_FALSE(encoded_compact.empty());
    EXPECT_EQ(encoded_compact[0], 0x81);
    EXPECT_EQ(encoded_compact[1], 8u);   // N = 8
    EXPECT_EQ(encoded_compact.size(), 11u);

    // Also verify round-trip
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded_compact);
    EXPECT_EQ(decoded, eight_char_name);
}

// ---------------------------------------------------------------------------
// encodeUcs2Name - 0x82 compact form
// ---------------------------------------------------------------------------

TEST(Ucs2Encode, Compact0x82EmittedWhenWindowExceedsBase8Range)
{
    // Arrange: characters in U+2000..U+206F (General Punctuation).
    // U+2018 ' (left single quotation mark), U+2019 ' (right single quotation mark)
    // base16 = U+2000; base8 = 0x2000 >> 7 = 0x40 - actually fits in 8 bits!
    // Use characters whose base16 >> 7 > 0xFE to force 0x82 specifically.
    // Cyrillic block U+0400..U+047F: base8 = 0x0400 >> 7 = 0x08 - still fits.
    // Characters in U+7F00..U+7F7F: base8 = 0x7F00 >> 7 = 0xFE - on the edge.
    // Characters in U+7F80..U+7FFF: base8 = 0x7F80 >> 7 = 0xFF - reserved → 0x82.
    // Use U+7F80 and U+7F81: UTF-8 = \xDF\x80 and \xDF\x81.
    // Actually these are in the private use area; let's verify encoding logic.
    const std::vector<uint8_t> encoded = {
        0x82,
        0x02,
        0x7F, 0x80,         // base = 0x7F80
        0x80 | 0x00,        // U+7F80 + 0 = U+7F80
        0x80 | 0x01         // U+7F80 + 1 = U+7F81
    };

    // Decode first to get the UTF-8 string
    const std::string original = SimPhonebook::decodeUcs2Name(encoded);

    // Re-encode
    const std::vector<uint8_t> reencoded =
        SimPhonebook::encodeUcs2Name(original, 32);

    // Assert: 0x82 was chosen (base8 = 0xFF is reserved, so 0x81 inapplicable)
    ASSERT_FALSE(reencoded.empty());
    EXPECT_EQ(reencoded[0], 0x82);

    // Round-trip
    const std::string decoded = SimPhonebook::decodeUcs2Name(reencoded);
    EXPECT_EQ(decoded, original);
}

TEST(Ucs2Encode, Compact0x82RoundTrip)
{
    // Arrange: Cyrillic "Борис" (Boris) - U+0411, U+043E, U+0440, U+0438, U+0441
    // All in U+0400..U+047F window; base8 = 0x0400>>7 = 0x08 → should be 0x81
    // To force 0x82, use characters spanning a window where base8 > 0xFE.
    // Handcraft input from 0x82-encoded bytes.
    const std::vector<uint8_t> encoded_82 = {
        0x82,
        0x03,
        0x7F, 0x80,         // base = 0x7F80
        0x80 | 0x10,        // U+7F90
        0x80 | 0x20,        // U+7FA0
        0x80 | 0x30         // U+7FB0
    };

    const std::string original = SimPhonebook::decodeUcs2Name(encoded_82);

    // Act
    const std::vector<uint8_t> reencoded =
        SimPhonebook::encodeUcs2Name(original, 32);
    const std::string decoded = SimPhonebook::decodeUcs2Name(reencoded);

    // Assert: round-trip preserved
    EXPECT_EQ(decoded, original);
}

// ---------------------------------------------------------------------------
// encodeUcs2Name - falls back to 0x80
// ---------------------------------------------------------------------------

TEST(Ucs2Encode, FallsBackTo0x80WhenCharsSpanMultipleWindows)
{
    // Arrange: mix of Latin Extended (U+010C Č) and Cyrillic (U+0411 Б)
    // Č is at U+010C, Б is at U+0411 → span = 0x305 = 773 > 128 → neither 0x81 nor 0x82 applies.
    // (Ω was previously used here but it is GSM-7 encodable, so 0x81 would correctly apply to
    //  just Č alone.  Б is not in the GSM-7 alphabet.)
    const std::string input = "\xc4\x8c\xd0\x91";  // "ČБ"
    const std::size_t max_bytes = 32;

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeUcs2Name(input, max_bytes);

    // Assert: raw 0x80 form
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[0], 0x80);

    // Round-trip
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);
    EXPECT_EQ(decoded, input);
}

TEST(Ucs2Encode, Compact0x81PreferredOver0x82WhenBothApply)
{
    // Arrange: "Čšž" - all codepoints in U+0100..U+017F.
    // base8 = 0x0100 >> 7 = 0x02 (fits in 8 bits) → 0x81 should win over 0x82.
    const std::string input = "\xc4\x8c\xc5\xa1\xc5\xbe";  // "Čšž"
    const std::size_t max_bytes = 32;

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeUcs2Name(input, max_bytes);

    // Assert: 0x81 chosen (1 byte shorter header than 0x82)
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[0], 0x81);
}

// ---------------------------------------------------------------------------
// Round-trip: Czech "Novák"
// ---------------------------------------------------------------------------

TEST(Ucs2RoundTrip, CzechNamePreservedThroughEncodeAndDecode)
{
    // Arrange: "Novák" in UTF-8 contains 'á' (U+00E1)
    const std::string original = "Nov\xc3\xa1k";  // "Novák" in UTF-8
    const std::size_t max_bytes = 32;

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeUcs2Name(original, max_bytes);
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(Ucs2RoundTrip, PureCzechNamePreservedThroughEncodeAndDecode)
{
    // Arrange: "Říha" with multi-byte Czech chars
    const std::string original = "\xc5\x98\xc3\xadha";  // "Říha"
    const std::size_t max_bytes = 32;

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeUcs2Name(original, max_bytes);
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
}
