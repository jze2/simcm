/**
 * @file gsm7_table.hpp
 * @brief Shared GSM-7 default alphabet table and helpers.
 *
 * Provides the GSM 7-bit default alphabet lookup table (ETSI TS 123 038
 * clause 6.2.1), the GSM-7 extension table (ETSI TS 123 038 §6.2.1.1,
 * Table 6.2.1.1), and helper functions used by the GSM-7 codec and the
 * ADN record codec.
 *
 * This header is included by exactly three translation units:
 *   - sim_encoding_gsm7.cpp  (packed/unpacked GSM-7 encode+decode)
 *   - sim_encoding_ucs2.cpp  (compact UCS-2 forms 0x81/0x82 decode)
 *   - sim_adn_record.cpp     (EF_ADN alpha identifier encode+decode)
 *
 * All symbols are defined `inline` (or `static inline`) so that each
 * including translation unit gets its own copy without ODR violations.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <unordered_map>

namespace simcm {

// ---------------------------------------------------------------------------
// GSM 7-bit default alphabet table  (ETSI TS 123 038 clause 6.2.1)
// Index = GSM character code, value = UTF-8 representation (single char or
// multi-byte sequence stored as string).
// ---------------------------------------------------------------------------

/// Maps GSM 7-bit code point (0x00-0x7F) to UTF-8 string.
inline const char* const GSM7_TO_UTF8[128] =
{
    /* 0x00 */ "@",    /* 0x01 */ "£",    /* 0x02 */ "$",    /* 0x03 */ "¥",
    /* 0x04 */ "è",    /* 0x05 */ "é",    /* 0x06 */ "ù",    /* 0x07 */ "ì",
    /* 0x08 */ "ò",    /* 0x09 */ "Ç",    /* 0x0A */ "\n",   /* 0x0B */ "Ø",
    /* 0x0C */ "ø",    /* 0x0D */ "\r",   /* 0x0E */ "Å",    /* 0x0F */ "å",
    /* 0x10 */ "Δ",    /* 0x11 */ "_",    /* 0x12 */ "Φ",    /* 0x13 */ "Γ",
    /* 0x14 */ "Λ",    /* 0x15 */ "Ω",    /* 0x16 */ "Π",    /* 0x17 */ "Ψ",
    /* 0x18 */ "Σ",    /* 0x19 */ "Θ",    /* 0x1A */ "Ξ",    /* 0x1B */ " ",    /* ESC - replaced with space as safety fallback */
    /* 0x1C */ "Æ",    /* 0x1D */ "æ",    /* 0x1E */ "ß",    /* 0x1F */ "É",
    /* 0x20 */ " ",    /* 0x21 */ "!",    /* 0x22 */ "\"",   /* 0x23 */ "#",
    /* 0x24 */ "¤",    /* 0x25 */ "%",    /* 0x26 */ "&",    /* 0x27 */ "'",
    /* 0x28 */ "(",    /* 0x29 */ ")",    /* 0x2A */ "*",    /* 0x2B */ "+",
    /* 0x2C */ ",",    /* 0x2D */ "-",    /* 0x2E */ ".",    /* 0x2F */ "/",
    /* 0x30 */ "0",    /* 0x31 */ "1",    /* 0x32 */ "2",    /* 0x33 */ "3",
    /* 0x34 */ "4",    /* 0x35 */ "5",    /* 0x36 */ "6",    /* 0x37 */ "7",
    /* 0x38 */ "8",    /* 0x39 */ "9",    /* 0x3A */ ":",    /* 0x3B */ ";",
    /* 0x3C */ "<",    /* 0x3D */ "=",    /* 0x3E */ ">",    /* 0x3F */ "?",
    /* 0x40 */ "¡",    /* 0x41 */ "A",    /* 0x42 */ "B",    /* 0x43 */ "C",
    /* 0x44 */ "D",    /* 0x45 */ "E",    /* 0x46 */ "F",    /* 0x47 */ "G",
    /* 0x48 */ "H",    /* 0x49 */ "I",    /* 0x4A */ "J",    /* 0x4B */ "K",
    /* 0x4C */ "L",    /* 0x4D */ "M",    /* 0x4E */ "N",    /* 0x4F */ "O",
    /* 0x50 */ "P",    /* 0x51 */ "Q",    /* 0x52 */ "R",    /* 0x53 */ "S",
    /* 0x54 */ "T",    /* 0x55 */ "U",    /* 0x56 */ "V",    /* 0x57 */ "W",
    /* 0x58 */ "X",    /* 0x59 */ "Y",    /* 0x5A */ "Z",    /* 0x5B */ "Ä",
    /* 0x5C */ "Ö",    /* 0x5D */ "Ñ",    /* 0x5E */ "Ü",    /* 0x5F */ "§",
    /* 0x60 */ "¿",    /* 0x61 */ "a",    /* 0x62 */ "b",    /* 0x63 */ "c",
    /* 0x64 */ "d",    /* 0x65 */ "e",    /* 0x66 */ "f",    /* 0x67 */ "g",
    /* 0x68 */ "h",    /* 0x69 */ "i",    /* 0x6A */ "j",    /* 0x6B */ "k",
    /* 0x6C */ "l",    /* 0x6D */ "m",    /* 0x6E */ "n",    /* 0x6F */ "o",
    /* 0x70 */ "p",    /* 0x71 */ "q",    /* 0x72 */ "r",    /* 0x73 */ "s",
    /* 0x74 */ "t",    /* 0x75 */ "u",    /* 0x76 */ "v",    /* 0x77 */ "w",
    /* 0x78 */ "x",    /* 0x79 */ "y",    /* 0x7A */ "z",    /* 0x7B */ "ä",
    /* 0x7C */ "ö",    /* 0x7D */ "ñ",    /* 0x7E */ "ü",    /* 0x7F */ "à",
};

// ---------------------------------------------------------------------------
// Reverse lookup: UTF-8 string → GSM 7-bit code point
//
// Built once at program startup from GSM7_TO_UTF8.  Replaces the O(n)
// linear scan in the encoding path with an O(1) hash-map lookup.
// ---------------------------------------------------------------------------

/// Maps UTF-8 representation → GSM 7-bit code point (0x00-0x7F).
inline const std::unordered_map<std::string, uint8_t>& utf8ToGsm7Map()
{
    // C++17 guarantees that function-local statics are initialised exactly once
    // and destroyed in reverse order of construction, making this pattern safe
    // without resorting to a heap-allocated never-deleted pointer.
    static const std::unordered_map<std::string, uint8_t> map = []() {
        std::unordered_map<std::string, uint8_t> m;
        m.reserve(128);
        for (int i = 0; i < 128; ++i)
        {
            m[GSM7_TO_UTF8[i]] = static_cast<uint8_t>(i);
        }
        return m;
    }();
    return map;
}

// ---------------------------------------------------------------------------
// GSM-7 extension table  (ETSI TS 123 038 §6.2.1.1, Table 6.2.1.1)
//
// When the decoder encounters ESC (0x1B) it must look up the NEXT code point
// in this table.  For the encoder, characters in this table require two
// septets: ESC (0x1B) followed by the extension code point.
// ---------------------------------------------------------------------------

/// Maps extension code point (0x00-0x7F) to UTF-8 string.
/// Only the 10 defined entries are populated; all others map to a space
/// (unknown extension character fallback).
inline const char* const GSM7_EXT_TO_UTF8[128] =
{
    /* 0x00 */ " ",   /* 0x01 */ " ",   /* 0x02 */ " ",   /* 0x03 */ " ",
    /* 0x04 */ " ",   /* 0x05 */ " ",   /* 0x06 */ " ",   /* 0x07 */ " ",
    /* 0x08 */ " ",   /* 0x09 */ " ",
    /* 0x0A */ "\f",  /* form feed / page break */
                      /* 0x0B */ " ",   /* 0x0C */ " ",   /* 0x0D */ " ",
    /* 0x0E */ " ",   /* 0x0F */ " ",
    /* 0x10 */ " ",   /* 0x11 */ " ",   /* 0x12 */ " ",   /* 0x13 */ " ",
    /* 0x14 */ "^",
                      /* 0x15 */ " ",   /* 0x16 */ " ",   /* 0x17 */ " ",
    /* 0x18 */ " ",   /* 0x19 */ " ",   /* 0x1A */ " ",   /* 0x1B */ " ",
    /* 0x1C */ " ",   /* 0x1D */ " ",   /* 0x1E */ " ",   /* 0x1F */ " ",
    /* 0x20 */ " ",   /* 0x21 */ " ",   /* 0x22 */ " ",   /* 0x23 */ " ",
    /* 0x24 */ " ",   /* 0x25 */ " ",   /* 0x26 */ " ",   /* 0x27 */ " ",
    /* 0x28 */ "{",
                      /* 0x29 */ "}",
                                        /* 0x2A */ " ",   /* 0x2B */ " ",
    /* 0x2C */ " ",   /* 0x2D */ " ",   /* 0x2E */ " ",
    /* 0x2F */ "\\",
    /* 0x30 */ " ",   /* 0x31 */ " ",   /* 0x32 */ " ",   /* 0x33 */ " ",
    /* 0x34 */ " ",   /* 0x35 */ " ",   /* 0x36 */ " ",   /* 0x37 */ " ",
    /* 0x38 */ " ",   /* 0x39 */ " ",   /* 0x3A */ " ",   /* 0x3B */ " ",
    /* 0x3C */ "[",
                      /* 0x3D */ "~",
                                        /* 0x3E */ "]",
                                                          /* 0x3F */ " ",
    /* 0x40 */ "|",
                      /* 0x41 */ " ",   /* 0x42 */ " ",   /* 0x43 */ " ",
    /* 0x44 */ " ",   /* 0x45 */ " ",   /* 0x46 */ " ",   /* 0x47 */ " ",
    /* 0x48 */ " ",   /* 0x49 */ " ",   /* 0x4A */ " ",   /* 0x4B */ " ",
    /* 0x4C */ " ",   /* 0x4D */ " ",   /* 0x4E */ " ",   /* 0x4F */ " ",
    /* 0x50 */ " ",   /* 0x51 */ " ",   /* 0x52 */ " ",   /* 0x53 */ " ",
    /* 0x54 */ " ",   /* 0x55 */ " ",   /* 0x56 */ " ",   /* 0x57 */ " ",
    /* 0x58 */ " ",   /* 0x59 */ " ",   /* 0x5A */ " ",   /* 0x5B */ " ",
    /* 0x5C */ " ",   /* 0x5D */ " ",   /* 0x5E */ " ",   /* 0x5F */ " ",
    /* 0x60 */ " ",   /* 0x61 */ " ",   /* 0x62 */ " ",   /* 0x63 */ " ",
    /* 0x64 */ " ",
    /* 0x65 */ "\xe2\x82\xac",  /* € (U+20AC) in UTF-8 */
                      /* 0x66 */ " ",   /* 0x67 */ " ",
    /* 0x68 */ " ",   /* 0x69 */ " ",   /* 0x6A */ " ",   /* 0x6B */ " ",
    /* 0x6C */ " ",   /* 0x6D */ " ",   /* 0x6E */ " ",   /* 0x6F */ " ",
    /* 0x70 */ " ",   /* 0x71 */ " ",   /* 0x72 */ " ",   /* 0x73 */ " ",
    /* 0x74 */ " ",   /* 0x75 */ " ",   /* 0x76 */ " ",   /* 0x77 */ " ",
    /* 0x78 */ " ",   /* 0x79 */ " ",   /* 0x7A */ " ",   /* 0x7B */ " ",
    /* 0x7C */ " ",   /* 0x7D */ " ",   /* 0x7E */ " ",   /* 0x7F */ " ",
};

/// Maps UTF-8 extension character → extension code point (0x00-0x7F).
/// Used by the encoder to decide whether to emit ESC + code.
inline const std::unordered_map<std::string, uint8_t>& utf8ToGsm7ExtMap()
{
    static const std::unordered_map<std::string, uint8_t> map = []() {
        std::unordered_map<std::string, uint8_t> m;
        m.reserve(10);
        // Only the 10 defined extension characters have entries.
        // Code points whose entry is a plain space are NOT added - a space
        // is already in the basic table and must not be treated as extension.
        m["\f"]               = 0x0A;  // form feed
        m["^"]                = 0x14;  // caret
        m["{"]                = 0x28;  // left curly bracket
        m["}"]                = 0x29;  // right curly bracket
        m["\\"]               = 0x2F;  // backslash
        m["["]                = 0x3C;  // left square bracket
        m["~"]                = 0x3D;  // tilde
        m["]"]                = 0x3E;  // right square bracket
        m["|"]                = 0x40;  // vertical bar / pipe
        m["\xe2\x82\xac"]     = 0x65;  // € (U+20AC)
        return m;
    }();
    return map;
}

// ---------------------------------------------------------------------------
// UTF-8 byte-length helper
// ---------------------------------------------------------------------------

/// Return the byte length of the UTF-8 character whose first byte is @p first.
/// Returns 1 for all malformed lead bytes so that callers always make progress.
inline std::size_t utf8CharByteLength(unsigned char first) noexcept
{
    if      ((first & 0x80) == 0x00) return 1;
    else if ((first & 0xE0) == 0xC0) return 2;
    else if ((first & 0xF0) == 0xE0) return 3;
    else if ((first & 0xF8) == 0xF0) return 4;
    return 1; // malformed lead byte - skip one byte to avoid infinite loops
}

} // namespace simcm
