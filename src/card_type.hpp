/**
 * @file card_type.hpp
 * @brief SIM / USIM card type enumeration shared across subsystems.
 *
 * Extracted so that pcsc_manager.hpp does not need to include
 * sim_filesystem.hpp (and vice-versa) just to share this enum.
 *
 * @author  jze@centrum.cz
 * @date    2026-04-08
 */

#pragma once

namespace simcm {

/**
 * @brief Result of automatic SIM / USIM detection.
 *
 * Produced by PcscManager::detectCardType() and stored in SimFilesystem so
 * that SELECT commands can use the correct P2 byte for each card family.
 */
enum class CardType
{
    SIM,        ///< GSM SIM (2G), identified by ATR / SELECT response.
    USIM,       ///< USIM (3G/4G/5G), identified by ATR / SELECT response.
    UNKNOWN     ///< Could not determine type; fall back to SIM behaviour.
};

} // namespace simcm
