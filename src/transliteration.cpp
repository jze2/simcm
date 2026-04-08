/**
 * @file transliteration.cpp
 * @brief UTF-8 to ASCII transliteration using GNU libiconv //TRANSLIT.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#include "transliteration.hpp"
#include "messages.hpp"

#include <iconv.h>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

/**
 * @brief RAII wrapper for an iconv_t conversion descriptor.
 *
 * Ensures iconv_close() is called even when an exception is thrown
 * between iconv_open() and the end of the conversion scope.
 */
struct IConvGuard
{
    explicit IConvGuard(iconv_t cd) noexcept : cd_(cd) {}
    ~IConvGuard() { if (cd_ != reinterpret_cast<iconv_t>(-1)) iconv_close(cd_); }

    // Non-copyable, non-movable - lifetime tied to single scope
    IConvGuard(const IConvGuard&)            = delete;
    IConvGuard& operator=(const IConvGuard&) = delete;

    iconv_t cd_;
};

} // anonymous namespace

namespace simcm {

std::string transliterateToAscii(const std::string& utf8_input)
{
    if (utf8_input.empty())
    {
        return {};
    }

    // Open conversion descriptor: UTF-8 → ASCII with transliteration
    // The //TRANSLIT suffix instructs iconv to replace unmappable characters
    // with their closest ASCII equivalents (e.g. ä → a, ü → u).
    // NOTE: setlocale(LC_CTYPE, "") must have been called in main() before
    // this function is invoked; otherwise the "C" locale's transliteration
    // tables will be used and non-ASCII characters may map to '?'.
    iconv_t conversion_descriptor = iconv_open("ASCII//TRANSLIT", "UTF-8");
    if (conversion_descriptor == reinterpret_cast<iconv_t>(-1))
    {
        throw std::runtime_error(msgf(MessageId::ICONV_OPEN_FAILED,
                                      "UTF-8", "ASCII//TRANSLIT",
                                      std::strerror(errno)));
    }
    const IConvGuard guard(conversion_descriptor);

    // Prepare input and output buffers
    std::string            ascii_result;
    const std::size_t      input_byte_count  = utf8_input.size();
    const std::size_t      output_buffer_size = input_byte_count * 4 + 16;
    std::vector<char>      output_buffer(output_buffer_size, '\0');

    // iconv() requires a non-const char* pointer to the input buffer (POSIX
    // signature: char** inbuf).  The POSIX standard specifies char** rather
    // than const char** for the input parameter, even though iconv does not
    // modify the input data.  The const_cast is therefore safe and is the
    // standard way to call iconv() with a const source string.
    char*        input_cursor_nc   = const_cast<char*>(utf8_input.data());
    char*        output_cursor     = output_buffer.data();
    std::size_t  input_bytes_remaining  = input_byte_count;
    std::size_t  output_bytes_remaining = output_buffer_size;

    const std::size_t iconv_result = iconv(conversion_descriptor,
                                           &input_cursor_nc,
                                           &input_bytes_remaining,
                                           &output_cursor,
                                           &output_bytes_remaining);

    if (iconv_result == static_cast<std::size_t>(-1) && errno != E2BIG)
    {
        // Partial conversion failure - use whatever was converted so far
        std::cerr << msg(MessageId::TRANSLITERATION_FAILED)
                  << ": " << std::strerror(errno) << std::endl;
    }

    // Build result from the output buffer (up to where the cursor ended)
    const std::size_t bytes_written =
        output_buffer_size - output_bytes_remaining;

    ascii_result.assign(output_buffer.data(), bytes_written);

    // Replace any remaining NUL bytes or non-ASCII characters with '?'
    for (char& character : ascii_result)
    {
        if (static_cast<unsigned char>(character) > 127 || character == '\0')
        {
            character = '?';
        }
    }

    return ascii_result;
}

std::vector<std::string> transliterateNamesToAscii(
    const std::vector<std::string>& utf8_names)
{
    std::vector<std::string> ascii_names;
    ascii_names.reserve(utf8_names.size());

    for (const std::string& utf8_name : utf8_names)
    {
        ascii_names.push_back(transliterateToAscii(utf8_name));
    }

    return ascii_names;
}

} // namespace simcm
