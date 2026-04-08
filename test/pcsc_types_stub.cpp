/**
 * @file pcsc_types_stub.cpp
 * @brief Definitions of PCSC global objects for unit-test builds.
 *
 * In production builds these symbols are provided by libpcsclite.so.
 * When building the test target (which does NOT link against libpcsclite),
 * this translation unit provides the definitions so the linker is satisfied.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

// Include the stub header first so SCARD_S_SUCCESS is defined before any
// project header pulls in the real <winscard.h>.
#include "pcsc_types_stub.hpp"

#include <cstdio>

// ---------------------------------------------------------------------------
// PCI global instances
// ---------------------------------------------------------------------------

SCARD_IO_REQUEST g_rgSCardT0Pci = {SCARD_PROTOCOL_T0, sizeof(SCARD_IO_REQUEST)};
SCARD_IO_REQUEST g_rgSCardT1Pci = {SCARD_PROTOCOL_T1, sizeof(SCARD_IO_REQUEST)};

// ---------------------------------------------------------------------------
// pcsc_stringify_error stub
// ---------------------------------------------------------------------------

extern "C"
{

const char* pcsc_stringify_error(long error_code)
{
    thread_local char buf[64];
    std::snprintf(buf, sizeof(buf), "stub pcsc error (code: 0x%08lX)",
                  static_cast<unsigned long>(error_code));
    return buf;
}

} // extern "C"
