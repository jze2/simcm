/**
 * @file apdu_constants.hpp
 * @brief Named APDU instruction and class byte constants for simcm.
 *
 * All constants are drawn from:
 *  - ISO/IEC 7816-4 (APDU structure)
 *  - ETSI TS 102 221 v16.4.0 (UICC-Terminal Interface)
 *  - ETSI TS 151 011 v4.15.0 (GSM SIM Application Specification)
 *
 * Using named constants instead of raw hex literals improves readability,
 * makes APDU construction self-documenting, and makes it easy to grep for
 * all usages of a particular instruction when auditing APDU handling.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

#include <cstdint>

namespace simcm::apdu {

// ---------------------------------------------------------------------------
// Class bytes (CLA)
// ---------------------------------------------------------------------------

/// Standard interindustry CLA byte (ISO/IEC 7816-4 §5.4.1).
/// Used for all UICC/USIM commands (ETSI TS 102 221 §11).
constexpr uint8_t CLA_STANDARD = 0x00;

/// Legacy GSM SIM class byte (ETSI TS 151 011 §9.1 / GSM 11.11 §8.1).
/// Used by 2G SIM cards; not recognised by UICC/USIM cards which use
/// CLA_STANDARD (0x00) instead.
constexpr uint8_t CLA_GSM      = 0xA0;

// ---------------------------------------------------------------------------
// Instruction bytes (INS)
// ---------------------------------------------------------------------------

/// SELECT - select a file by file identifier or path
/// (ETSI TS 102 221 §11.1.1; TS 151 011 §9.2.1).
constexpr uint8_t INS_SELECT         = 0xA4;

/// READ RECORD - read one record from the currently selected linear EF
/// (ETSI TS 102 221 §11.1.5; TS 151 011 §9.2.5).
constexpr uint8_t INS_READ_RECORD    = 0xB2;

/// UPDATE RECORD - overwrite one record in the currently selected linear EF
/// (ETSI TS 102 221 §11.1.6; TS 151 011 §9.2.6).
constexpr uint8_t INS_UPDATE_RECORD  = 0xDC;

/// READ BINARY - read bytes from the currently selected transparent EF
/// (ETSI TS 102 221 §11.1.3; TS 151 011 §9.2.3).
constexpr uint8_t INS_READ_BINARY    = 0xB0;

/// VERIFY CHV/PIN - verify a PIN/CHV value
/// (ETSI TS 102 221 §11.1.9; TS 151 011 §9.2.12).
constexpr uint8_t INS_VERIFY_CHV     = 0x20;

/// DISABLE CHV - disable the PIN verification requirement
/// (ETSI TS 102 221 §11.1.11; TS 151 011 §9.2.9).
constexpr uint8_t INS_DISABLE_CHV    = 0x26;

/// ENABLE CHV - re-enable the PIN verification requirement
/// (ETSI TS 102 221 §11.1.12; TS 151 011 §9.2.10).
constexpr uint8_t INS_ENABLE_CHV     = 0x28;

/// GET RESPONSE - retrieve response data pending after a SELECT on T=0
/// (ISO/IEC 7816-4 §7.6.1 / ETSI TS 102 221 §7.3.1.1; TS 151 011 §9.2.18).
constexpr uint8_t INS_GET_RESPONSE   = 0xC0;

// ---------------------------------------------------------------------------
// SELECT P1/P2 parameter bytes
// ---------------------------------------------------------------------------

/// SELECT P1: select by file identifier (FID).
constexpr uint8_t SELECT_P1_BY_FID   = 0x00;

/// SELECT P2: return FCI template (ETSI TS 102 221 §11.1.1 - USIM/UICC).
constexpr uint8_t SELECT_P2_FCI_USIM = 0x04;

/// SELECT P2: return FCI (TS 151 011 §9.2.1 - legacy GSM SIM).
constexpr uint8_t SELECT_P2_FCI_GSM  = 0x00;

} // namespace simcm::apdu
