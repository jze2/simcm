/**
 * @file csv_handler.hpp
 * @brief CSV file reading and writing for simcm phonebook data.
 *
 * Reads a UTF-8 CSV file with columns "surname", "given_names", and "number" into a
 * vector of PhonebookEntry structs, and writes a vector of PhonebookEntry structs
 * back to a CSV file (or stdout).
 *
 * The CSV format is compatible with common spreadsheet applications:
 *  - First row is a header: @c surname,given_names,number
 *  - Subsequent rows contain contact data.
 *  - Fields are quoted when they contain commas, quotes, or newlines.
 *  - UTF-8 encoding throughout.
 *
 * Uses the csv-parser single-header library (third_party/csv.hpp).
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

#include "sim_phonebook.hpp"

#include <string>
#include <vector>
#include <ostream>

namespace simcm {

/**
 * @brief Read phonebook entries from a CSV file.
 *
 * Expects columns named @c surname, @c given_names, and @c number (case-sensitive).
 * Empty rows are skipped.  Leading/trailing whitespace in field values is
 * preserved as-is (the SIM stores it verbatim).
 *
 * @param file_path   Path to the input CSV file.
 * @return            Vector of decoded PhonebookEntry structs.
 * @throws std::runtime_error  If the file cannot be opened or parsed.
 */
[[nodiscard]] std::vector<PhonebookEntry> readCsvFile(const std::string& file_path);

/**
 * @brief Write phonebook entries to a CSV file or stdout.
 *
 * Writes a header row followed by one row per entry.  Empty entries
 * (is_empty == true) are skipped by default.
 *
 * @param entries         Entries to write.
 * @param output_stream   Destination stream (file or std::cout).
 * @param skip_empty      When true (default), entries with is_empty=true are omitted.
 * @throws std::runtime_error  If a write error occurs.
 */
void writeCsvToStream(const std::vector<PhonebookEntry>& entries,
                      std::ostream&                      output_stream,
                      bool                               skip_empty = true);

/**
 * @brief Write phonebook entries to a named CSV file.
 *
 * Convenience wrapper around writeCsvToStream() that opens the file.
 *
 * @param entries     Entries to write.
 * @param file_path   Destination file path.
 * @throws std::runtime_error  If the file cannot be opened or a write error occurs.
 */
void writeCsvFile(const std::vector<PhonebookEntry>& entries,
                  const std::string&                 file_path);

} // namespace simcm
