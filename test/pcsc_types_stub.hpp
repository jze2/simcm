/**
 * @file pcsc_types_stub.hpp
 * @brief Minimal stub definitions of PCSC/WinSCard types for unit tests.
 *
 * This header must be included FIRST in every test translation unit so that
 * the guard `#ifndef SCARD_S_SUCCESS` in iscard_api.hpp prevents it from
 * pulling in the real <winscard.h>.  All PCSC types and constants needed by
 * sim_filesystem.cpp and iscard_api.hpp are replicated here.
 *
 * The companion translation unit pcsc_types_stub.cpp provides the definitions
 * of the global PCI structs (g_rgSCardT0Pci, g_rgSCardT1Pci) and the stub
 * implementation of pcsc_stringify_error().
 *
 * @note This file intentionally avoids including any pcsclite header.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

#include <cstdint>

// ---------------------------------------------------------------------------
// PCSC primitive types
// ---------------------------------------------------------------------------

using LONG        = long;
using DWORD       = unsigned long;
using SCARDHANDLE = uintptr_t;

// ---------------------------------------------------------------------------
// SCARD_IO_REQUEST - protocol PCI structure
// ---------------------------------------------------------------------------

struct SCARD_IO_REQUEST
{
    DWORD dwProtocol;       ///< Protocol identifier
    DWORD cbPciLength;      ///< Length of the structure
};

// ---------------------------------------------------------------------------
// Protocol identifiers
// ---------------------------------------------------------------------------

static constexpr DWORD SCARD_PROTOCOL_UNDEFINED = 0x00000000UL;
static constexpr DWORD SCARD_PROTOCOL_T0        = 0x00000001UL;
static constexpr DWORD SCARD_PROTOCOL_T1        = 0x00000002UL;

// ---------------------------------------------------------------------------
// Return codes
// ---------------------------------------------------------------------------

// Use #define so that the #ifndef SCARD_S_SUCCESS guard in iscard_api.hpp
// is satisfied at the preprocessor level (constexpr wouldn't work there).
#define SCARD_S_SUCCESS          0x00000000L
#define SCARD_E_INVALID_HANDLE   ((LONG)0x80100003L)
#define SCARD_E_INVALID_PARAMETER ((LONG)0x80100004L)
#define SCARD_E_COMM_DATA_LOST   ((LONG)0x8010002FL)
#define SCARD_F_COMM_ERROR       ((LONG)0x80100013L)

// ---------------------------------------------------------------------------
// Global PCI structs (defined in pcsc_types_stub.cpp)
// In the real pcsclite library these are extern globals defined in libpcsclite.
// ---------------------------------------------------------------------------

extern SCARD_IO_REQUEST g_rgSCardT0Pci;
extern SCARD_IO_REQUEST g_rgSCardT1Pci;

/// Macro aliases that sim_filesystem.cpp uses (mirrors pcsclite winscard.h)
#define SCARD_PCI_T0  (&g_rgSCardT0Pci)
#define SCARD_PCI_T1  (&g_rgSCardT1Pci)

// ---------------------------------------------------------------------------
// pcsc_stringify_error - stub declaration
// ---------------------------------------------------------------------------

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Returns a human-readable error string for a PCSC return code.
 *        Stubbed in test builds (always returns "stub error").
 */
const char* pcsc_stringify_error(long error_code);

#ifdef __cplusplus
}
#endif
