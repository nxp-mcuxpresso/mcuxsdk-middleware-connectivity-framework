/**********************************************************************************
 * Copyright 2026 NXP
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ********************************************************************************** */

/**********************************************************************************
 *************************************************************************************
 * Include
 *************************************************************************************
 ********************************************************************************** */

#include <stdbool.h>

#include "fwk_platform_devmgr.h"
#include "fwk_platform_definitions.h"

/**********************************************************************************
 *************************************************************************************
 * Public functions
 *************************************************************************************
 *
 * MCXW25 uses the HWParameter backend. The device carries neither a BD address
 * nor an IEEE 802.15.4 MAC address in NMPA, and no unique identifier is exposed
 * yet (PLATFORM_GetMCUUid() returns a zero length), so the NMPA and UID reads
 * report DEVMGR_NotSupported_c. The HWParameter resolution chain then relies on
 * the HWParameter store and, when blank, on the MAC generation service which
 * draws a random address and persists it in the HWParameter store.
 *
 ********************************************************************************** */

int PLATFORM_DEVMGR_GetBdAddrFromNMPA(uint8_t *pOutAddr)
{
    (void)pOutAddr;
    /* MCXW25 carries no BD address in NMPA. */
    return DEVMGR_NotSupported_c;
}

int PLATFORM_DEVMGR_Get154AddrFromNMPA(uint8_t *pOutAddr)
{
    (void)pOutAddr;
    /* MCXW25 carries no IEEE 802.15.4 MAC address in NMPA. */
    return DEVMGR_NotSupported_c;
}

int PLATFORM_DEVMGR_GetBdAddrFromUID(uint8_t *pOutAddr)
{
    (void)pOutAddr;
    /* No unique identifier is available on MCXW25 yet, see PLATFORM_GetMCUUid(). */
    return DEVMGR_NotSupported_c;
}

int PLATFORM_DEVMGR_Get154AddrFromUID(uint8_t *pOutAddr)
{
    (void)pOutAddr;
    /* No unique identifier is available on MCXW25 yet, see PLATFORM_GetMCUUid(). */
    return DEVMGR_NotSupported_c;
}

/*! *********************************************************************************
 * \brief  Read the Bluetooth device address from the customer store.
 *
 * \param[out] pOutAddr  buffer of DEVMGR_BD_ADDR_SZ bytes receiving the address
 *
 * \note dummy implementation, actual access is done via HwParameter
 *
 * \return DEVMGR_NotSupported_c
 ********************************************************************************** */
int PLATFORM_DEVMGR_GetBdAddressCust(uint8_t *pOutAddr)
{
    /* MISRA rule 8.6 avoidance: dummy implementation, actual access is done via HwParameter */
    (void)pOutAddr;
    return DEVMGR_NotSupported_c;
}

/*! *********************************************************************************
 * \brief  Program the Bluetooth device address in the platform store.
 *
 * \param[in] pAddr  buffer of DEVMGR_BD_ADDR_SZ bytes containing the address
 *
 * \note dummy implementation, actual access is done via HwParameter
 *
 * \return DEVMGR_NotSupported_c
 ********************************************************************************** */
int PLATFORM_DEVMGR_SetBdAddress(const uint8_t *pAddr)
{
    /* MISRA rule 8.6 avoidance: dummy implementation, actual access is done via HwParameter */
    (void)pAddr;
    return DEVMGR_NotSupported_c;
}

/*! *********************************************************************************
 * \brief  Read the IEEE 802.15.4 device address from the platform store.
 *
 * \param[out] pOutAddr  buffer of DEVMGR_154_ADDR_SZ bytes receiving the address
 *
 * \note dummy implementation, actual access is done via HwParameter
 *
 * \return DEVMGR_NotSupported_c
 ********************************************************************************** */
int PLATFORM_DEVMGR_Get154AddressCust(uint8_t *pOutAddr)
{
    /* MISRA rule 8.6 avoidance: dummy implementation, actual access is done via HwParameter */
    (void)pOutAddr;
    return DEVMGR_NotSupported_c;
}

/*! *********************************************************************************
 * \brief  Program the IEEE 802.15.4 device address in the platform store.
 *
 * \param[in] pAddr  buffer of DEVMGR_154_ADDR_SZ bytes containing the address
 *
 * \note dummy implementation, actual access is done via HwParameter
 *
 * \return DEVMGR_NotSupported_c
 ********************************************************************************** */
int PLATFORM_DEVMGR_Set154Address(const uint8_t *pAddr)
{
    /* MISRA rule 8.6 avoidance: dummy implementation, actual access is done via HwParameter */
    (void)pAddr;
    return DEVMGR_NotSupported_c;
}

/*! *********************************************************************************
 * \brief  Read the 32 MHz crystal trim value from the platform store.
 *
 * \param[out] pOutTrim  receives the 32 MHz crystal trim value
 *
 * \return DEVMGR_NotSupported_c
 ********************************************************************************** */
int PLATFORM_DEVMGR_Get32MHzTrim(uint8_t *pOutTrim)
{
    /* MISRA rule 8.6 avoidance: dummy implementation, actual access is done via HwParameter */
    (void)pOutTrim;
    return DEVMGR_NotSupported_c;
}

/*! *********************************************************************************
 * \brief  Program the 32 MHz crystal trim value in the platform store.
 *
 * \param[in] trim  32 MHz crystal trim value to store
 *
 * \return DEVMGR_NotSupported_c
 ********************************************************************************** */
int PLATFORM_DEVMGR_Set32MHzTrim(uint8_t trim)
{
    /* MISRA rule 8.6 avoidance: dummy implementation, actual access is done via HwParameter */
    (void)trim;
    return DEVMGR_NotSupported_c;
}

/*! *********************************************************************************
 * \brief  Read the 32 kHz crystal load-capacitance trim from the platform store.
 *
 * \param[out] pOutCap  receives the 32 kHz crystal load-capacitance value
 *
 * \return DEVMGR_NotSupported_c
 ********************************************************************************** */
int PLATFORM_DEVMGR_Get32kHzTrim(uint8_t *pOutCap)
{
    /* MISRA rule 8.6 avoidance: dummy implementation, actual access is done via HwParameter */
    (void)pOutCap;
    return DEVMGR_NotSupported_c;
}

/*! *********************************************************************************
 * \brief  Program the 32 kHz crystal load-capacitance trim in the platform store.
 *
 * \param[in] cap  32 kHz crystal load-capacitance value to store
 *
 * \return DEVMGR_NotSupported_c
 ********************************************************************************** */
int PLATFORM_DEVMGR_Set32kHzTrim(uint8_t cap)
{
    /* MISRA rule 8.6 avoidance: dummy implementation, actual access is done via HwParameter */
    (void)cap;
    return DEVMGR_NotSupported_c;
}
