/**
 * @file test_csv_handler.cpp
 * @brief Unit tests for readCsvFile() and writeCsvToStream().
 *
 * Tests cover:
 *  - Reading a simple CSV file including national-character rows
 *  - Writing a CSV and reading it back (round-trip)
 *  - skip_empty=true omits is_empty entries
 *  - skip_empty=false includes is_empty entries
 *  - Header row is present in output
 *  - Name with comma gets quoted in output
 *
 * @note TEST_DATA_DIR is injected by CMake as a compile definition pointing
 *       to the test/test_data/ directory in the source tree.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "pcsc_types_stub.hpp"   // MUST be first - suppresses real <winscard.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <cstdio>

#include "../src/csv_handler.hpp"
#include "../src/sim_phonebook.hpp"

namespace simcm {

// ---------------------------------------------------------------------------
// Helper: write a string to a temporary file, return its path
// ---------------------------------------------------------------------------

static std::string write_temp_csv(const std::string& contents)
{
    // ::testing::TempDir() returns a GTest-managed temp directory (GTest >= 1.11)
    const std::string temp_path =
        ::testing::TempDir() + "simcm_test_csv.csv";
    std::ofstream out(temp_path);
    out << contents;
    return temp_path;
}

// ---------------------------------------------------------------------------
// Test 1: Read simple CSV file - all 7 non-empty column combinations
//         plus 5 national-character rows at the end
//
// The test data file exercises every combination of filled/empty fields:
//   row 0: surname + names + number  (all three filled)
//   row 1: surname          + number  (names empty)
//   row 2:          names   + number  (surname empty)
//   row 3: surname + names            (number empty)
//   row 4: surname                    (names and number empty)
//   row 5:          names             (surname and number empty)
//   row 6:                   number   (surname and names empty)
//   row 7: (all empty)                → skipped by reader; not in results
//   row 8: Czech  "Dvořák" / "Jan"   (non-GSM-7 national chars)
//   row 9: German "Müller" / "Hans"  (non-GSM-7 umlaut in surname)
//  row 10: Cyrillic "Иванов" / "Сергей" (Cyrillic script)
//  row 11: Japanese "山田" / "太郎"  (CJK script)
//  row 12: Arabic given name "عمر"   (Arabic script, surname empty)
// ---------------------------------------------------------------------------

TEST(CsvHandler, ReadSimpleCsvFile)
{
    // Arrange
    const std::string csv_path = TEST_DATA_DIR "/simple_phonebook.csv";

    // Act
    ASSERT_TRUE(std::filesystem::exists(csv_path))
        << "Test data file not found: " << csv_path;
    const std::vector<PhonebookEntry> entries = readCsvFile(csv_path);

    // Assert - 12 entries: the fully-empty row must have been skipped
    ASSERT_EQ(entries.size(), 12u);

    // row 0: surname="Smith", given_names="John", number="+441234567890"
    EXPECT_EQ(entries[0].surname,     "Smith");
    EXPECT_EQ(entries[0].given_names, "John");
    EXPECT_EQ(entries[0].number,      "+441234567890");

    // row 1: surname="Jones", given_names="", number="+420987654321"
    EXPECT_EQ(entries[1].surname,     "Jones");
    EXPECT_EQ(entries[1].given_names, "");
    EXPECT_EQ(entries[1].number,      "+420987654321");

    // row 2: surname="", given_names="Marie", number="5551234"
    EXPECT_EQ(entries[2].surname,     "");
    EXPECT_EQ(entries[2].given_names, "Marie");
    EXPECT_EQ(entries[2].number,      "5551234");

    // row 3: surname="Brown", given_names="Alice", number=""
    EXPECT_EQ(entries[3].surname,     "Brown");
    EXPECT_EQ(entries[3].given_names, "Alice");
    EXPECT_EQ(entries[3].number,      "");

    // row 4: surname="Taylor", given_names="", number=""
    EXPECT_EQ(entries[4].surname,     "Taylor");
    EXPECT_EQ(entries[4].given_names, "");
    EXPECT_EQ(entries[4].number,      "");

    // row 5: surname="", given_names="Bob", number=""
    EXPECT_EQ(entries[5].surname,     "");
    EXPECT_EQ(entries[5].given_names, "Bob");
    EXPECT_EQ(entries[5].number,      "");

    // row 6: surname="", given_names="", number="+49301234567"
    EXPECT_EQ(entries[6].surname,     "");
    EXPECT_EQ(entries[6].given_names, "");
    EXPECT_EQ(entries[6].number,      "+49301234567");

    // row 7: Czech "Dvořák" / "Jan" - ř=U+0159, á=U+00E1
    // UTF-8: D v o \xc5\x99 \xc3\xa1 k
    EXPECT_EQ(entries[7].surname,     "Dvo\xc5\x99\xc3\xa1k");  // "Dvořák"
    EXPECT_EQ(entries[7].given_names, "Jan");
    EXPECT_EQ(entries[7].number,      "+420601234567");

    // row 8: German "Müller" / "Hans" - ü=U+00FC
    // UTF-8: M \xc3\xbc l l e r
    EXPECT_EQ(entries[8].surname,     "M\xc3\xbcller");  // "Müller"
    EXPECT_EQ(entries[8].given_names, "Hans");
    EXPECT_EQ(entries[8].number,      "+4930987654");

    // row 9: Cyrillic "Иванов" / "Сергей"
    // И=U+0418, в=U+0432, а=U+0430, н=U+043D, о=U+043E, в=U+0432
    // UTF-8: \xd0\x98\xd0\xb2\xd0\xb0\xd0\xbd\xd0\xbe\xd0\xb2
    EXPECT_EQ(entries[9].surname,
              "\xd0\x98\xd0\xb2\xd0\xb0\xd0\xbd\xd0\xbe\xd0\xb2");  // "Иванов"
    // С=U+0421, е=U+0435, р=U+0440, г=U+0433, е=U+0435, й=U+0439
    // UTF-8: \xd0\xa1\xd0\xb5\xd1\x80\xd0\xb3\xd0\xb5\xd0\xb9
    EXPECT_EQ(entries[9].given_names,
              "\xd0\xa1\xd0\xb5\xd1\x80\xd0\xb3\xd0\xb5\xd0\xb9");  // "Сергей"
    EXPECT_EQ(entries[9].number,      "+79161234567");

    // row 10: Japanese "山田" / "太郎" (CJK)
    // 山=U+5C71 UTF-8:\xe5\xb1\xb1, 田=U+7530 UTF-8:\xe7\x94\xb0
    EXPECT_EQ(entries[10].surname,
              "\xe5\xb1\xb1\xe7\x94\xb0");  // "山田"
    // 太=U+592A UTF-8:\xe5\xa4\xaa, 郎=U+90CE UTF-8:\xe9\x83\x8e
    EXPECT_EQ(entries[10].given_names,
              "\xe5\xa4\xaa\xe9\x83\x8e");  // "太郎"
    EXPECT_EQ(entries[10].number,  "+81312345678");

    // row 11: Arabic given name "عمر" (surname empty)
    // ع=U+0639 UTF-8:\xd8\xb9, م=U+0645 UTF-8:\xd9\x85, ر=U+0631 UTF-8:\xd8\xb1
    EXPECT_EQ(entries[11].surname, "");
    EXPECT_EQ(entries[11].given_names,
              "\xd8\xb9\xd9\x85\xd8\xb1");  // "عمر"
    EXPECT_EQ(entries[11].number,  "+966501234567");
}

// ---------------------------------------------------------------------------
// Test 2: Write then read round-trip preserves name and number
// ---------------------------------------------------------------------------

TEST(CsvHandler, WriteReadRoundTrip)
{
    // Arrange
    std::vector<PhonebookEntry> original_entries;

    PhonebookEntry entry_a;
    entry_a.surname      = "Dave";
    entry_a.given_names  = "";
    entry_a.number       = "+4401632960000";
    entry_a.record_index = 1;
    entry_a.is_empty     = false;
    original_entries.push_back(entry_a);

    PhonebookEntry entry_b;
    entry_b.surname      = "Eve";
    entry_b.given_names  = "";
    entry_b.number       = "07700900000";
    entry_b.record_index = 2;
    entry_b.is_empty     = false;
    original_entries.push_back(entry_b);

    PhonebookEntry entry_c;
    entry_c.surname      = "Frank";
    entry_c.given_names  = "";
    entry_c.number       = "+4901761234567";
    entry_c.record_index = 3;
    entry_c.is_empty     = false;
    original_entries.push_back(entry_c);

    // Write to a string stream first to get CSV text
    std::ostringstream csv_stream;
    writeCsvToStream(original_entries, csv_stream, /*skip_empty=*/true);
    const std::string csv_text = csv_stream.str();

    // Write that text to a temp file
    const std::string temp_path = write_temp_csv(csv_text);

    // Act - read back
    const std::vector<PhonebookEntry> read_back = readCsvFile(temp_path);

    // Cleanup
    std::remove(temp_path.c_str());

    // Assert
    ASSERT_EQ(read_back.size(), 3u);
    EXPECT_EQ(read_back[0].surname,     "Dave");
    EXPECT_EQ(read_back[0].given_names, "");
    EXPECT_EQ(read_back[0].number,      "+4401632960000");
    EXPECT_EQ(read_back[1].surname,     "Eve");
    EXPECT_EQ(read_back[1].given_names, "");
    EXPECT_EQ(read_back[1].number,      "07700900000");
    EXPECT_EQ(read_back[2].surname,     "Frank");
    EXPECT_EQ(read_back[2].given_names, "");
    EXPECT_EQ(read_back[2].number,      "+4901761234567");
}

// ---------------------------------------------------------------------------
// Test 3: skip_empty=true omits entries where is_empty == true
// ---------------------------------------------------------------------------

TEST(CsvHandler, WriteSkipEmptyTrue)
{
    // Arrange
    std::vector<PhonebookEntry> entries;

    PhonebookEntry real_entry;
    real_entry.surname      = "Alice";
    real_entry.given_names  = "";
    real_entry.number       = "12345";
    real_entry.record_index = 1;
    real_entry.is_empty     = false;
    entries.push_back(real_entry);

    PhonebookEntry empty_entry;
    empty_entry.surname      = "";
    empty_entry.given_names  = "";
    empty_entry.number       = "";
    empty_entry.record_index = 2;
    empty_entry.is_empty     = true;
    entries.push_back(empty_entry);

    // Act
    std::ostringstream out;
    writeCsvToStream(entries, out, /*skip_empty=*/true);
    const std::string csv_text = out.str();

    // Write to temp and read back
    const std::string temp_path = write_temp_csv(csv_text);
    const std::vector<PhonebookEntry> read_back = readCsvFile(temp_path);
    std::remove(temp_path.c_str());

    // Assert - only the non-empty entry should appear
    ASSERT_EQ(read_back.size(), 1u);
    EXPECT_EQ(read_back[0].surname, "Alice");
}

// ---------------------------------------------------------------------------
// Test 4: skip_empty=false includes entries where is_empty == true
// ---------------------------------------------------------------------------

TEST(CsvHandler, WriteSkipEmptyFalse)
{
    // Arrange
    std::vector<PhonebookEntry> entries;

    PhonebookEntry real_entry;
    real_entry.surname      = "Alice";
    real_entry.given_names  = "";
    real_entry.number       = "12345";
    real_entry.record_index = 1;
    real_entry.is_empty     = false;
    entries.push_back(real_entry);

    PhonebookEntry empty_entry;
    empty_entry.surname      = "";
    empty_entry.given_names  = "";
    empty_entry.number       = "";
    empty_entry.record_index = 2;
    empty_entry.is_empty     = true;
    entries.push_back(empty_entry);

    // Act
    std::ostringstream out;
    writeCsvToStream(entries, out, /*skip_empty=*/false);
    const std::string csv_text = out.str();

    // Assert - the raw CSV text must contain 3 lines: header + Alice + blank row
    // readCsvFile() always skips blank rows by design; we test the raw output instead.
    std::size_t line_count = 0;
    for (const char ch : csv_text)
    {
        if (ch == '\n') ++line_count;
    }
    EXPECT_EQ(line_count, 3u) << "Expected: header line, Alice line, blank line";

    // Also confirm the blank row is present as an empty CSV row ",,\n"
    EXPECT_NE(csv_text.find(",,\n"), std::string::npos)
        << "Empty entry should produce a bare ',,' row";
}

// ---------------------------------------------------------------------------
// Test 5: Header row "surname,given_names,number" is present in output
// ---------------------------------------------------------------------------

TEST(CsvHandler, OutputContainsHeader)
{
    // Arrange
    std::vector<PhonebookEntry> entries;
    PhonebookEntry entry;
    entry.surname      = "Test";
    entry.given_names  = "";
    entry.number       = "0";
    entry.record_index = 1;
    entry.is_empty     = false;
    entries.push_back(entry);

    // Act
    std::ostringstream out;
    writeCsvToStream(entries, out, /*skip_empty=*/true);
    const std::string csv_text = out.str();

    // Assert - first line must be the header
    const std::string first_line = csv_text.substr(0, csv_text.find('\n'));
    EXPECT_EQ(first_line, "surname,given_names,number");
}

// ---------------------------------------------------------------------------
// Test 6: Name containing a comma is quoted in the CSV output
// ---------------------------------------------------------------------------

TEST(CsvHandler, NameWithCommaIsQuoted)
{
    // Arrange
    std::vector<PhonebookEntry> entries;
    PhonebookEntry entry;
    entry.surname      = "Smith, John";  // comma inside surname triggers quoting
    entry.given_names  = "";
    entry.number       = "12345";
    entry.record_index = 1;
    entry.is_empty     = false;
    entries.push_back(entry);

    // Act
    std::ostringstream out;
    writeCsvToStream(entries, out, /*skip_empty=*/true);
    const std::string csv_text = out.str();

    // Assert - the surname field must be surrounded by double-quotes
    // CSV spec: field containing comma is quoted as "Smith, John"
    EXPECT_NE(csv_text.find("\"Smith, John\""), std::string::npos);
}

} // namespace simcm
