/**
 * @file test_gsm7bit_encoding.cpp
 * @brief Unit tests for GSM 7-bit alphabet encoding and decoding.
 *
 * Tests SimPhonebook::encodeGsm7bit(), SimPhonebook::decodeGsm7bit(),
 * and SimPhonebook::isEncodableAsGsm7bit().
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "pcsc_types_stub.hpp"   // MUST be first - suppresses real <winscard.h>

#include <gtest/gtest.h>

#include "../src/sim_phonebook.hpp"

using namespace simcm;

// ---------------------------------------------------------------------------
// Round-trip tests
// ---------------------------------------------------------------------------

TEST(Gsm7bitRoundTrip, EncodeDecodeAsciiString)
{
    // Arrange
    const std::string original = "Hello";

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(original, 16);
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, original.size());

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(Gsm7bitRoundTrip, EncodeDecodeGsmSpecialChars)
{
    // Arrange: '@' is GSM7 code 0x00, '£' is 0x01, '$' is 0x02
    // These are multi-byte UTF-8 sequences (except '@')
    const std::string original = "@$";  // '@' and '$' are both in GSM7

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(original, 16);
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, original.size());

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(Gsm7bitRoundTrip, EncodeDecodeDigitsAndPunctuation)
{
    // Arrange: digits and punctuation are all in GSM7
    const std::string original = "0123456789";

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(original, 16);
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, original.size());

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(Gsm7bitRoundTrip, EncodeDecodeUppercaseAlphabet)
{
    // Arrange: uppercase A-Z are all in GSM7 (0x41-0x5A)
    const std::string original = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(original, 30);
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, original.size());

    // Assert
    EXPECT_EQ(decoded, original);
}

// ---------------------------------------------------------------------------
// Unknown character replacement
// ---------------------------------------------------------------------------

TEST(Gsm7bitEncode, UnknownCharacterReplacedWithQuestionMark)
{
    // Arrange: Chinese character is not in GSM7 table
    // Use string concatenation to prevent hex escape from consuming 'B'
    // (\xad followed by 'B' would be parsed as \xadB = 0xadb without the split)
    const std::string input_with_unknown = "A\xe4\xb8\xad" "B";  // A<中>B in UTF-8

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(input_with_unknown, 10);
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, 3);

    // Assert: middle char replaced with '?'
    EXPECT_EQ(decoded, "A?B");
}

// ---------------------------------------------------------------------------
// Packing verification
// ---------------------------------------------------------------------------

TEST(Gsm7bitEncode, SingleCharacterPackingIsCorrect)
{
    // Arrange: 'A' has GSM7 code 0x41 = 0b1000001
    // Packed into 8 bits: bit 0 = 1, bits 1-6 = 0b100000 = 32
    // The 7-bit value 0x41 = 65 packed is simply 0x41 (as single char, no shift)
    const std::string input = "A";

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(input, 10);

    // Assert: one character → 1 byte, value = 0x41
    ASSERT_EQ(encoded.size(), 1u);
    EXPECT_EQ(encoded[0], 0x41);
}

TEST(Gsm7bitEncode, TwoCharacterPackingIsCorrect)
{
    // Arrange: "AB" → A=0x41=0b1000001, B=0x42=0b1000010
    // Packing: 7 bits of A fill bits 0-6 of byte 0 = 0x41
    //          Bit 0 of B goes into bit 7 of byte 0 → byte0 = 0x41 | (0 << 7) = 0x41
    //          Remaining 6 bits of B: 0b100001 shifted right by 1 = 0x21
    const std::string input = "AB";

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(input, 10);

    // Assert: two characters → 2 bytes
    // byte0 = A packed with low bit of B: 0x41 | (0x42 & 0x01) << 7 = 0x41
    // byte1 = remaining 6 bits of B: 0x42 >> 1 = 0x21
    ASSERT_EQ(encoded.size(), 2u);
    EXPECT_EQ(encoded[0], 0x41);  // A occupies 7 bits; B's LSB = 0, so still 0x41
    EXPECT_EQ(encoded[1], 0x21);  // remaining 6 bits of B (0x42 >> 1)
}

TEST(Gsm7bitEncode, MaxCharsLimitIsRespected)
{
    // Arrange
    const std::string long_input = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    const std::size_t max_chars = 5;

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(long_input, max_chars);
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, max_chars);

    // Assert: only first 5 characters encoded
    EXPECT_EQ(decoded, "ABCDE");
}

// ---------------------------------------------------------------------------
// isEncodableAsGsm7bit tests
// ---------------------------------------------------------------------------

TEST(Gsm7bitEncodable, PureAsciiStringIsEncodable)
{
    // Arrange
    const std::string ascii_string = "Hello World 123";

    // Act
    const bool result = SimPhonebook::isEncodableAsGsm7bit(ascii_string);

    // Assert
    EXPECT_TRUE(result);
}

TEST(Gsm7bitEncodable, EmptyStringIsEncodable)
{
    // Arrange
    const std::string empty_string;

    // Act
    const bool result = SimPhonebook::isEncodableAsGsm7bit(empty_string);

    // Assert
    EXPECT_TRUE(result);
}

TEST(Gsm7bitEncodable, GsmSpecialCharEIsEncodable)
{
    // Arrange: 'é' (U+00E9) is GSM7 code 0x05
    const std::string string_with_e_acute = "H\xc3\xa9llo";  // "Héllo" in UTF-8

    // Act
    const bool result = SimPhonebook::isEncodableAsGsm7bit(string_with_e_acute);

    // Assert: é IS in the GSM7 table (code 0x05)
    EXPECT_TRUE(result);
}

TEST(Gsm7bitEncodable, CzechCharsNotInGsm7AreNotEncodable)
{
    // Arrange: 'č' (U+010D) is NOT in the GSM 7-bit default alphabet
    // Split literals to prevent hex escapes from consuming following hex digits.
    // "čeština" in UTF-8: c4 8d | e | c5 a1 | t i n a
    const std::string czech_string = "\xc4\x8d" "e\xc5\xa1" "tina";  // "čeština" in UTF-8

    // Act
    const bool result = SimPhonebook::isEncodableAsGsm7bit(czech_string);

    // Assert
    EXPECT_FALSE(result);
}

TEST(Gsm7bitEncodable, ChineseCharsAreNotEncodable)
{
    // Arrange: Chinese characters have no GSM7 representation
    const std::string chinese_string = "\xe4\xb8\xad\xe6\x96\x87";  // "中文" in UTF-8

    // Act
    const bool result = SimPhonebook::isEncodableAsGsm7bit(chinese_string);

    // Assert
    EXPECT_FALSE(result);
}

TEST(Gsm7bitEncodable, AtSignIsEncodable)
{
    // Arrange: '@' is GSM7 code 0x00 (not to be confused with null)
    const std::string at_string = "@";

    // Act
    const bool result = SimPhonebook::isEncodableAsGsm7bit(at_string);

    // Assert
    EXPECT_TRUE(result);
}

// ---------------------------------------------------------------------------
// Extension table: isEncodableAsGsm7bit accepts extension characters
// ---------------------------------------------------------------------------

TEST(Gsm7bitEncodable, CurlyBracesAreEncodableViaExtensionTable)
{
    // Arrange: '{' and '}' are in the GSM-7 extension table (ESC+0x28 / ESC+0x29)
    const std::string ext_chars = "{}";

    // Act
    const bool result = SimPhonebook::isEncodableAsGsm7bit(ext_chars);

    // Assert
    EXPECT_TRUE(result);
}

TEST(Gsm7bitEncodable, SquareBracketsAreEncodableViaExtensionTable)
{
    // Arrange: '[' (ESC+0x3C) and ']' (ESC+0x3E) are extension chars
    const std::string ext_chars = "[]";

    // Act
    const bool result = SimPhonebook::isEncodableAsGsm7bit(ext_chars);

    // Assert
    EXPECT_TRUE(result);
}

TEST(Gsm7bitEncodable, EuroSignIsEncodableViaExtensionTable)
{
    // Arrange: '€' (U+20AC, UTF-8: E2 82 AC) is GSM-7 extension code 0x65
    const std::string euro = "\xe2\x82\xac";

    // Act
    const bool result = SimPhonebook::isEncodableAsGsm7bit(euro);

    // Assert
    EXPECT_TRUE(result);
}

TEST(Gsm7bitEncodable, OtherExtensionCharsAreEncodable)
{
    // Arrange: backslash (ESC+0x2F), tilde (ESC+0x3D), pipe (ESC+0x40),
    //          caret (ESC+0x14)
    const std::string ext_chars = "\\~|^";

    // Act
    const bool result = SimPhonebook::isEncodableAsGsm7bit(ext_chars);

    // Assert
    EXPECT_TRUE(result);
}

// ---------------------------------------------------------------------------
// Extension table: decoding
// ---------------------------------------------------------------------------

TEST(Gsm7bitExtDecode, EscPlusCodeDecodesLeftCurlyBrace)
{
    // Arrange: packed data containing ESC (0x1B) followed by 0x28 → '{'
    // Two septets: 0x1B then 0x28.  Pack them:
    //   byte0 bits 0-6 = ESC bits 0-6 = 0x1B
    //   byte0 bit  7   = ext_code bit 0 = (0x28 & 1) = 0  → byte0 = 0x1B
    //   byte1 bits 0-6 = ext_code bits 1-7 = 0x28 >> 1 = 0x14
    const std::vector<uint8_t> encoded = {0x1B, 0x14};

    // Act
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, 2);

    // Assert
    EXPECT_EQ(decoded, "{");
}

TEST(Gsm7bitExtDecode, EscPlusCodeDecodesRightCurlyBrace)
{
    // Arrange: ESC (0x1B) + 0x29 → '}'
    // Pack: byte0 = 0x1B | ((0x29 & 1) << 7) = 0x1B | 0x80 = 0x9B
    //       byte1 = 0x29 >> 1 = 0x14
    const std::vector<uint8_t> encoded = {0x9B, 0x14};

    // Act
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, 2);

    // Assert
    EXPECT_EQ(decoded, "}");
}

TEST(Gsm7bitExtDecode, EscPlusCodeDecodesEuroSign)
{
    // Arrange: ESC (0x1B) + 0x65 → '€' (UTF-8: E2 82 AC)
    // Pack: byte0 = 0x1B | ((0x65 & 1) << 7) = 0x1B | 0x80 = 0x9B
    //       byte1 = 0x65 >> 1 = 0x32
    const std::vector<uint8_t> encoded = {0x9B, 0x32};

    // Act
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, 2);

    // Assert: UTF-8 encoding of U+20AC
    EXPECT_EQ(decoded, "\xe2\x82\xac");
}

TEST(Gsm7bitExtDecode, BareEscAtEndOfDataDecodesToSpace)
{
    // Arrange: a single ESC byte (0x1B) with no following extension code.
    // The decoder should produce a space as a safe fallback.
    const std::vector<uint8_t> encoded = {0x1B};

    // Act
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, 1);

    // Assert
    EXPECT_EQ(decoded, " ");
}

// ---------------------------------------------------------------------------
// Extension table: encoding
// ---------------------------------------------------------------------------

TEST(Gsm7bitEncode, LeftCurlyBraceEncodesToTwoSeptets)
{
    // Arrange
    const std::string input = "{";

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(input, 10);

    // Assert: '{' requires two septets (ESC=0x1B, ext=0x28)
    // Packed: byte0 = 0x1B | ((0x28 & 1) << 7) = 0x1B  (0x28's LSB is 0)
    //         byte1 = 0x28 >> 1 = 0x14
    ASSERT_EQ(encoded.size(), 2u);
    EXPECT_EQ(encoded[0], 0x1B);
    EXPECT_EQ(encoded[1], 0x14);
}

TEST(Gsm7bitEncode, EuroSignEncodesToTwoSeptets)
{
    // Arrange: '€' → ESC (0x1B) + 0x65
    const std::string input = "\xe2\x82\xac";

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(input, 10);

    // Assert: packed ESC + 0x65
    // byte0 = 0x1B | ((0x65 & 1) << 7) = 0x1B | 0x80 = 0x9B
    // byte1 = 0x65 >> 1 = 0x32
    ASSERT_EQ(encoded.size(), 2u);
    EXPECT_EQ(encoded[0], 0x9B);
    EXPECT_EQ(encoded[1], 0x32);
}

// ---------------------------------------------------------------------------
// Extension table: round-trips
// ---------------------------------------------------------------------------

TEST(Gsm7bitRoundTrip, EncodeDecodeCurlyBraces)
{
    // Arrange
    const std::string original = "{}";

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(original, 10);
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, 4);

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(Gsm7bitRoundTrip, EncodeDecodeEuroSign)
{
    // Arrange: '€' in UTF-8
    const std::string original = "\xe2\x82\xac";

    // Act
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(original, 10);
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, 2);

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(Gsm7bitRoundTrip, EncodeDecodeMixedBasicAndExtension)
{
    // Arrange: mix of basic GSM-7 chars ('A', 'B') and extension chars ('{', '}')
    // The string "A{B}" should round-trip correctly.
    const std::string original = "A{B}";

    // Act: 'A'=1 septet, '{'=2 septets, 'B'=1 septet, '}'=2 septets = 6 septets total
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(original, 10);
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, 6);

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(Gsm7bitRoundTrip, EncodeDecodeAllDefinedExtensionChars)
{
    // Arrange: all 10 GSM-7 extension characters in one string.
    // Order: form-feed, ^, {, }, \, [, ~, ], |, €
    const std::string original =
        "\f"              // form feed (ESC+0x0A)
        "^"               // caret      (ESC+0x14)
        "{"               // left brace (ESC+0x28)
        "}"               // right brace(ESC+0x29)
        "\\"              // backslash  (ESC+0x2F)
        "["               // left sq br (ESC+0x3C)
        "~"               // tilde      (ESC+0x3D)
        "]"               // right sq br(ESC+0x3E)
        "|"               // pipe       (ESC+0x40)
        "\xe2\x82\xac";   // €          (ESC+0x65)

    // Act: 10 extension chars × 2 septets each = 20 septets
    const std::vector<uint8_t> encoded = SimPhonebook::encodeGsm7bit(original, 30);
    const std::string decoded = SimPhonebook::decodeGsm7bit(encoded, 20);

    // Assert
    EXPECT_EQ(decoded, original);
}
