/**
 * @file test_national_chars.cpp
 * @brief Unit tests for national (non-ASCII) character encoding and decoding.
 *
 * Tests cover:
 *  - GSM-7 round-trip for all non-ASCII characters in the GSM-7 default alphabet:
 *    Western European (è, é, ù, ì, ò, Ç, Ø, ø, Å, å, Æ, æ, ß, É, à, £, ¥, ¤, ¡, ¿, §),
 *    European national characters (Ä, Ö, Ü, ä, ö, ü, Ñ, ñ), Greek capitals (Δ, Φ, Γ, Λ, Ω, Π, Ψ, Σ, Θ, Ξ)
 *  - isEncodableAsGsm7bit: true for every non-ASCII GSM-7 char; false for
 *    Czech, Cyrillic, CJK, and Arabic scripts
 *  - UCS-2 0x81 compact form: Czech/Slovak names wholly within one 128-window,
 *    exact window-edge fit, and window-straddle forcing 0x80 fallback
 *  - UCS-2 0x80 raw form: pure Cyrillic, pure Arabic span, pure CJK,
 *    and cross-script mix (Czech + Cyrillic)
 *  - Round-trip for real-world national names: Czech (Dvořák, Říha, Žižka,
 *    Čeněk), German (Müller, Schröder, Strauß), French (Lefèvre, Noël),
 *    Russian (Иванов, Петров), Japanese (山田), Arabic (عمر)
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "pcsc_types_stub.hpp"   // MUST be first - suppresses real <winscard.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "../src/sim_phonebook.hpp"

using namespace simcm;

// ---------------------------------------------------------------------------
// GSM-7 non-ASCII characters - Western European subset
// ---------------------------------------------------------------------------

TEST(Gsm7NationalChars, WesternEuropeanRoundTrip)
{
    // Arrange: all Western European non-ASCII chars that ARE in the GSM-7 table.
    // Each is a single Unicode code point encoded as UTF-8; concatenated here.
    //
    //   £  U+00A3  GSM7 0x01   UTF-8: \xc2\xa3
    //   ¥  U+00A5  GSM7 0x03   UTF-8: \xc2\xa5
    //   è  U+00E8  GSM7 0x04   UTF-8: \xc3\xa8
    //   é  U+00E9  GSM7 0x05   UTF-8: \xc3\xa9
    //   ù  U+00F9  GSM7 0x06   UTF-8: \xc3\xb9
    //   ì  U+00EC  GSM7 0x07   UTF-8: \xc3\xac
    //   ò  U+00F2  GSM7 0x08   UTF-8: \xc3\xb2
    //   Ç  U+00C7  GSM7 0x09   UTF-8: \xc3\x87
    //   Ø  U+00D8  GSM7 0x0B   UTF-8: \xc3\x98
    //   ø  U+00F8  GSM7 0x0C   UTF-8: \xc3\xb8
    //   Å  U+00C5  GSM7 0x0E   UTF-8: \xc3\x85
    //   å  U+00E5  GSM7 0x0F   UTF-8: \xc3\xa5
    //   Æ  U+00C6  GSM7 0x1C   UTF-8: \xc3\x86
    //   æ  U+00E6  GSM7 0x1D   UTF-8: \xc3\xa6
    //   ß  U+00DF  GSM7 0x1E   UTF-8: \xc3\x9f
    //   É  U+00C9  GSM7 0x1F   UTF-8: \xc3\x89
    //   ¡  U+00A1  GSM7 0x40   UTF-8: \xc2\xa1
    //   ¤  U+00A4  GSM7 0x24   UTF-8: \xc2\xa4
    //   ¿  U+00BF  GSM7 0x60   UTF-8: \xc2\xbf
    //   §  U+00A7  GSM7 0x5F   UTF-8: \xc2\xa7
    //   à  U+00E0  GSM7 0x7F   UTF-8: \xc3\xa0
    const std::string original =
        "\xc2\xa3"   // £
        "\xc2\xa5"   // ¥
        "\xc3\xa8"   // è
        "\xc3\xa9"   // é
        "\xc3\xb9"   // ù
        "\xc3\xac"   // ì
        "\xc3\xb2"   // ò
        "\xc3\x87"   // Ç
        "\xc3\x98"   // Ø
        "\xc3\xb8"   // ø
        "\xc3\x85"   // Å
        "\xc3\xa5"   // å
        "\xc3\x86"   // Æ
        "\xc3\xa6"   // æ
        "\xc3\x9f"   // ß
        "\xc3\x89"   // É
        "\xc2\xa1"   // ¡
        "\xc2\xa4"   // ¤
        "\xc2\xbf"   // ¿
        "\xc2\xa7"   // §
        "\xc3\xa0";  // à

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeGsm7bit(original, 32u);
    const std::string decoded =
        SimPhonebook::decodeGsm7bit(encoded, 21u);

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(Gsm7NationalChars, EuropeanNationalCharsRoundTrip)
{
    // Arrange: European national characters — all in the GSM-7 table.
    // Includes German umlauts (Ä, Ö, Ü, ä, ö, ü), Spanish (Ñ, ñ), and
    // other characters shared across multiple European languages.
    //   Ä  U+00C4  GSM7 0x5B   UTF-8: \xc3\x84
    //   Ö  U+00D6  GSM7 0x5C   UTF-8: \xc3\x96
    //   Ñ  U+00D1  GSM7 0x5D   UTF-8: \xc3\x91
    //   Ü  U+00DC  GSM7 0x5E   UTF-8: \xc3\x9c
    //   ä  U+00E4  GSM7 0x7B   UTF-8: \xc3\xa4
    //   ö  U+00F6  GSM7 0x7C   UTF-8: \xc3\xb6
    //   ñ  U+00F1  GSM7 0x7D   UTF-8: \xc3\xb1
    //   ü  U+00FC  GSM7 0x7E   UTF-8: \xc3\xbc
    const std::string original =
        "\xc3\x84"   // Ä
        "\xc3\x96"   // Ö
        "\xc3\x91"   // Ñ
        "\xc3\x9c"   // Ü
        "\xc3\xa4"   // ä
        "\xc3\xb6"   // ö
        "\xc3\xb1"   // ñ
        "\xc3\xbc";  // ü

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeGsm7bit(original, 16u);
    const std::string decoded =
        SimPhonebook::decodeGsm7bit(encoded, 8u);

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(Gsm7NationalChars, GreekCapitalsRoundTrip)
{
    // Arrange: Greek capital letters in the GSM-7 table.
    //   Δ  U+0394  GSM7 0x10   UTF-8: \xce\x94
    //   Φ  U+03A6  GSM7 0x12   UTF-8: \xce\xa6
    //   Γ  U+0393  GSM7 0x13   UTF-8: \xce\x93
    //   Λ  U+039B  GSM7 0x14   UTF-8: \xce\x9b
    //   Ω  U+03A9  GSM7 0x15   UTF-8: \xce\xa9
    //   Π  U+03A0  GSM7 0x16   UTF-8: \xce\xa0
    //   Ψ  U+03A8  GSM7 0x17   UTF-8: \xce\xa8
    //   Σ  U+03A3  GSM7 0x18   UTF-8: \xce\xa3
    //   Θ  U+0398  GSM7 0x19   UTF-8: \xce\x98
    //   Ξ  U+039E  GSM7 0x1A   UTF-8: \xce\x9e
    const std::string original =
        "\xce\x94"   // Δ
        "\xce\xa6"   // Φ
        "\xce\x93"   // Γ
        "\xce\x9b"   // Λ
        "\xce\xa9"   // Ω
        "\xce\xa0"   // Π
        "\xce\xa8"   // Ψ
        "\xce\xa3"   // Σ
        "\xce\x98"   // Θ
        "\xce\x9e";  // Ξ

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeGsm7bit(original, 16u);
    const std::string decoded =
        SimPhonebook::decodeGsm7bit(encoded, 10u);

    // Assert
    EXPECT_EQ(decoded, original);
}

// ---------------------------------------------------------------------------
// isEncodableAsGsm7bit - non-ASCII characters in the GSM-7 table
// ---------------------------------------------------------------------------

TEST(Gsm7NationalChars, IsEncodableEAccute)
{
    // é (U+00E9) is GSM7 code 0x05
    EXPECT_TRUE(SimPhonebook::isEncodableAsGsm7bit("\xc3\xa9"));
}

TEST(Gsm7NationalChars, IsEncodableEuropeanNationalCharsAreEncodable)
{
    // Ä, Ö, Ü, ä, ö, ü, ß (German/shared), Ñ, ñ (Spanish) — all in GSM-7
    EXPECT_TRUE(SimPhonebook::isEncodableAsGsm7bit("\xc3\x84"));  // Ä
    EXPECT_TRUE(SimPhonebook::isEncodableAsGsm7bit("\xc3\x96"));  // Ö
    EXPECT_TRUE(SimPhonebook::isEncodableAsGsm7bit("\xc3\x9c"));  // Ü
    EXPECT_TRUE(SimPhonebook::isEncodableAsGsm7bit("\xc3\xa4"));  // ä
    EXPECT_TRUE(SimPhonebook::isEncodableAsGsm7bit("\xc3\xb6"));  // ö
    EXPECT_TRUE(SimPhonebook::isEncodableAsGsm7bit("\xc3\xbc"));  // ü
    EXPECT_TRUE(SimPhonebook::isEncodableAsGsm7bit("\xc3\x9f"));  // ß
}

TEST(Gsm7NationalChars, IsEncodableGreekCapitalsAreEncodable)
{
    // Δ, Ω, Σ - representative Greek capitals in GSM-7
    EXPECT_TRUE(SimPhonebook::isEncodableAsGsm7bit("\xce\x94"));  // Δ
    EXPECT_TRUE(SimPhonebook::isEncodableAsGsm7bit("\xce\xa9"));  // Ω
    EXPECT_TRUE(SimPhonebook::isEncodableAsGsm7bit("\xce\xa3"));  // Σ
}

TEST(Gsm7NationalChars, IsEncodableCzechCharsNotEncodable)
{
    // Czech chars that are NOT in GSM-7 → false
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit("\xc4\x8d"));  // č (U+010D)
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit("\xc5\x99"));  // ř (U+0159)
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit("\xc5\xa1"));  // š (U+0161)
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit("\xc5\xbe"));  // ž (U+017E)
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit("\xc4\x9b"));  // ě (U+011B)
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit("\xc3\xa1"));  // á (U+00E1)
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit("\xc3\xad"));  // í (U+00ED)
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit("\xc5\xaf"));  // ů (U+016F)
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit("\xc3\xbd"));  // ý (U+00FD)
}

TEST(Gsm7NationalChars, IsEncodableCyrillicNotEncodable)
{
    // Cyrillic - none are in GSM-7
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit(
        "\xd0\x91"));  // Б (U+0411)
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit(
        "\xd0\x98\xd0\xb2\xd0\xb0\xd0\xbd\xd0\xbe\xd0\xb2"));  // Иванов
}

TEST(Gsm7NationalChars, IsEncodableCjkNotEncodable)
{
    // CJK - none are in GSM-7
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit(
        "\xe4\xb8\xad"));  // 中 (U+4E2D)
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit(
        "\xe5\xb1\xb1\xe7\x94\xb0"));  // 山田
}

TEST(Gsm7NationalChars, IsEncodableArabicNotEncodable)
{
    // Arabic - none are in GSM-7
    EXPECT_FALSE(SimPhonebook::isEncodableAsGsm7bit(
        "\xd8\xb9\xd9\x85\xd8\xb1"));  // عمر
}

// ---------------------------------------------------------------------------
// UCS-2 0x81 compact form - single-window Czech/Slovak names
// ---------------------------------------------------------------------------

TEST(Ucs2NationalChars, Czech0x81SingleWindow)
{
    // Arrange: "Čeněk" - non-GSM-7 code points are
    //   Č U+010C, ň U+0148, ě U+0115 - all in U+0100..U+017F (window base 0x0100).
    //   e (U+0065) and k (U+006B) are GSM-7 and encoded as-is.
    // Expected: 0x81 compact form, 3-byte header + 5 char bytes = 8 bytes total.
    const std::string input =
        "\xc4\x8c"   // Č (U+010C)
        "e"
        "\xc5\x88"   // ň (U+0148)
        "\xc4\x95"   // ě (U+0115)
        "k";         // "Čeněk"

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(input, 32u);
    const std::string decoded =
        SimPhonebook::decodeUcs2Name(encoded);

    // Assert: compact 0x81 form chosen
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[0], 0x81u);
    EXPECT_EQ(encoded[1], 5u);   // N = 5 characters
    EXPECT_EQ(encoded.size(), 8u);
    EXPECT_EQ(decoded, input);
}

TEST(Ucs2NationalChars, Slovak0x81SingleWindow)
{
    // Arrange: "Ľubomír" - non-GSM-7 code points are
    //   Ľ U+013D, í U+00ED.
    //   í is in U+0080..U+00FF, Ľ is in U+0100..U+017F.
    //   Together they span U+00ED..U+013D, range = 0x50 = 80 < 128.
    //   Window base: 0x00ED & 0xFF80 = 0x0080; window = 0x0080..0x00FF
    //   But Ľ (U+013D) > 0x00FF → doesn't fit in 0x0080 window.
    //   Next window: 0x013D & 0xFF80 = 0x0100; window = 0x0100..0x017F
    //   í (U+00ED) < 0x0100 → doesn't fit either.
    //   → Falls back to 0x80 raw form (window straddle).
    // This test verifies the straddle case produces 0x80.
    const std::string input =
        "\xc4\xbd"   // Ľ (U+013D)
        "ubo"
        "m"
        "\xc3\xad"   // í (U+00ED)
        "r";         // "Ľubomír"

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(input, 32u);
    const std::string decoded =
        SimPhonebook::decodeUcs2Name(encoded);

    // Assert: 0x80 fallback (Ľ and í straddle the 0x0080/0x0100 boundary)
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[0], 0x80u);
    EXPECT_EQ(decoded, input);
}

TEST(Ucs2NationalChars, WindowEdgeExact_FitsIn0x81)
{
    // Arrange: two non-GSM-7 code points at exactly offset 0 and offset 127
    // within the same 128-aligned window.
    //   U+0100 (offset 0 in window 0x0100..0x017F) → Ā  UTF-8: \xc4\x80
    //   U+017F (offset 127 in same window)          → ſ  UTF-8: \xc5\xbf
    // Both in window 0x0100..0x017F; span = 0x7F = 127 - fits exactly.
    const std::string input =
        "\xc4\x80"   // Ā (U+0100)
        "\xc5\xbf";  // ſ (U+017F)

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(input, 32u);
    const std::string decoded =
        SimPhonebook::decodeUcs2Name(encoded);

    // Assert: 0x81 or 0x82 compact form (both fit in one window)
    ASSERT_FALSE(encoded.empty());
    EXPECT_TRUE(encoded[0] == 0x81u || encoded[0] == 0x82u)
        << "Expected compact UCS-2 form for same-window code points";
    EXPECT_EQ(decoded, input);
}

TEST(Ucs2NationalChars, WindowStraddleForcesRaw0x80)
{
    // Arrange: two non-GSM-7 code points that straddle the 0x0080/0x0100 boundary.
    //   U+00FF (ÿ) - in window 0x0080..0x00FF   UTF-8: \xc3\xbf
    //   U+0100 (Ā) - in window 0x0100..0x017F   UTF-8: \xc4\x80
    // Span = 1 code point, but no single 128-aligned window covers both.
    // This is the key correctness probe from the bug fix.
    const std::string input =
        "\xc3\xbf"   // ÿ (U+00FF)
        "\xc4\x80";  // Ā (U+0100)

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(input, 32u);
    const std::string decoded =
        SimPhonebook::decodeUcs2Name(encoded);

    // Assert: must fall back to raw 0x80 despite tiny span
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[0], 0x80u)
        << "Code points straddling a 128-aligned window boundary must use 0x80";
    EXPECT_EQ(decoded, input);
}

// ---------------------------------------------------------------------------
// UCS-2 0x80 raw form - cross-script and large-codepoint names
// ---------------------------------------------------------------------------

TEST(Ucs2NationalChars, PureCyrillicRoundTrip)
{
    // Arrange: "Борис" - Б U+0411, о U+043E, р U+0440, и U+0438, с U+0441
    // All in U+0400..U+047F; window base = 0x0400>>7 = 0x08 (fits in 0x81).
    // Encoder should choose 0x81 (5 bytes window, 3+5=8) over 0x80 (1+10=11).
    const std::string input =
        "\xd0\x91"   // Б (U+0411)
        "\xd0\xbe"   // о (U+043E)
        "\xd1\x80"   // р (U+0440)
        "\xd0\xb8"   // и (U+0438)
        "\xd1\x81";  // с (U+0441)  - "Борис"

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(input, 32u);
    const std::string decoded =
        SimPhonebook::decodeUcs2Name(encoded);

    // Assert: round-trip preserved; form may be 0x81 (all in one Cyrillic window)
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(decoded, input);
}

TEST(Ucs2NationalChars, PureCyrillicLongNameRoundTrip)
{
    // Arrange: "Иванов" - 6 Cyrillic chars spanning U+0418..U+0432
    // All in window 0x0400..0x047F → 0x81 should apply.
    const std::string input =
        "\xd0\x98"   // И (U+0418)
        "\xd0\xb2"   // в (U+0432)
        "\xd0\xb0"   // а (U+0430)
        "\xd0\xbd"   // н (U+043D)
        "\xd0\xbe"   // о (U+043E)
        "\xd0\xb2";  // в (U+0432)  - "Иванов"

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(input, 32u);
    const std::string decoded =
        SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(decoded, input);
}

TEST(Ucs2NationalChars, PureCJKRoundTrip)
{
    // Arrange: "山田" - 山 U+5C71, 田 U+7530
    // Span = 0x7530 - 0x5C71 = 0x18BF = 6335 > 128 → must use 0x80.
    // UTF-8: \xe5\xb1\xb1 \xe7\x94\xb0
    const std::string input =
        "\xe5\xb1\xb1"   // 山 (U+5C71)
        "\xe7\x94\xb0";  // 田 (U+7530)

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(input, 32u);
    const std::string decoded =
        SimPhonebook::decodeUcs2Name(encoded);

    // Assert: 0x80 raw form (large span)
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[0], 0x80u);
    EXPECT_EQ(decoded, input);
}

TEST(Ucs2NationalChars, PureArabicRoundTrip)
{
    // Arrange: "عمر" - ع U+0639, م U+0645, ر U+0631
    // All in U+0600..U+06FF; span = 0x0645 - 0x0631 = 0x14 = 20 < 128.
    // Window base = 0x0631 & 0xFF80 = 0x0600; max = 0x067F.
    // U+0645 <= 0x067F → 0x81 applies (base8 = 0x0600>>7 = 0x0C, fits).
    // This test just verifies round-trip regardless of form chosen.
    const std::string input =
        "\xd8\xb9"   // ع (U+0639)
        "\xd9\x85"   // م (U+0645)
        "\xd8\xb1";  // ر (U+0631)  - "عمر"

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(input, 32u);
    const std::string decoded =
        SimPhonebook::decodeUcs2Name(encoded);

    // Assert: round-trip preserved
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(decoded, input);
}

TEST(Ucs2NationalChars, CrossScriptCzechCyrillicForcesRaw0x80)
{
    // Arrange: Č (U+010C) + Б (U+0411) - Latin Extended + Cyrillic.
    // Span = 0x0411 - 0x010C = 0x305 = 773 >> 128 → no compact form possible.
    // UTF-8: \xc4\x8c \xd0\x91
    const std::string input =
        "\xc4\x8c"   // Č (U+010C)
        "\xd0\x91";  // Б (U+0411)

    // Act
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(input, 32u);
    const std::string decoded =
        SimPhonebook::decodeUcs2Name(encoded);

    // Assert: raw 0x80 (large cross-script span)
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[0], 0x80u);
    EXPECT_EQ(decoded, input);
}

// ---------------------------------------------------------------------------
// Real-world national names - round-trip
// ---------------------------------------------------------------------------

TEST(NationalNamesRoundTrip, Dvorak)
{
    // "Dvořák" - ř U+0159 and á U+00E1 straddle two windows → 0x80
    // UTF-8: D v o \xc5\x99 \xc3\xa1 k
    const std::string original = "Dvo\xc5\x99\xc3\xa1k";

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
    EXPECT_EQ(encoded[0], 0x80u)  // straddle → raw form
        << "Dvořák: ř and á span two windows, expect 0x80";
}

TEST(NationalNamesRoundTrip, Riha)
{
    // "Říha" - Ř U+0158, í U+00ED; straddle 0x0080/0x0100 boundary → 0x80
    // UTF-8: \xc5\x98 \xc3\xad h a
    const std::string original = "\xc5\x98\xc3\xadha";

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
    EXPECT_EQ(encoded[0], 0x80u)
        << "Říha: Ř and í straddle window boundary, expect 0x80";
}

TEST(NationalNamesRoundTrip, Zizka)
{
    // "Žižka" - Ž U+017D, ž U+017E; both in U+0100..U+017F → 0x81
    // UTF-8: \xc5\xbd i \xc5\xbe k a
    const std::string original = "\xc5\xbd" "i\xc5\xbeka";

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
    EXPECT_EQ(encoded[0], 0x81u)
        << "Žižka: Ž and ž both in U+0100..U+017F, expect 0x81";
}

TEST(NationalNamesRoundTrip, Cenek)
{
    // "Čeněk" - Č U+010C, ň U+0148, ě U+0115; all in U+0100..U+017F → 0x81
    const std::string original = "\xc4\x8c" "e\xc5\x88\xc4\x95k";

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
    EXPECT_EQ(encoded[0], 0x81u);
}

TEST(NationalNamesRoundTrip, Muller)
{
    // "Müller" - ü U+00FC; only non-GSM-7 char.
    // Wait - ü IS in the GSM-7 table (code 0x7E).
    // So "Müller" is fully GSM-7 encodable; encodeUcs2Name should still
    // round-trip correctly (it uses UCS-2 unconditionally as called here).
    // UTF-8: M \xc3\xbc l l e r
    const std::string original = "M\xc3\xbcller";

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert: round-trip preserved
    EXPECT_EQ(decoded, original);
}

TEST(NationalNamesRoundTrip, Schroeder)
{
    // "Schröder" - ö U+00F6 is in GSM-7 (0x7C); all chars GSM-7 encodable.
    // encodeUcs2Name round-trip must still work.
    // UTF-8: S c h r \xc3\xb6 d e r
    const std::string original = "Schr\xc3\xb6" "der";

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(NationalNamesRoundTrip, Strauss)
{
    // "Strauß" - ß U+00DF is in GSM-7 (0x1E); fully GSM-7 encodable.
    // UTF-8: S t r a u \xc3\x9f
    const std::string original = "Strau\xc3\x9f";

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(NationalNamesRoundTrip, Lefevre)
{
    // "Lefèvre" - è U+00E8 is in GSM-7 (0x04); fully GSM-7 encodable.
    // UTF-8: L e f \xc3\xa8 v r e
    const std::string original = "Lef\xc3\xa8" "vre";

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(NationalNamesRoundTrip, Noel)
{
    // "Noël" - ë U+00EB is NOT in GSM-7 → needs UCS-2.
    // ë is the only non-GSM-7 char; window base = 0x00EB & 0xFF80 = 0x0080;
    // window 0x0080..0x00FF covers U+00EB → 0x81 compact form.
    // UTF-8: N o \xc3\xab l
    const std::string original = "No\xc3\xabL";

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
    EXPECT_EQ(encoded[0], 0x81u)
        << "Noël: ë (U+00EB) fits in window 0x0080..0x00FF, expect 0x81";
}

TEST(NationalNamesRoundTrip, RussianIvanov)
{
    // "Иванов" - all Cyrillic, all in U+0400..U+047F window
    // UTF-8: \xd0\x98 \xd0\xb2 \xd0\xb0 \xd0\xbd \xd0\xbe \xd0\xb2
    const std::string original =
        "\xd0\x98"   // И (U+0418)
        "\xd0\xb2"   // в (U+0432)
        "\xd0\xb0"   // а (U+0430)
        "\xd0\xbd"   // н (U+043D)
        "\xd0\xbe"   // о (U+043E)
        "\xd0\xb2";  // в (U+0432)

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(NationalNamesRoundTrip, RussianPetrov)
{
    // "Петров" - all Cyrillic
    // П U+041F, е U+0435, т U+0442, р U+0440, о U+043E, в U+0432
    // UTF-8: \xd0\x9f \xd0\xb5 \xd1\x82 \xd1\x80 \xd0\xbe \xd0\xb2
    const std::string original =
        "\xd0\x9f"   // П (U+041F)
        "\xd0\xb5"   // е (U+0435)
        "\xd1\x82"   // т (U+0442)
        "\xd1\x80"   // р (U+0440)
        "\xd0\xbe"   // о (U+043E)
        "\xd0\xb2";  // в (U+0432)

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
}

TEST(NationalNamesRoundTrip, JapaneseName)
{
    // "山田" - 山 U+5C71, 田 U+7530; large span → 0x80
    // UTF-8: \xe5\xb1\xb1 \xe7\x94\xb0
    const std::string original =
        "\xe5\xb1\xb1"   // 山 (U+5C71)
        "\xe7\x94\xb0";  // 田 (U+7530)

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    ASSERT_FALSE(encoded.empty());
    EXPECT_EQ(encoded[0], 0x80u);
    EXPECT_EQ(decoded, original);
}

TEST(NationalNamesRoundTrip, ArabicName)
{
    // "عمر" - ع U+0639, م U+0645, ر U+0631
    // All in U+0600..U+067F; span fits in one window.
    // UTF-8: \xd8\xb9 \xd9\x85 \xd8\xb1
    const std::string original =
        "\xd8\xb9"   // ع (U+0639)
        "\xd9\x85"   // م (U+0645)
        "\xd8\xb1";  // ر (U+0631)

    // Arrange
    const std::vector<uint8_t> encoded =
        SimPhonebook::encodeUcs2Name(original, 32u);

    // Act
    const std::string decoded = SimPhonebook::decodeUcs2Name(encoded);

    // Assert
    EXPECT_EQ(decoded, original);
}
