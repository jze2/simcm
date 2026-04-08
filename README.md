# simcm - SIM Card Contact Manager

`simcm` is a Linux command-line utility for reading and writing contacts
on a GSM SIM or USIM card via any PC/SC-compatible smart card reader.
It uses a CSV file as the interchange format.

## Features

- Read all contacts from EF_ADN / EF_FDN / EF_SDN to CSV.
- Write all contacts from CSV to SIM (overwriting every record).
- Enable or disable PIN1 verification with `--enable-pin` / `--disable-pin`.
- Automatic SIM / USIM detection.
- GSM 7-bit and UCS-2 name encoding with automatic selection (compact 0x81/0x82 forms preferred).
- BCD phone number encoding/decoding, full TON/NPI support.
- `--ascii-only`: transliterate non-ASCII names to ASCII 7-bit via GNU iconv.
- Dry-run **by default** - no SIM changes unless `--wet-run` is given.
- Multiple reader support with `--show-readers` / `--reader <index>`.
- Internationalised messages: English and Czech, selected from `$LANG`.
- Doxygen-documented source code.

## Dependencies

| Package | Purpose |
|---------|---------|
| `libpcsclite-dev` | PC/SC smart card API headers and shared library |
| `pcscd` | PC/SC Resource Manager daemon (must be running at runtime) |
| `cmake` ≥ 3.16 | Build system |
| `ninja` | Build backend (required by PKGBUILD; optional for manual builds) |
| `g++` with C++17 | Compiler |
| `pkg-config` | Locates pcsclite compile/link flags |
| `libiconv` (glibc) | UTF-8 → ASCII transliteration (`--ascii-only`) |
| `doxygen` (optional) | API documentation generation |
| `graphviz` (optional) | Doxygen call graphs |

Install on Arch Linux:

```sh
sudo pacman -S pcsclite cmake gcc pkg-config doxygen graphviz
```

Install on Debian/Ubuntu:

```sh
sudo apt install libpcsclite-dev pcscd cmake g++ pkg-config doxygen graphviz
```

For 32-bit builds also install the multilib support:

```sh
# Arch
sudo pacman -S lib32-pcsclite gcc-multilib

# Debian/Ubuntu
sudo apt install gcc-multilib libpcsclite-dev:i386
```

## Building

All binaries are placed directly in `build/`.  The build system auto-detects
the host architecture:

- **64-bit host** - builds `simcm` (64-bit), `simcm32` (32-bit via `-m32`),
  and `simcm_tests`.
- **32-bit host** - builds `simcm32` and `simcm_tests` only (no 64-bit binary).

### Using the Makefile (recommended)

```sh
make          # build everything supported on this host (= make all)
make build64  # build only simcm   (64-bit; error on a 32-bit host)
make build32  # build only simcm32 (32-bit)
make tests    # build only simcm_tests
make clean    # remove build/ and all generated files
```

After the first `make` (or `make build64`) a `compile_commands.json` symlink is
created at the project root so that clangd / LSP editors pick up the correct
compiler flags automatically.

### Using CMake directly

```sh
# Configure (once)
cmake -B build -DCMAKE_BUILD_TYPE=Release

# Build individual targets
cmake --build build --target simcm        # 64-bit binary (64-bit host only)
cmake --build build --target simcm32      # 32-bit binary
cmake --build build --target simcm_tests  # test binary
cmake --build build --parallel            # build everything
```

The `messages/` directory is copied next to each binary automatically after
every successful build.

### Building for 32-bit on a 64-bit host

`simcm32` is always built alongside `simcm` on a 64-bit host - no extra flags
are required.  Ensure the multilib toolchain and 32-bit pcsclite are installed
(see Dependencies above).

## Generating API documentation

```sh
cmake --build build --target docs
# Output: docs/doxygen/html/index.html
```

The generated HTML is placed in `docs/doxygen/html/index.html`.
`Doxyfile.in` is the CMake template; the configured `Doxyfile` is written
into `build/` during the configure step.

## Usage

```
simcm --show-readers [--debug]
simcm --output <csv_file|-> [--reader <idx>] [--ef ADN|FDN|SDN] [--messages-dir <path>] [--debug]
simcm --input  <csv_file>   [--reader <idx>] [--ef ADN|FDN|SDN]
                            [--ascii-only] [--shorten-names <n>]
                            [--pin <code>] [--wet-run]
                            [--messages-dir <path>] [--debug]
simcm --enable-pin          [--reader <idx>] [--pin <code>]
simcm --disable-pin         [--reader <idx>] [--pin <code>]
simcm --version | -V
```

### Options

| Option | Description |
|--------|-------------|
| `--show-readers` | List all available PC/SC readers with vendor, serial, ATR. |
| `--reader <idx>` | Use reader at zero-based index (default: 0). |
| `--output <file\|->` | Read contacts from SIM and write to CSV (`-` = stdout). |
| `--input  <file>` | Read contacts from CSV and write to SIM. |
| `--ef ADN\|FDN\|SDN` | Phonebook EF to use (default: ADN). |
| `--ascii-only` | Transliterate non-ASCII contact names to ASCII before writing. |
| `--adf-only` | Disable USIM EF_PBR/EF_EXT1 extensions; use classic EF_ADN path only. |
| `--debug` | Enable verbose debug output. |
| `--pin <code>` | Supply PIN1 for cards that require it. **Security note:** the PIN is visible in the process list; prefer entering it interactively when possible. |
| `--shorten-names <n>` | Truncate all contact names to at most *n* Unicode characters before writing. |
| `--wet-run` | Perform actual SIM writes (default is dry-run). |
| `--enable-pin` | Enable PIN1 verification requirement on the card. Prompts for the current PIN unless `--pin` is given. |
| `--disable-pin` | Disable PIN1 verification requirement on the card. Prompts for the current PIN unless `--pin` is given. Not supported by all cards. |
| `--messages-dir <path>` | Override messages directory path. |
| `--help`, `-h` | Show help. |
| `-V`, `--version` | Show program version and exit. |

> **Warning**: Each incorrect PIN attempt during `--enable-pin` or `--disable-pin`
> decrements the PIN retry counter. After the counter reaches zero (typically 3
> failed attempts) the PIN is **blocked** and can only be unblocked with the PUK
> code. Unlocking via PUK is **not implemented** in simcm — use a phone or a
> dedicated SIM tool if the PIN becomes blocked.

### Examples

```sh
# List readers
simcm --show-readers

# Dump all contacts to stdout (dry-run, safe)
simcm --output -

# Save contacts to a file
simcm --output contacts.csv

# Preview what would be written (dry-run, default)
simcm --input contacts.csv

# Actually write contacts to SIM
simcm --input contacts.csv --wet-run

# Write with ASCII transliteration using reader index 1
simcm --input contacts.csv --reader 1 --ascii-only --wet-run

# Enable PIN1 (prompts interactively for current PIN)
simcm --enable-pin

# Disable PIN1 (supply PIN on command line - note: visible in process list)
simcm --disable-pin --pin 1234
```

## Name encoding

When writing contacts, the name field of each EF_ADN record is encoded as follows:

1. **GSM 7-bit** (1 byte/character) - used when every character in the name
   is in the GSM 7-bit default alphabet (ETSI TS 123 038 §6.2).

2. **UCS-2 compact form 0x81** (3-byte header + 1 byte/character) - used when
   the name contains non-GSM-7 characters that all fall within a contiguous
   128-codepoint window whose base fits in 8 bits (window start ≤ U+FF80).
   For an alpha field of *N* bytes, this form stores up to *N*−3 characters.

3. **UCS-2 compact form 0x82** (4-byte header + 1 byte/character) - used when
   0x81 is not applicable but all non-GSM-7 characters fit in any
   128-codepoint window in the BMP.  Stores up to *N*−4 characters.

4. **UCS-2 raw form 0x80** (1-byte header + 2 bytes/character) - fallback when
   non-GSM-7 characters span more than one 128-wide window.  Stores up to
   (*N*−1)/2 characters.

Compact forms 0x81/0x82 are preferred because they save 1 byte per character
compared to 0x80, allowing longer names to fit in the same fixed-size alpha
field.  This is particularly noticeable with accented Latin names (Czech,
Slovak, Polish, etc.) where all characters typically fall in the Latin
Extended-A block (U+0100-U+017F).

All three forms are fully decoded by the reader.

## CSV format

```csv
surname,given_names,number
Smith,Alice,+420123456789
"Doe, Jr.",Bob,+420987654321
```

- UTF-8 encoding.
- Header row required: `surname,given_names,number`.
- Fields containing commas or quotes must be RFC 4180-quoted.
- Empty rows are skipped.

## Message files

Language-specific messages are loaded from `messages/<lang>.txt` at
runtime.  The language is derived from the `LANG` environment variable
(two-letter ISO 639-1 code).  Bundled languages:

- `messages/en.txt` - English (built-in fallback)
- `messages/cs.txt` - Czech

If the language file is missing, English built-ins are used and a
warning is printed to stderr.

## Runtime requirements

- `pcscd` daemon must be running: `sudo systemctl start pcscd`
- The user must have permission to access the PC/SC socket (typically
  add to the `pcscd` group or run as root).

## Project structure

```
simcm/
├── src/
│   ├── main.cpp                    CLI entry point, argument parsing
│   ├── messages.hpp                Internationalised message ID enum + catalogue template
│   ├── messages.cpp                MessageCatalogue implementation (file loading, built-in English)
│   ├── pcsc_manager.hpp/.cpp       PC/SC reader enumeration and card connection
│   ├── sim_filesystem.hpp/.cpp     Low-level SIM APDU operations (SELECT, READ RECORD, etc.)
│   ├── sim_phonebook.hpp/.cpp      High-level phonebook read/write orchestration
│   ├── sim_adn_record.cpp          ADN record encode/decode (BCD, GSM-7 unpacked, UCS-2)
│   ├── sim_encoding_bcd.cpp        BCD phone number encode/decode
│   ├── sim_encoding_gsm7.cpp       GSM 7-bit packed codec (encode, decode, isEncodable)
│   ├── sim_encoding_ucs2.cpp       UCS-2 name encoding/decoding (0x80/0x81/0x82 forms)
│   ├── gsm7_table.hpp              GSM-7 basic and extension character tables + reverse maps
│   ├── card_type.hpp               CardType enum (SIM/USIM/UNKNOWN) shared across subsystems
│   ├── secure_util.hpp             secureErase() overloads using explicit_bzero() for PIN/key material
│   ├── iscard_api.hpp              Thin abstraction layer over PC/SC SCardTransmit
│   ├── transliteration.hpp/.cpp    UTF-8 → ASCII via GNU iconv (`--ascii-only`)
│   └── csv_handler.hpp/.cpp        CSV read/write using the vendored csv-parser library
├── messages/
│   ├── en.txt                      English message strings (built-in fallback)
│   └── cs.txt                      Czech message strings
├── test/
│   ├── pcsc_types_stub.hpp/.cpp    Stub that suppresses the real <winscard.h> in tests
│   ├── mock_scard_api.hpp          Google Mock implementation of iscard_api.hpp
│   ├── test_bcd_encoding.cpp       Unit tests: BCD encode/decode
│   ├── test_csv_handler.cpp        Unit tests: CSV read/write
│   ├── test_fci_parsing.cpp        Unit tests: FCI/FCP TLV parsing
│   ├── test_gsm7bit_encoding.cpp   Unit tests: GSM-7 packed codec + extension table
│   ├── test_messages.cpp           Unit tests: message catalogue loading
│   ├── test_national_chars.cpp     Unit tests: national character round-trips
│   ├── test_phonebook_integration.cpp  Integration tests: full phonebook read/write
│   ├── test_sim_filesystem.cpp     Unit tests: SIM filesystem layer
│   ├── test_ucs2_encoding.cpp      Unit tests: UCS-2 encode/decode (all three forms)
│   └── test_data/
│       └── simple_phonebook.csv    Sample CSV fixture used by integration tests
├── third_party/
│   └── csv.hpp                     Vendored csv-parser single-header library (see below)
├── completion/
│   └── simcm.bash                  Bash tab-completion script for simcm and simcm32
├── pkg/
│   ├── PKGBUILD                    Arch Linux package build script (64-bit + 32-bit)
│   ├── LICENSE                     BSD 3-Clause licence text
│   └── README                      Packaging notes
├── CMakeLists.txt                  CMake build definition
├── Doxyfile.in                     Doxygen configuration template (CMake fills in version/paths)
├── Makefile                        Convenience wrapper: all / 64bit / 32bit / clean
└── README.md                       This file
```

## Vendored Libraries

| File | Library | Version | Purpose |
|------|---------|---------|---------|
| `third_party/csv.hpp` | [csv-parser](https://github.com/vincentlaucsb/csv-parser) | single-header snapshot | Zero-dependency RFC 4180 CSV reading and writing. Vendored to avoid a runtime dependency and to ensure a reproducible build. No modifications have been made to the upstream file. |
