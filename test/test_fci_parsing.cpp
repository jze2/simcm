/**
 * @file test_fci_parsing.cpp
 * @brief Unit tests for SimFilesystem::parseFci().
 *
 * Tests cover:
 *  - UICC FCP format (tag 0x62) with LINEAR_FIXED EF
 *  - UICC FCP format with TRANSPARENT EF
 *  - Legacy GSM SIM format (TS 151 011 clause 9.2.1) with fill byte
 *  - Malformed / too-short data
 *  - Legacy GSM SIM with transparent structure (fill byte)
 *  - UICC FCP with short tag 0x82 (derives record count)
 *  - Legacy GSM SIM LINEAR_FIXED without fill byte (anchor base=0)
 *  - Legacy GSM SIM TRANSPARENT without fill byte (anchor base=0)
 *  - Legacy GSM SIM unrecognized response → UNKNOWN type
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "pcsc_types_stub.hpp"   // MUST be first - suppresses real <winscard.h>

#include <gtest/gtest.h>
#include <vector>
#include <cstdint>

#include "../src/sim_filesystem.hpp"

namespace simcm {

// ---------------------------------------------------------------------------
// Helper: build a UICC FCP TLV buffer
// ---------------------------------------------------------------------------

/**
 * @brief Assemble a minimal UICC FCP (tag 0x62) response buffer.
 *
 * @param descriptor_bytes  Value bytes for tag 0x82 (file descriptor).
 * @param file_size         16-bit file size written into tag 0x80.
 * @param file_id           16-bit file identifier written into tag 0x83.
 * @return                  Byte vector ready to pass to parseFci().
 */
static std::vector<uint8_t> build_uicc_fcp(
    const std::vector<uint8_t>& descriptor_bytes,
    uint16_t                    file_size,
    uint16_t                    file_id)
{
    // Tag 0x80 (file size data): 2 value bytes
    std::vector<uint8_t> tag_80 = {
        0x80, 0x02,
        static_cast<uint8_t>(file_size >> 8),
        static_cast<uint8_t>(file_size & 0xFF)
    };

    // Tag 0x82 (file descriptor)
    std::vector<uint8_t> tag_82;
    tag_82.push_back(0x82);
    tag_82.push_back(static_cast<uint8_t>(descriptor_bytes.size()));
    tag_82.insert(tag_82.end(), descriptor_bytes.begin(), descriptor_bytes.end());

    // Tag 0x83 (file identifier): 2 value bytes
    std::vector<uint8_t> tag_83 = {
        0x83, 0x02,
        static_cast<uint8_t>(file_id >> 8),
        static_cast<uint8_t>(file_id & 0xFF)
    };

    // Compute total length of the nested TLV items
    const uint8_t template_length = static_cast<uint8_t>(
        tag_80.size() + tag_82.size() + tag_83.size());

    std::vector<uint8_t> fcp;
    fcp.push_back(0x62);                 // FCP template tag
    fcp.push_back(template_length);      // template length
    fcp.insert(fcp.end(), tag_80.begin(), tag_80.end());
    fcp.insert(fcp.end(), tag_82.begin(), tag_82.end());
    fcp.insert(fcp.end(), tag_83.begin(), tag_83.end());
    return fcp;
}

// ---------------------------------------------------------------------------
// Helper: build a legacy GSM SIM FCI response (16 bytes minimum)
// ---------------------------------------------------------------------------

/**
 * @brief Assemble a 16-byte legacy GSM SIM FCI buffer (with fill byte).
 *
 * Layout from ETSI TS 151 011 clause 9.2.1.  This helper places the fill
 * byte at data[0], so spec byte N maps to data[N].  The anchor-based parser
 * will detect this as base=1 (BASE_FILL).
 *
 *  bytes[0]    = 0x00 (fill byte — prepended before Table 9 data)
 *  bytes[1-2]  = RFU
 *  bytes[3-4]  = file size (big-endian)
 *  bytes[5-6]  = file identifier (big-endian)
 *  bytes[7]    = type of file (0x02 = EF)
 *  bytes[8-13] = access conditions / status / length
 *  bytes[14]   = structure (0x00=transparent, 0x01=linear fixed, 0x03=cyclic)
 *  bytes[15]   = length of one record
 */
static std::vector<uint8_t> build_legacy_fci(
    uint16_t file_size,
    uint16_t file_id,
    uint8_t  structure_byte,
    uint8_t  record_length)
{
    std::vector<uint8_t> fci(16, 0x00);
    fci[3]  = static_cast<uint8_t>(file_size >> 8);
    fci[4]  = static_cast<uint8_t>(file_size & 0xFF);
    fci[5]  = static_cast<uint8_t>(file_id >> 8);
    fci[6]  = static_cast<uint8_t>(file_id & 0xFF);
    fci[7]  = 0x02;            // type = EF
    fci[14] = structure_byte;
    fci[15] = record_length;
    return fci;
}

// ===========================================================================
// Test cases
// ===========================================================================

// ---------------------------------------------------------------------------
// Test 1: UICC FCP with LINEAR_FIXED EF
// ---------------------------------------------------------------------------

TEST(FciParsing, UiccFcpLinearFixed)
{
    // Arrange
    // Tag 0x82 descriptor per ETSI TS 102 221 §11.1.1.4.3:
    //   byte[0] = 0x02  → LINEAR_FIXED
    //   byte[1] = 0x21  → data coding byte
    //   byte[2] = 0x00  → record length high byte  (big-endian: 0x001C = 28)
    //   byte[3] = 0x1C  → record length low byte
    //   byte[4] = 0x0A  → number of records (1 byte per spec)
    const std::vector<uint8_t> descriptor_bytes = { 0x02, 0x21, 0x00, 0x1C, 0x0A };
    const uint16_t expected_file_size      = 280;   // 28 * 10
    const uint16_t expected_file_id        = 0x6F3A;
    const uint8_t  expected_record_length  = 28;
    const uint8_t  expected_num_records    = 10;

    const std::vector<uint8_t> fcp = build_uicc_fcp(
        descriptor_bytes, expected_file_size, expected_file_id);

    // Act
    const FileProperties props = SimFilesystem::parseFci(fcp);

    // Assert
    EXPECT_EQ(props.file_type,        SimFileType::LINEAR_FIXED);
    EXPECT_EQ(props.record_length,    expected_record_length);
    EXPECT_EQ(props.number_of_records, expected_num_records);
    EXPECT_EQ(props.file_id,          expected_file_id);
    EXPECT_EQ(props.file_size,        expected_file_size);
}

// ---------------------------------------------------------------------------
// Test 2: UICC FCP with TRANSPARENT EF
// ---------------------------------------------------------------------------

TEST(FciParsing, UiccFcpTransparent)
{
    // Arrange
    // descriptor_byte & 0x07 == 0x01 → TRANSPARENT
    const std::vector<uint8_t> descriptor_bytes = { 0x01, 0x21 };
    const uint16_t file_size = 512;
    const uint16_t file_id   = 0x6F30;

    const std::vector<uint8_t> fcp = build_uicc_fcp(descriptor_bytes, file_size, file_id);

    // Act
    const FileProperties props = SimFilesystem::parseFci(fcp);

    // Assert
    EXPECT_EQ(props.file_type,     SimFileType::TRANSPARENT);
    EXPECT_EQ(props.record_length, 0);
    EXPECT_EQ(props.file_id,       file_id);
    EXPECT_EQ(props.file_size,     file_size);
}

// ---------------------------------------------------------------------------
// Test 3: Legacy GSM SIM format - LINEAR_FIXED
// ---------------------------------------------------------------------------

TEST(FciParsing, LegacyGsmLinearFixed)
{
    // Arrange
    const uint16_t file_size     = 280;   // 28 records * 10 bytes each = 280
    const uint16_t file_id       = 0x6F3A;
    const uint8_t  record_length = 28;
    const uint8_t  structure     = 0x01;  // LINEAR_FIXED

    const std::vector<uint8_t> fci = build_legacy_fci(
        file_size, file_id, structure, record_length);

    // Act
    const FileProperties props = SimFilesystem::parseFci(fci);

    // Assert
    EXPECT_EQ(props.file_type,         SimFileType::LINEAR_FIXED);
    EXPECT_EQ(props.record_length,     record_length);
    EXPECT_EQ(props.file_id,           file_id);
    EXPECT_EQ(props.file_size,         file_size);
    // number_of_records derived from file_size / record_length
    EXPECT_EQ(props.number_of_records, static_cast<uint8_t>(file_size / record_length));
}

// ---------------------------------------------------------------------------
// Test 4: Malformed / too-short data → UNKNOWN file type
// ---------------------------------------------------------------------------

TEST(FciParsing, MalformedTooShort)
{
    // Arrange - only 1 byte (less than minimum of 2)
    const std::vector<uint8_t> fci = { 0x62 };

    // Act
    const FileProperties props = SimFilesystem::parseFci(fci);

    // Assert
    EXPECT_EQ(props.file_type, SimFileType::UNKNOWN);
}

// ---------------------------------------------------------------------------
// Test 5: Legacy GSM SIM with transparent structure (structure byte = 0x00)
// ---------------------------------------------------------------------------

TEST(FciParsing, LegacyGsmTransparent)
{
    // Arrange
    const uint16_t file_size     = 256;
    const uint16_t file_id       = 0x6F07;
    const uint8_t  structure     = 0x00;  // transparent
    const uint8_t  record_length = 0;     // not used for transparent EF

    const std::vector<uint8_t> fci = build_legacy_fci(
        file_size, file_id, structure, record_length);

    // Act
    const FileProperties props = SimFilesystem::parseFci(fci);

    // Assert
    EXPECT_EQ(props.file_type, SimFileType::TRANSPARENT);
    EXPECT_EQ(props.file_id,   file_id);
    EXPECT_EQ(props.file_size, file_size);
}

// ---------------------------------------------------------------------------
// Test 6: UICC FCP with short tag 0x82 (2 bytes - no record_length or count)
//         → number_of_records must be derived from file_size / record_length
//           supplied via a separate full-length tag 0x82 isn't possible here;
//           instead we use a 4-byte descriptor (has record_length, no count).
// ---------------------------------------------------------------------------

TEST(FciParsing, UiccFcpShortDescriptorDerivesRecordCount)
{
    // Arrange
    // Tag 0x82 with 4 bytes per ETSI TS 102 221 §11.1.1.4:
    //   byte[0] = descriptor (LINEAR_FIXED), byte[1] = data coding,
    //   bytes[2-3] = record length big-endian (0x001C = 28), no count bytes
    // The parser must derive number_of_records = file_size / record_length.
    const std::vector<uint8_t> descriptor_bytes = { 0x02, 0x21, 0x00, 0x1C };
    const uint16_t file_size   = 280;    // 28 * 10
    const uint16_t file_id     = 0x6F3A;

    const std::vector<uint8_t> fcp = build_uicc_fcp(
        descriptor_bytes, file_size, file_id);

    // Act
    const FileProperties props = SimFilesystem::parseFci(fcp);

    // Assert
    EXPECT_EQ(props.file_type,         SimFileType::LINEAR_FIXED);
    EXPECT_EQ(props.record_length,     static_cast<uint8_t>(28));
    EXPECT_EQ(props.number_of_records, static_cast<uint8_t>(10))
        << "number_of_records must be derived as file_size/record_length "
           "when the tag 0x82 omits the record count byte";
    EXPECT_EQ(props.file_id,   file_id);
    EXPECT_EQ(props.file_size, file_size);
}

// ---------------------------------------------------------------------------
// Helper: build a legacy GSM SIM FCI response WITHOUT fill byte (15 bytes)
// ---------------------------------------------------------------------------

/**
 * @brief Assemble a 15-byte legacy GSM SIM FCI buffer (no fill byte).
 *
 * Layout from ETSI TS 151 011 clause 9.2.1.  Spec byte N maps directly to
 * data[N − 1] (standard 0-indexed).  The anchor-based parser will detect
 * this as base=0 (BASE_NO_FILL).
 *
 *  bytes[0-1]  = RFU                       (spec bytes 1-2)
 *  bytes[2-3]  = file size (big-endian)    (spec bytes 3-4)
 *  bytes[4-5]  = file identifier           (spec bytes 5-6)
 *  bytes[6]    = type of file (0x02 = EF)  (spec byte 7)
 *  bytes[7]    = RFU                       (spec byte 8)
 *  bytes[8-10] = access conditions         (spec bytes 9-11)
 *  bytes[11]   = file status               (spec byte 12)
 *  bytes[12]   = length of following data   (spec byte 13)
 *  bytes[13]   = structure of EF           (spec byte 14)
 *  bytes[14]   = length of one record      (spec byte 15)
 */
static std::vector<uint8_t> build_legacy_fci_no_fill(
    uint16_t file_size,
    uint16_t file_id,
    uint8_t  structure_byte,
    uint8_t  record_length)
{
    std::vector<uint8_t> fci(15, 0x00);
    // Spec byte 3 → data[2], spec byte 4 → data[3]
    fci[2]  = static_cast<uint8_t>(file_size >> 8);
    fci[3]  = static_cast<uint8_t>(file_size & 0xFF);
    // Spec byte 5 → data[4], spec byte 6 → data[5]
    fci[4]  = static_cast<uint8_t>(file_id >> 8);
    fci[5]  = static_cast<uint8_t>(file_id & 0xFF);
    // Spec byte 7 → data[6]
    fci[6]  = 0x02;            // type = EF
    // Spec byte 14 → data[13]
    fci[13] = structure_byte;
    // Spec byte 15 → data[14]
    fci[14] = record_length;
    return fci;
}

// ---------------------------------------------------------------------------
// Test 7: Legacy GSM SIM LINEAR_FIXED without fill byte (anchor base=0)
// ---------------------------------------------------------------------------

TEST(FciParsing, LegacyGsmLinearFixedNoFill)
{
    // Arrange
    const uint16_t file_size     = 280;   // 10 records × 28 bytes
    const uint16_t file_id       = 0x6F3A;
    const uint8_t  record_length = 28;
    const uint8_t  structure     = 0x01;  // LINEAR_FIXED

    const std::vector<uint8_t> fci = build_legacy_fci_no_fill(
        file_size, file_id, structure, record_length);

    // Act
    const FileProperties props = SimFilesystem::parseFci(fci);

    // Assert
    EXPECT_EQ(props.file_type,         SimFileType::LINEAR_FIXED);
    EXPECT_EQ(props.record_length,     record_length);
    EXPECT_EQ(props.file_id,           file_id);
    EXPECT_EQ(props.file_size,         file_size);
    EXPECT_EQ(props.number_of_records, static_cast<uint8_t>(file_size / record_length));
}

// ---------------------------------------------------------------------------
// Test 8: Legacy GSM SIM TRANSPARENT without fill byte (anchor base=0)
// ---------------------------------------------------------------------------

TEST(FciParsing, LegacyGsmTransparentNoFill)
{
    // Arrange
    const uint16_t file_size     = 256;
    const uint16_t file_id       = 0x6F07;
    const uint8_t  structure     = 0x00;  // transparent
    const uint8_t  record_length = 0;     // not used for transparent EF

    const std::vector<uint8_t> fci = build_legacy_fci_no_fill(
        file_size, file_id, structure, record_length);

    // Act
    const FileProperties props = SimFilesystem::parseFci(fci);

    // Assert
    EXPECT_EQ(props.file_type, SimFileType::TRANSPARENT);
    EXPECT_EQ(props.file_id,   file_id);
    EXPECT_EQ(props.file_size, file_size);
}

// ---------------------------------------------------------------------------
// Test 9: Legacy GSM SIM unrecognized response → UNKNOWN type
// ---------------------------------------------------------------------------

TEST(FciParsing, LegacyGsmUnrecognizedResponse)
{
    // Arrange — 16 bytes of 0xAA: no valid anchor at either base offset.
    // File ID would be 0xAAAA (non-zero) at both candidate positions, but
    // the type byte (0xAA) is neither 0x02 nor 0x04, so anchoring fails.
    const std::vector<uint8_t> fci(16, 0xAA);

    // Act
    const FileProperties props = SimFilesystem::parseFci(fci);

    // Assert — defaults: UNKNOWN type, zero sizes
    EXPECT_EQ(props.file_type,         SimFileType::UNKNOWN);
    EXPECT_EQ(props.file_id,           static_cast<uint16_t>(0));
    EXPECT_EQ(props.file_size,         static_cast<uint16_t>(0));
    EXPECT_EQ(props.record_length,     static_cast<uint8_t>(0));
    EXPECT_EQ(props.number_of_records, static_cast<uint8_t>(0));
}

// ---------------------------------------------------------------------------
// Test 10: UICC FCP with 0x81-prefixed (two-byte) outer template length
//
// Exercises the BER-TLV multi-byte length decoding for the outer 0x62
// template.  The template content is identical to Test 1 but the outer
// length field is encoded as { 0x81, LL } instead of a bare byte.
// ---------------------------------------------------------------------------

TEST(FciParsing, UiccFcpMultiByteLengthOuter81)
{
    // Build the inner TLV items manually so we can wrap them with 0x81 LL.
    // Tag 0x80: file size 280 (0x0118)
    const std::vector<uint8_t> tag_80 = { 0x80, 0x02, 0x01, 0x18 };
    // Tag 0x82: LINEAR_FIXED, record_length=28(0x1C), num_records=10(0x0A)
    const std::vector<uint8_t> tag_82 = { 0x82, 0x05, 0x02, 0x21, 0x00, 0x1C, 0x0A };
    // Tag 0x83: file id 0x6F3A
    const std::vector<uint8_t> tag_83 = { 0x83, 0x02, 0x6F, 0x3A };

    const uint8_t inner_len = static_cast<uint8_t>(
        tag_80.size() + tag_82.size() + tag_83.size());

    // FCP = { 0x62, 0x81, inner_len, ...inner... }
    std::vector<uint8_t> fcp = { 0x62, 0x81, inner_len };
    fcp.insert(fcp.end(), tag_80.begin(), tag_80.end());
    fcp.insert(fcp.end(), tag_82.begin(), tag_82.end());
    fcp.insert(fcp.end(), tag_83.begin(), tag_83.end());

    // Act
    const FileProperties props = SimFilesystem::parseFci(fcp);

    // Assert
    EXPECT_EQ(props.file_type,         SimFileType::LINEAR_FIXED);
    EXPECT_EQ(props.record_length,     static_cast<uint8_t>(28));
    EXPECT_EQ(props.number_of_records, static_cast<uint16_t>(10));
    EXPECT_EQ(props.file_id,           static_cast<uint16_t>(0x6F3A));
    EXPECT_EQ(props.file_size,         static_cast<uint16_t>(280));
}

// ---------------------------------------------------------------------------
// Test 11: UICC FCP with 0x82-prefixed (three-byte) outer template length
//
// Same logical content as Test 10 but uses the { 0x82, HH, LL } form for
// the outer FCP template length.  Validates the three-byte path.
// ---------------------------------------------------------------------------

TEST(FciParsing, UiccFcpMultiByteLengthOuter82)
{
    // Same inner TLVs as Test 10
    const std::vector<uint8_t> tag_80 = { 0x80, 0x02, 0x01, 0x18 };
    const std::vector<uint8_t> tag_82 = { 0x82, 0x05, 0x02, 0x21, 0x00, 0x1C, 0x0A };
    const std::vector<uint8_t> tag_83 = { 0x83, 0x02, 0x6F, 0x3A };

    const uint8_t inner_len = static_cast<uint8_t>(
        tag_80.size() + tag_82.size() + tag_83.size());

    // FCP = { 0x62, 0x82, 0x00, inner_len, ...inner... }
    std::vector<uint8_t> fcp = { 0x62, 0x82, 0x00, inner_len };
    fcp.insert(fcp.end(), tag_80.begin(), tag_80.end());
    fcp.insert(fcp.end(), tag_82.begin(), tag_82.end());
    fcp.insert(fcp.end(), tag_83.begin(), tag_83.end());

    // Act
    const FileProperties props = SimFilesystem::parseFci(fcp);

    // Assert
    EXPECT_EQ(props.file_type,         SimFileType::LINEAR_FIXED);
    EXPECT_EQ(props.record_length,     static_cast<uint8_t>(28));
    EXPECT_EQ(props.number_of_records, static_cast<uint16_t>(10));
    EXPECT_EQ(props.file_id,           static_cast<uint16_t>(0x6F3A));
    EXPECT_EQ(props.file_size,         static_cast<uint16_t>(280));
}

// ---------------------------------------------------------------------------
// Test 12: UICC FCP where an inner TLV uses a 0x81-prefixed length field
//
// Verifies that TlvReader correctly decodes the 0x81 LL form for inner tags.
// The tag 0x80 (file size) is given a length field of { 0x81, 0x02 } instead
// of the usual bare 0x02.
// ---------------------------------------------------------------------------

TEST(FciParsing, UiccFcpInnerTlvMultiByteLength81)
{
    // Build tag_80 with 0x81-prefixed length: { 0x80, 0x81, 0x02, 0x01, 0x18 }
    const std::vector<uint8_t> tag_80 = { 0x80, 0x81, 0x02, 0x01, 0x18 };
    // Normal tag_82 and tag_83
    const std::vector<uint8_t> tag_82 = { 0x82, 0x05, 0x02, 0x21, 0x00, 0x1C, 0x0A };
    const std::vector<uint8_t> tag_83 = { 0x83, 0x02, 0x6F, 0x3A };

    const uint8_t inner_len = static_cast<uint8_t>(
        tag_80.size() + tag_82.size() + tag_83.size());

    std::vector<uint8_t> fcp = { 0x62, inner_len };
    fcp.insert(fcp.end(), tag_80.begin(), tag_80.end());
    fcp.insert(fcp.end(), tag_82.begin(), tag_82.end());
    fcp.insert(fcp.end(), tag_83.begin(), tag_83.end());

    // Act
    const FileProperties props = SimFilesystem::parseFci(fcp);

    // Assert
    EXPECT_EQ(props.file_type,         SimFileType::LINEAR_FIXED);
    EXPECT_EQ(props.record_length,     static_cast<uint8_t>(28));
    EXPECT_EQ(props.number_of_records, static_cast<uint16_t>(10));
    EXPECT_EQ(props.file_id,           static_cast<uint16_t>(0x6F3A));
    EXPECT_EQ(props.file_size,         static_cast<uint16_t>(280));
}

} // namespace simcm
