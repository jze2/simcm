/**
 * @file csv_handler.cpp
 * @brief CSV phonebook read/write using the csv-parser single-header library.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "csv_handler.hpp"
#include "messages.hpp"

// Suppress warnings from third-party header under GCC 15
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wfloat-conversion"
#include "../third_party/csv.hpp"
#pragma GCC diagnostic pop

#include <fstream>
#include <algorithm>
#include <stdexcept>

namespace simcm {

// ---------------------------------------------------------------------------
// Phone number validation helper
// ---------------------------------------------------------------------------

/**
 * @brief Return true when @p number contains only valid phone number characters.
 *
 * A valid phone number may start with an optional '+' (international prefix)
 * followed by one or more decimal digits, '*', or '#'.  An empty string is
 * accepted (entries without a phone number are allowed in some phonebooks).
 *
 * @note ETSI TS 151 011 BCD encoding supports 'p' (pause, 0x0C), 'w' (wait,
 *       0x0D), and 'e' (expansion digit, 0x0E).  All three are accepted here
 *       for round-trip fidelity: a number read from SIM and written to CSV
 *       can be read back and re-encoded without loss.
 *
 * @param number  The phone number string to validate.
 * @return        True when the string is empty or matches the allowed pattern.
 */
[[nodiscard]] static bool isValidPhoneNumber(const std::string& number)
{
    if (number.empty())
    {
        return true;  // empty number is allowed (no number stored on SIM)
    }
    const std::size_t start = (number[0] == '+') ? 1u : 0u;
    return std::all_of(number.begin() + static_cast<std::ptrdiff_t>(start),
                       number.end(),
                       [](char character)
                       {
                           return std::isdigit(static_cast<unsigned char>(character))
                               || character == '*'
                               || character == '#'
                               || character == 'p'   // pause (BCD 0x0C)
                               || character == 'w'   // wait  (BCD 0x0D)
                               || character == 'e';  // expansion digit (BCD 0x0E)
                       });
}

// ---------------------------------------------------------------------------
// readCsvFile
// ---------------------------------------------------------------------------

std::vector<PhonebookEntry> readCsvFile(const std::string& file_path)
{
    csv::CSVReader reader(file_path);

    // Validate that the required columns are present before iterating
    {
        const std::vector<std::string> column_names = reader.get_col_names();
        const bool has_surname_column =
            std::find(column_names.begin(), column_names.end(), "surname") != column_names.end();
        const bool has_names_column =
            std::find(column_names.begin(), column_names.end(), "given_names") != column_names.end();
        const bool has_number_column =
            std::find(column_names.begin(), column_names.end(), "number") != column_names.end();

        if (!has_surname_column || !has_names_column || !has_number_column)
        {
            throw std::runtime_error(
                msgf(MessageId::CSV_MISSING_COLUMNS, file_path.c_str()));
        }
    }

    std::vector<PhonebookEntry> entries;
    int                         record_index = 1;

    for (csv::CSVRow& csv_row : reader)
    {
        const std::string surname_field = csv_row["surname"].get<std::string>();
        const std::string names_field   = csv_row["given_names"].get<std::string>();
        const std::string number_field  = csv_row["number"].get<std::string>();

        // Skip completely empty rows
        if (surname_field.empty() && names_field.empty() && number_field.empty())
        {
            continue;
        }

        // Early phone number format validation - report with row number for
        // easier debugging (invalid chars are otherwise only caught later
        // during BCD encoding in sim_encoding_bcd.cpp).
        if (!isValidPhoneNumber(number_field))
        {
            throw std::runtime_error(
                msgf(MessageId::CSV_INVALID_PHONE_NUMBER,
                     record_index,
                     number_field.c_str()));
        }

        PhonebookEntry entry;
        entry.surname      = surname_field;
        entry.given_names  = names_field;
        entry.number       = number_field;
        entry.record_index = record_index;
        entry.is_empty     = false;

        entries.push_back(std::move(entry));
        ++record_index;
    }

    return entries;
}

// ---------------------------------------------------------------------------
// writeCsvToStream
// ---------------------------------------------------------------------------

void writeCsvToStream(const std::vector<PhonebookEntry>& entries,
                      std::ostream&                      output_stream,
                      bool                               skip_empty)
{
    // Write header
    output_stream << "surname,given_names,number\n";

    if (!output_stream.good())
    {
        throw std::runtime_error(msgf(MessageId::CSV_WRITE_ERROR, "failed to write header"));
    }

    for (const PhonebookEntry& entry : entries)
    {
        if (skip_empty && entry.is_empty)
        {
            continue;
        }

        // RFC 4180 quoting: quote fields that contain comma, quote, or newline
        auto quote_field = [](const std::string& field_value) -> std::string
        {
            const bool needs_quoting =
                field_value.find(',')  != std::string::npos ||
                field_value.find('"')  != std::string::npos ||
                field_value.find('\n') != std::string::npos ||
                field_value.find('\r') != std::string::npos;

            if (!needs_quoting)
            {
                return field_value;
            }

            // Escape embedded double-quotes by doubling them
            std::string quoted_value = "\"";
            for (const char character : field_value)
            {
                if (character == '"')
                {
                    quoted_value += "\"\"";
                }
                else
                {
                    quoted_value += character;
                }
            }
            quoted_value += '"';
            return quoted_value;
        };

        output_stream << quote_field(entry.surname)
                      << ','
                      << quote_field(entry.given_names)
                      << ','
                      << quote_field(entry.number)
                      << '\n';

        if (!output_stream.good())
        {
            throw std::runtime_error(msgf(MessageId::CSV_WRITE_ERROR, "failed to write row"));
        }
    }
}

// ---------------------------------------------------------------------------
// writeCsvFile
// ---------------------------------------------------------------------------

void writeCsvFile(const std::vector<PhonebookEntry>& entries,
                  const std::string&                 file_path)
{
    std::ofstream output_file(file_path);
    if (!output_file.is_open())
    {
        throw std::runtime_error(msgf(MessageId::CSV_WRITE_ERROR, file_path.c_str()));
    }

    writeCsvToStream(entries, output_file, true);
}

} // namespace simcm
