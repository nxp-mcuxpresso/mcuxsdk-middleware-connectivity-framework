/*
 * Copyright 2022-2026 NXP
 * SPDX-License-Identifier: BSD-3-Clause
 */
/*! *********************************************************************************
 * \file
 *
 * This is the source file for the security module used by the connectivity stacks. The Security
 *    Module SecLib provides an abstraction from the Hardware to the upper layer.
 *    In this file, a wrapper to SSS component is implemented.
 *
 ********************************************************************************** */

/*! *********************************************************************************
*************************************************************************************
* Include
*************************************************************************************
********************************************************************************** */

#include "fsl_device_registers.h"
#include "fsl_os_abstraction.h"
#include "fsl_component_mem_manager.h"
#include "fsl_sss_sscp.h"
#include "sss_crypto.h"

#include "FunctionLib.h"
#include "fwk_platform.h"
#include "SecLib.h"
#include "RNG_Interface.h"
#include "fsl_debug_console.h"

#include "SecLib_ecp256.h"
#include "CryptoLibSW.h"

#include "fwk_config.h"

#include <assert.h>

/*! *********************************************************************************
*************************************************************************************
* Private macros
*************************************************************************************
********************************************************************************** */

#if defined __IAR_SYSTEMS_ICC__
#define STATIC_ASSERT static_assert
#else
#define STATIC_ASSERT _Static_assert
#endif

#if (defined(USE_RTOS) && (USE_RTOS > 0))
/* On ELE Sentinel, the mutex is mandatory */
#define gSecLibUseMutex_c TRUE
#else
#define gSecLibUseMutex_c FALSE
#endif

secResultType_t SecLibMutexCreate(void);

#define SECLIB_MUTEX_LOCK()   (void)SecLibMutexLock()
#define SECLIB_MUTEX_UNLOCK() (void)SecLibMutexUnlock()

#define KEY_ID_BLE0                        0x426c6530
#define ELE_S200_KEY_STORE_USER_ID_GENERIC 0

#ifndef gSecLibAllowLtkFromBlob_c
#define gSecLibAllowLtkFromBlob_c 0
#endif

/* Set all crypto operations needed  */
#define mSecLibKeyPropCryptoAlgoAll_c                                                                                 \
    SSS_KEYPROP_OPERATION_AES | SSS_KEYPROP_OPERATION_MAC | SSS_KEYPROP_OPERATION_AEAD | SSS_KEYPROP_OPERATION_ASYM | \
        SSS_KEYPROP_OPERATION_KDF

/*
 * __DSP_PRESENT is defined in the device specific file, however avoid use of __DSP_PRESENT to avoid
 * a dependency with SDK.
 * It is likely to be present on all Core M33, Core M7 and Core M4 devices.
 * Nonetheless RW61x was designed without ARM DSP extension, in which case avoid defining
 * gSecLibUseDspExtension_d.
 */

#ifndef gSecLibUseDspExtension_d
#define gSecLibUseDspExtension_d 0
#endif

#define AES_BLOCK_ALIGN_MASK (0x0000000fUL)
/* Compute number of whole AES block bytes */
#define AES_WHOLE_BLOCK_BYTES(_LEN_) ((uint32_t)(_LEN_) & ~AES_BLOCK_ALIGN_MASK)
/* Compute number of residual bytes constituting a partial AES block */
#define AES_PARTIAL_BLOCK_BYTES(_LEN_) ((uint32_t)(_LEN_)&AES_BLOCK_ALIGN_MASK)

/*! *********************************************************************************
*************************************************************************************
* Private type definitions
*************************************************************************************
********************************************************************************** */

/************************************************************************************
*************************************************************************************
* Private memory declarations
*************************************************************************************
************************************************************************************/
#if gSecLibUseMutex_c
/*! Mutex used to protect the AES Context when an RTOS is used. */
static OSA_MUTEX_HANDLE_DEFINE(mSecLibSssMutexId);
#endif /* gSecLibUseMutex_c */

static sss_ecp256_context_t  g_ECP_KeyPair;
static sss_ecp256_context_t *pECPKeyPair = ((void *)0);

static size_t  ecdhKeyPairBlobSize = (3 * ECP256_COORDINATE_LEN) + BLOB_DATA_OVERLAY_BYTE_LEN;
static uint8_t ecdhKeyPairBlob[(3 * ECP256_COORDINATE_LEN) + BLOB_DATA_OVERLAY_BYTE_LEN];

static bool_t IsSecLibEcdhContextInit = false;
#if (gSecLibUseBleDebugKeys_d == 1)
/*! Bluetooth LE debug keys as specified in section 2.3.5.6.1 vol. 3, part H of the Bluetooth Core specification version 5.4 */
static const ecp256KeyPair_t mBleDebugKeyPair = {
    .public_key.components_8bit.x = {0x20, 0xb0, 0x03, 0xd2, 0xf2, 0x97, 0xbe, 0x2c, 0x5e, 0x2c, 0x83,
                                     0xa7, 0xe9, 0xf9, 0xa5, 0xb9, 0xef, 0xf4, 0x91, 0x11, 0xac, 0xf4,
                                     0xfd, 0xdb, 0xcc, 0x03, 0x01, 0x48, 0x0e, 0x35, 0x9d, 0xe6},
    .public_key.components_8bit.y = {0xdc, 0x80, 0x9c, 0x49, 0x65, 0x2a, 0xeb, 0x6d, 0x63, 0x32, 0x9a,
                                     0xbf, 0x5a, 0x52, 0x15, 0x5c, 0x76, 0x63, 0x45, 0xc2, 0x8f, 0xed,
                                     0x30, 0x24, 0x74, 0x1c, 0x8e, 0xd0, 0x15, 0x89, 0xd2, 0x8b},
    .private_key.raw_8bit         = {0x3f, 0x49, 0xf6, 0xd4, 0xa3, 0xc5, 0x5f, 0x38, 0x74, 0xc9, 0xb3,
                                     0xe3, 0xd2, 0x10, 0x3f, 0x50, 0x4a, 0xff, 0x60, 0x7b, 0xeb, 0x40,
                                     0xb7, 0x99, 0x58, 0x99, 0xb8, 0xa6, 0xcd, 0x3c, 0x1a, 0xbd}};
#endif /* gSecLibUseBleDebugKeys_d */
/*! *********************************************************************************
*************************************************************************************
* Public prototypes
*************************************************************************************
********************************************************************************** */

/*! *********************************************************************************
*************************************************************************************
* Private prototypes
*************************************************************************************
********************************************************************************** */

static sss_status_t ELKE_BLE_SM_F5_DeriveKeysSecure(const uint8_t *pPubDhKeyObj,
                                                    const uint8_t *pDerivationDataMacKey,
                                                    const uint8_t *pDerivationDataLTK,
                                                    uint8_t       *pMacKey,
                                                    uint8_t       *pLTKBlob);

static uint8_t SecLib_Padding(const uint8_t *lastb, uint8_t pad_block[AES_BLOCK_SIZE], uint8_t length);
static uint8_t SecLib_DePadding(const uint8_t pad_block[AES_BLOCK_SIZE]);
static bool    ECP256_LePointValid(const ecp256Point_t *P);

/*! *********************************************************************************
*************************************************************************************
* Public functions
*************************************************************************************
********************************************************************************** */
secResultType_t SecLibMutexCreate(void)
{
    secResultType_t st = gSecSuccess_c;
#if gSecLibUseMutex_c
    static bool seclib_mutex_created = false;

    if (!seclib_mutex_created)
    {
        /*! Initialize the SecLib Mutex here. If not already done by RNG module */
        osa_status_t ret = OSA_MutexCreate((osa_mutex_handle_t)mSecLibSssMutexId);

        if (KOSA_StatusSuccess != ret)
        {
            st = gSecAllocError_c;
            assert(false);
        }
        else
        {
            seclib_mutex_created = true;
        }
    }
#endif
    return st;
}
secResultType_t SecLibMutexLock(void)
{
#if gSecLibUseMutex_c
    osa_status_t ret = OSA_MutexLock((osa_mutex_handle_t)mSecLibSssMutexId, osaWaitForever_c);
    return (ret == KOSA_StatusSuccess) ? gSecSuccess_c : gSecError_c;
#else
    return gSecSuccess_c;
#endif
}

secResultType_t SecLibMutexUnlock(void)
{
#if gSecLibUseMutex_c
    osa_status_t ret = OSA_MutexUnlock((osa_mutex_handle_t)mSecLibSssMutexId);
    return (ret == KOSA_StatusSuccess) ? gSecSuccess_c : gSecError_c;
#else
    return gSecSuccess_c;
#endif
}

/*! *********************************************************************************
 * \brief  This function performs initialization of the cryptographic HW acceleration.
 *
 ********************************************************************************** */

void SecLib_Init(void)
{
    /* Initialize cryptographic hardware.*/
    CLOCK_EnableClock(kCLOCK_Secsubsys);

    (void)SecLibMutexCreate();
}

/*! *********************************************************************************
 * \brief  This function performs initialization of the cryptografic HW acceleration.
 *
 ********************************************************************************** */
void SecLib_ReInit(void)
{
    IsSecLibEcdhContextInit = false;
    CRYPTO_ELEMU_reset();
    (void)CRYPTO_ReinitHardware();
}

/*! *********************************************************************************
 * \brief  This function will allow reinitizialize the cryptographic HW acceleration
 * next time we need it, typically after lowpower mode.
 *
 ********************************************************************************** */
void SecLib_DeInit(void)
{
    IsSecLibEcdhContextInit = false;
    CRYPTO_DeinitHardware();
}

/*! *********************************************************************************
 * \brief  This function performs AES-128-ECB encryption on a message block.
 *         This function only accepts input lengths which are multiple
 *         of 16 bytes (AES 128 block size).
 *
 * \param[in]  pInput Pointer to the location of the input message.
 *
 * \param[in]  inputLen Input message length in bytes.
 *
 * \param[in]  pKey Pointer to the location of the 128-bit key.
 *
 * \param[out]  pOutput Pointer to the location to store the ciphered output.
 *
 * \pre All Input/Output pointers must refer to a memory address aligned to 4 bytes!
 *
 ********************************************************************************** */
static int SecLib_AES_128_cipher(
    const uint8_t *pInput, uint32_t inputLen, const uint8_t *pKey, uint8_t *pOutput, bool cipherNdecipher)
{
    status_t      st;
    aes_context_t ctx;
    SECLIB_MUTEX_LOCK();
    st = SSS_aes_operation(&ctx, pInput, inputLen, NULL, pKey, AES_128_KEY_BITS, pOutput, cipherNdecipher,
                           kAlgorithm_SSS_AES_ECB);
    SECLIB_MUTEX_UNLOCK();

    return st;
}

/*! *********************************************************************************
 * \brief  This function performs AES-128 encryption on a single 16-byte block.
 *
 * \param[in]  pInput Pointer to the location of the 16-byte plain text block.
 *
 * \param[in]  pKey Pointer to the location of the 128-bit key.
 *
 * \param[out]  pOutput Pointer to the location to store the 16-byte ciphered output.
 *
 * \pre All Input/Output pointers must refer to a memory address aligned to 4 bytes!
 *
 ********************************************************************************** */
secResultType_t SecLib_AES_128_Encrypt(const uint8_t *pInput, const uint8_t *pKey, uint8_t *pOutput)
{
    secResultType_t result;
    int             st = 0;
    do
    {
        /* Validate input parameters */
        if ((NULL == pInput) || (NULL == pKey) || (NULL == pOutput))
        {
            result = gSecBadArgument_c;
            break;
        }

        st = SecLib_AES_128_cipher(pInput, AES_BLOCK_SIZE, pKey, pOutput, true);
        if (st != kStatus_Success)
        {
            result = gSecError_c;
            break;
        }
        result = gSecSuccess_c;
    } while (false);

    return result;
}

/*! *********************************************************************************
 * \brief  This function performs AES-128 decryption on a singlr 16-byte block.
 *
 * \param[in]  pInput Pointer to the location of the 16-byte plain text block.
 *
 * \param[in]  pKey Pointer to the location of the 128-bit key.
 *
 * \param[out]  pOutput Pointer to the location to store the 16-byte ciphered output.
 *
 * \pre All Input/Output pointers must refer to a memory address aligned to 4 bytes!
 *
 ********************************************************************************** */
secResultType_t SecLib_AES_128_Decrypt(const uint8_t *pInput, const uint8_t *pKey, uint8_t *pOutput)
{
    secResultType_t result;
    int             st = 0;
    do
    {
        /* Validate input parameters */
        if ((NULL == pInput) || (NULL == pKey) || (NULL == pOutput))
        {
            result = gSecBadArgument_c;
            break;
        }

        st = SecLib_AES_128_cipher(pInput, AES_BLOCK_SIZE, pKey, pOutput, false);
        if (st != kStatus_Success)
        {
            result = gSecError_c;
            break;
        }
        result = gSecSuccess_c;
    } while (false);

    return result;
}

/*! *********************************************************************************
 * \brief  This function performs AES-128-ECB encryption on a message block.
 *
 * \param[in]  pInput Pointer to the location of the input message.
 *
 * \param[in]  inputLen Input message length in bytes - must be a multiple of AES_BLOCK_SIZE
 *
 * \param[in]  pKey Pointer to the location of the 128-bit key.
 *
 * \param[out]  pOutput Pointer to the location to store the encrypted output.
 *
 * \return : gSecSuccess_c if no error,
 *           gSecBadArgument_c in case of bad arguments,
 *           gSecError_c in case of internal error.
 *
 ********************************************************************************** */
secResultType_t SecLib_AES_128_ECB_Encrypt(const uint8_t *pInput,
                                           uint32_t       inputLen,
                                           const uint8_t *pKey,
                                           uint8_t       *pOutput)
{
    secResultType_t res;
    do
    {
        status_t st;
        /* Validate input parameters: check for NULL pointers, zero length, and proper block alignment */
        if ((pInput == NULL) || (pKey == NULL) || (pOutput == NULL) || (inputLen == 0U) ||
            ((inputLen % AES_BLOCK_SIZE) != 0U))
        {
            RAISE_ERROR(res, gSecBadArgument_c);
        }
        /* Perform AES-128 ECB encryption using the cipher function with encrypt flag set to true */
        st = SecLib_AES_128_cipher(pInput, inputLen, pKey, pOutput, true);
        if (st != kStatus_Success)
        {
            RAISE_ERROR(res, gSecError_c);
        }
        res = gSecSuccess_c;

    } while (false);
    return res;
}

/*! *********************************************************************************
 * \brief  This function performs AES-128-ECB decryption on a message block.
 *
 * \param[in]  pInput Pointer to the location of the input message.
 *
 * \param[in]  inputLen Input message length in bytes - must be a multiple of AES_BLOCK_SIZE
 *
 * \param[in]  pKey Pointer to the location of the 128-bit key.
 *
 * \param[out]  pOutput Pointer to the location to store the decrypted output.
 *
 * \return : gSecSuccess_c if no error,
 *           gSecBadArgument_c in case of bad arguments,
 *           gSecError_c in case of internal error.
 *
 ********************************************************************************** */
secResultType_t SecLib_AES_128_ECB_Decrypt(const uint8_t *pInput,
                                           uint32_t       inputLen,
                                           const uint8_t *pKey,
                                           uint8_t       *pOutput)
{
    secResultType_t res;
    do
    {
        status_t st;
        /* Validate input parameters: check for NULL pointers, zero length, and proper block alignment */
        if ((pInput == NULL) || (pKey == NULL) || (pOutput == NULL) || (inputLen == 0U) ||
            ((inputLen % AES_BLOCK_SIZE) != 0U))
        {
            RAISE_ERROR(res, gSecBadArgument_c);
        }
        /* Perform AES-128 ECB decryption using the cipher function with decrypt flag set to false */
        st = SecLib_AES_128_cipher(pInput, inputLen, pKey, pOutput, false);
        if (st != kStatus_Success)
        {
            RAISE_ERROR(res, gSecError_c);
        }
        res = gSecSuccess_c;

    } while (false);
    return res;
}

/*! *********************************************************************************
 * \brief  This function performs AES-128-CBC encryption on a message block.
 *
 *
 * \param[in]  pInput Pointer to the location of the input message.
 *
 * \param[in]  inputLen Input message length in bytes - must be a multiple of AES_BLOCK_SIZE
 *
 * \param[in, out]  pInitVector Pointer to the location of the 128-bit initialization vector.
 *                 On exit the IV content is updated with ciphered output to be injected as next block IV.
 *                 Because IV is modifiable, it cannot be RO (const).
 *
 * \param[in]  pKey Pointer to the location of the 128-bit key.
 *
 * \param[out]  pOutput Pointer to the location to store the ciphered output.
 *
 * \return : gSecSuccess_c if no error,
 *           gSecBadArgument_c in case of bad arguments,
 *           gSecError_c in case of internal error.
 *
 ********************************************************************************** */
secResultType_t SecLib_AES_128_CBC_Encrypt(
    const uint8_t *pInput, uint32_t inputLen, uint8_t *pInitVector, const uint8_t *pKey, uint8_t *pOutput)
{
    secResultType_t ret;

    do
    {
        status_t      st;
        aes_context_t ctx;
        if ((pInput == NULL) || (pInitVector == NULL) || (pKey == NULL) || (pOutput == NULL) ||
            /* If the input length is not a non zero multiple of AES 128 block size,  return */
            (inputLen < AES_BLOCK_SIZE) || (AES_PARTIAL_BLOCK_BYTES(inputLen) != 0U))
        {
            ret = gSecBadArgument_c;
            break;
        }

        SECLIB_MUTEX_LOCK();

        st = SSS_aes_operation(&ctx, pInput, inputLen, pInitVector, pKey, AES_128_KEY_BITS, pOutput, true,
                               kAlgorithm_SSS_AES_CBC);
        SECLIB_MUTEX_UNLOCK();

        if (st != kStatus_Success)
        {
            ret = gSecError_c;
            break;
        }
        /* Update IV with last ciphered block to be injected at next call */
        /* Note that inputLen is greater than or equal to AES_BLOCK_SIZE, otherwise would have exited
           with gSecBadArgument_c, so difference cannot be negative */
        FLib_MemCpy(pInitVector, &pOutput[inputLen - AES_BLOCK_SIZE], AES_BLOCK_SIZE);

        ret = gSecSuccess_c;
    } while (false);

    return ret;
}

/*! *********************************************************************************
 * \brief  This function performs AES-128-CBC decryption on a message block.
 *
 * \param[in]  pInput Pointer to the location of the input ciphered message.
 *
 * \param[in]  inputLen Input message length in bytes - must be a multiple of AES_BLOCK_SIZE.
 *
 * \param[in, out]  pInitVector Pointer to the location of the 128-bit initialization vector.
 *                 On exit the IV content is updated with ciphered output to be injected as next block IV.
 *                 Because IV is modifiable, it cannot be RO (const).
 *
 * \param[in]  pKey Pointer to the location of the 128-bit key.
 *
 * \param[out]  pOutput Pointer to the location to store the plain text output.
 *
 * \return : gSecSuccess_c if no error,
 *           gSecBadArgument_c in case of bad arguments,
 *           gSecError_c in case of internal error.
 *
 ********************************************************************************** */
secResultType_t SecLib_AES_128_CBC_Decrypt(
    const uint8_t *pInput, uint32_t inputLen, uint8_t *pInitVector, const uint8_t *pKey, uint8_t *pOutput)
{
    secResultType_t ret;
    do
    {
        status_t      st;
        aes_context_t ctx;
        if ((pInput == NULL) || (pInitVector == NULL) || (pKey == NULL) || (pOutput == NULL) ||
            /* If the input length is not a non zero multiple of AES 128 block size,  return */
            (inputLen < AES_BLOCK_SIZE) || (AES_PARTIAL_BLOCK_BYTES(inputLen) != 0U))
        {
            RAISE_ERROR(ret, gSecBadArgument_c);
        }

        SECLIB_MUTEX_LOCK();
        st = SSS_aes_operation(&ctx, pInput, inputLen, pInitVector, pKey, AES_128_KEY_BITS, pOutput, false,
                               kAlgorithm_SSS_AES_CBC);
        SECLIB_MUTEX_UNLOCK();

        if (st != kStatus_Success)
        {
            RAISE_ERROR(ret, gSecError_c);
        }
        /* Update IV with last ciphered block to be injected at next call */
        /* Note that inputLen is greater than or equal to AES_BLOCK_SIZE, otherwise would have exited
           with gSecBadArgument_c, so difference cannot be negative */
        FLib_MemCpy(pInitVector, &pInput[inputLen - AES_BLOCK_SIZE], AES_BLOCK_SIZE);

        ret = gSecSuccess_c;

    } while (false);
    return ret;
}

/*! *********************************************************************************
 * \brief  This function performs AES-128-CBC encryption on a message block after
 *         padding until AES block completion.
 *
 * Padding scheme is ISO/IEC 7816-4: one 80h byte (1 bit), followed by as many 00h as
 * required to fill a 128 bit block. Note that if the message length is a multiple of
 * AES block size already, another block is appended to the original message.
 *
 * \param[in]  pInput Pointer to the location of the input message.
 *
 * \param[in]  inputLen Input message length in bytes - no specific constraint.
 *
 *  IMPORTANT: User must make sure output buffer has at least inputLen + 16 bytes size.
 *  This constraint does not apply to input buffer (any longer).
 *
 * \param[in, out]  pInitVector Pointer to the location of the 128-bit initialization vector.
 *                 On exit the IV content is updated with ciphered output to be injected as next block IV.
 *                 Because it is modifiable it cannot be RO (const).
 *
 * \param[in]  pKey Pointer to the location of the 128-bit key.
 *
 * \param[out]  pOutput Pointer to the location to store the ciphered output.
 *
 * \return size of output message after padding is appended.
 *
 ********************************************************************************** */
uint32_t AES_128_CBC_Encrypt_And_Pad(
    uint8_t *pInput, uint32_t inputLen, uint8_t *pInitVector, const uint8_t *pKey, uint8_t *pOutput)
{
    uint32_t roundedLen = 0u;

    do
    {
        uint8_t last_blk_msg_sz;
        uint8_t last_block[AES_BLOCK_SIZE]; /* Buffer used to generate last block containing padding */
        /* compute new length */
        roundedLen      = AES_WHOLE_BLOCK_BYTES(inputLen);
        last_blk_msg_sz = (uint8_t)(AES_PARTIAL_BLOCK_BYTES(inputLen));
        /* Perform AES-CBC operation on whole AES blocks */
        if (SecLib_AES_128_CBC_Encrypt(pInput, roundedLen, pInitVector, pKey, pOutput) != gSecSuccess_c)
        {
            roundedLen = 0u;
            break;
        }
        pInput += roundedLen;
        pOutput += roundedLen;
        /* There may be a remainder modulus 16 : copy it to last_block on stack */
        /* then add padding so as to fill the last_block array */
        if (SecLib_Padding(pInput, last_block, last_blk_msg_sz) == 0u)
        {
            roundedLen = 0u;
            break;
        }
        if (SecLib_AES_128_CBC_Encrypt(last_block, AES_BLOCK_SIZE, pInitVector, pKey, pOutput) != gSecSuccess_c)
        {
            roundedLen = 0u;
            break;
        }
        roundedLen += AES_BLOCK_SIZE;
    } while (false);

    return roundedLen;
}

/*! *********************************************************************************
 * \brief  This function performs AES_128_CBC_Decrypt_And_Depad decryption on a message.
 *
 * \param[in]  pInput Pointer to the location of the input ciphered message.
 *
 * \param[in]  inputLen Input message length in bytes must be a multiple of AES block size
 *
 * \param[in]  pInitVector Pointer to the location of the 128-bit initialization vector.
 *
 * \param[in]  pKey Pointer to the location of the 128-bit key.
 *
 * \param[out] pOutput Pointer to the location to store the plain text output.
 *
 * \return size of output buffer (after depadding the 0x80 [0x00 .. ]. padding sequence)
 *
 ********************************************************************************** */
uint32_t AES_128_CBC_Decrypt_And_Depad(
    const uint8_t *pInput, uint32_t inputLen, uint8_t *pInitVector, const uint8_t *pKey, uint8_t *pOutput)
{
    uint32_t newLen = 0uL;

    if (inputLen > 0u)
    {
        if (AES_128_CBC_Decrypt(pInput, inputLen, pInitVector, pKey, pOutput) == gSecSuccess_c)
        {
            uint8_t padding_len;
            /* If we are here inputLen is a non 0 multiple of AES_BLOCK_SIZE, otherwise AES_128_CBC_Decrypt would have
            returned an error.
            Yet the test below is to prevent a false MISRA error detection.
            */
            if ((inputLen >= AES_BLOCK_SIZE) && (AES_PARTIAL_BLOCK_BYTES(inputLen) == 0u))
            {
                uint8_t *p_last_block = &pOutput[inputLen - AES_BLOCK_SIZE];
                padding_len           = SecLib_DePadding(p_last_block);
                if ((padding_len > 0u) && (padding_len <= AES_BLOCK_SIZE))
                {
                    /* Safe: inputLen is a multiple of AES_BLOCK_SIZE and >= AES_BLOCK_SIZE,
                    padding_len is in [1..AES_BLOCK_SIZE], so subtraction cannot underflow */
                    newLen = inputLen - (uint32_t)padding_len;
                }
            }
        }
    }
    /* coverity [return_overflow:FALSE] see above */
    return newLen;
}

/*! *********************************************************************************
 * \brief  This function performs AES-128-CTR encryption on a message block.
 *         This function only accepts input lengths which are multiple
 *         of 16 bytes (AES 128 block size).
 *
 * \param[in]  pInput Pointer to the location of the input message.
 *
 * \param[in]  inputLen Input message length in bytes.
 *
 * \param[in]  pCounter Pointer to the location of the 128-bit counter.
 *
 * \param[in]  pKey Pointer to the location of the 128-bit key.
 *
 * \param[out]  pOutput Pointer to the location to store the ciphered output.
 *
 ********************************************************************************** */
secResultType_t SecLib_AES_128_CTR(
    const uint8_t *pInput, uint32_t inputLen, uint8_t *pCounter, const uint8_t *pKey, uint8_t *pOutput)
{
    secResultType_t ret;

    do
    {
        int           st;
        aes_context_t ctx;

        /* Validate input parameters */
        if ((pInput == NULL) || (pOutput == NULL) || (pKey == NULL) || (pCounter == NULL) || (inputLen == 0UL))
        {
            RAISE_ERROR(ret, gSecBadArgument_c);
        }

        SECLIB_MUTEX_LOCK();

        /* Perform AES-128-CTR encryption operation */
        /* The length of the input does not need to be a multiple of AES 128 block size */
        st = SSS_aes128_CTR_operation(&ctx, pInput, inputLen, pCounter, pKey, pOutput, true);
        SECLIB_MUTEX_UNLOCK();

        if (st != kStatus_Success)
        {
            RAISE_ERROR(ret, gSecError_c);
        }

        ret = gSecSuccess_c;

    } while (false);
    return ret;
}

/*! *********************************************************************************
 * \brief  This function calculates XOR of individual byte pairs in two uint8_t arrays.
 *         pDst[i] := pDst[i] ^ pSrc[i] for i=0 to n-1
 *
 * \param[in]  pDst First byte array operand for XOR and destination byte array
 *
 * \param[in]  pSrc Second byte array operand for XOR
 *
 * \param[in]  n  Length of the byte array which will be XORed
 *
 ********************************************************************************** */
void SecLib_XorN(uint8_t *pDst, const uint8_t *pSrc, uint8_t n)
{
    while (n != 0U)
    {
        *pDst = *pDst ^ *pSrc;
        pDst  = pDst + 1;
        pSrc  = pSrc + 1;
        n--;
    }
}

/*! *********************************************************************************
 * \brief  This function performs AES-128-CMAC on a message block.
 *
 * \param[in]  pInput Pointer to the location of the input message.
 *
 * \param[in]  inputLen Length of the input message in bytes. The input data must be provided MSB first.
 *
 * \param[in]  pKey Pointer to the location of the 128-bit key. The key must be provided MSB first.
 *
 * \param[out]  pOutput Pointer to the location to store the 16-byte authentication code. The code will be generated MSB
 *first.
 *
 * \remarks This is public open source code! Terms of use must be checked before use!
 *
 ********************************************************************************** */
secResultType_t SecLib_AES_128_CMAC(const uint8_t *pInput,
                                    const uint32_t inputLen,
                                    const uint8_t *pKey,
                                    uint8_t       *pOutput)
{
    secResultType_t ret;
    do
    {
        status_t           st;
        cmac_aes_context_t cmac_ctx;
        if ((pInput == NULL) || (pKey == NULL) || (pOutput == NULL))
        {
            RAISE_ERROR(ret, gSecBadArgument_c);
        }

        /* Perform AES-128-CMAC operation with mutex protection */
        SECLIB_MUTEX_LOCK();
        st = SSS_aes_cmac(&cmac_ctx, pKey, AES_128_KEY_BITS, pInput, inputLen, pOutput);
        SECLIB_MUTEX_UNLOCK();

        if (st != kStatus_Success)
        {
            RAISE_ERROR(ret, gSecError_c);
        }

        /* Operation completed successfully */
        ret = gSecSuccess_c;
    } while (false);
    return ret;
}

#if defined(ELE_FEATURE_MAC_MULTIPART) && (ELE_FEATURE_MAC_MULTIPART != 0)
static secResultType_t SecLib_ProcessCmacBlock(cmac_aes_context_t *cmac_ctx,
                                               const uint8_t     **ppInput,
                                               uint32_t           *inputLen,
                                               uint8_t            *reversedBlock)
{
    secResultType_t ret;
    uint32_t        currentCmacInputBlkLen = 0;

    /* Determine the size of the current block to process */
    if (*inputLen < AES_128_BLOCK_SIZE)
    {
        currentCmacInputBlkLen = *inputLen;
    }
    else
    {
        currentCmacInputBlkLen = AES_128_BLOCK_SIZE;
    }

    *ppInput -= currentCmacInputBlkLen;
    *inputLen -= currentCmacInputBlkLen;

    /* Copy the input block to the reversed CMAC input buffer */
    FLib_MemCpyReverseOrder(reversedBlock, *ppInput, currentCmacInputBlkLen);

    /* Update CMAC with the reversed block. The caller holds the SecLib mutex. */
    status_t st = SSS_aes_cmac_update(cmac_ctx, (const unsigned char *)reversedBlock, currentCmacInputBlkLen);

    if (st != kStatus_Success)
    {
        ret = gSecError_c;
    }
    else
    {
        ret = gSecSuccess_c;
    }

    return ret;
}

/*! *********************************************************************************
 * \brief  Performs AES-128-CMAC on a message block with LSB-first input using multipart operations.
 *
 * \param[in]  pInput        Pointer to the input data buffer (LSB-first format)
 * \param[in]  inputLen      Length of the input data in bytes
 * \param[in]  pKey          Pointer to the AES-128 key (16 bytes)
 * \param[out] pOutput       Pointer to the output buffer for the CMAC result
 * \param[in]  reversedBlock Pointer to a temporary buffer for block reversal operations
 *
 * \return secResultType_t   gSecSuccess_c if successful, gSecError_c otherwise
 *
 ********************************************************************************** */
static secResultType_t SecLib_AES_128_CMAC_LsbFirstInput_Multipart(
    const uint8_t *pInput, uint32_t inputLen, const uint8_t *pKey, uint8_t *pOutput, uint8_t *reversedBlock)
{
    secResultType_t     ret = gSecSuccess_c;
    status_t            st;
    cmac_aes_context_t  cmac_ctx  = {0};
    cmac_aes_context_t *pcmac_ctx = NULL;

    /* Every step of the multipart sequence (starts, init, update, finish, free) sends
     * ELE commands over the shared MU. Hold the SecLib mutex across the whole sequence
     * so that no other task can interleave its own ELE commands. */
    SECLIB_MUTEX_LOCK();
    do
    {
        /* Initialize context */
        st = SSS_aes_cmac_starts(&cmac_ctx, pKey, AES_128_KEY_BYTE_LEN);
        if (st != kStatus_Success)
        {
            RAISE_ERROR(ret, gSecError_c);
        }
        pcmac_ctx = &cmac_ctx;

        /* Initialize CMAC multipart operation */
        st = SSS_aes_cmac_init(pcmac_ctx);
        if (st != kStatus_Success)
        {
            RAISE_ERROR(ret, gSecError_c);
        }

        /* Walk the input buffer from the end to the start and reverse the blocks */
        pInput += inputLen;
        while (inputLen != 0U)
        {
            ret = SecLib_ProcessCmacBlock(pcmac_ctx, &pInput, &inputLen, reversedBlock);
            if (ret != gSecSuccess_c)
            {
                break;
            }
        }
        /* If we exited the while loop, skip the finish operation */
        if (ret != gSecSuccess_c)
        {
            break;
        }

        /* finish cmac */
        st = SSS_aes_cmac_finish(pcmac_ctx, pOutput);
        if (st != kStatus_Success)
        {
            RAISE_ERROR(ret, gSecError_c);
        }
        ret = gSecSuccess_c;
        /* free context */
    } while (false);

    if (pcmac_ctx != NULL)
    {
        SSS_aes_cmac_free(pcmac_ctx);
    }
    SECLIB_MUTEX_UNLOCK();

    return ret;
}

#else  /* ELE_FEATURE_MAC_MULTIPART */

/*! *********************************************************************************
 * \brief  Computes the AES-128-CMAC of a given input with LSB-first block order (single part)
 *
 * \param[in]  pInput       Pointer to the input buffer
 * \param[in]  inputLen     Length of the input buffer in bytes
 * \param[in]  pKey         Pointer to the 128-bit AES key
 * \param[out] pOutput      Pointer to the output buffer (16 bytes)
 * \param[in]  reversedBlock Pointer to a temporary buffer for block reversal (16 bytes)
 *
 * \return secResultType_t  Result of the operation (gSecSuccess_c on success)
 *
 ********************************************************************************** */
static secResultType_t SecLib_AES_128_CMAC_LsbFirstInput_SinglePart(
    const uint8_t *pInput, uint32_t inputLen, const uint8_t *pKey, uint8_t *pOutput, uint8_t *reversedBlock)
{
    secResultType_t ret;
    uint8_t        *reversedMsg = NULL;
    uint8_t        *p;
    uint32_t        cnt;

    do
    {
        /* Workaround to compensate for issue with CMAC partial update not working */
        /* Requires the allocation of a buffer the size of the input : normally called with 32 byte input */
        if (inputLen <= AES_128_BLOCK_SIZE)
        {
            reversedMsg = reversedBlock;
        }
        else
        {
            /* Round allocated size to the upper multiple of AES_128_BLOCK_SIZE */
            reversedMsg = (uint8_t *)MEM_BufferAlloc(((inputLen + 15U) >> 4) << 4);
            /* Some MEM_BufferAlloc implementations return a NULL pointer for a 0 length allocation */
            if (reversedMsg == NULL)
            {
                RAISE_ERROR(ret, gSecAllocError_c);
            }
        }

        p   = reversedMsg;
        cnt = inputLen;
        pInput += cnt;
        do
        {
            uint32_t currentCmacInputBlkLen = 0UL;
            if (cnt < AES_128_BLOCK_SIZE)
            {
                /* If this is the first and single block it is legal for it to have an input length of 0
                 * in which case nothing will be copied in the reversed CMAC input buffer. */
                currentCmacInputBlkLen = cnt;
            }
            else
            {
                currentCmacInputBlkLen = AES_128_BLOCK_SIZE;
            }
            pInput -= currentCmacInputBlkLen;
            /* Coverity [overflow_const:FALSE] : it is safe, currentCmacInputBlkLen is always <= cnt */
            cnt -= currentCmacInputBlkLen;
            /* Copy the input block to the reversed CMAC input buffer */
            FLib_MemCpyReverseOrder(p, pInput, currentCmacInputBlkLen);

            p += currentCmacInputBlkLen;
        } while (cnt != 0U);

        ret = SecLib_AES_128_CMAC(reversedMsg, inputLen, pKey, pOutput);
        /* CALL THIS AT THE END whther error was detected of not */
        if (inputLen > AES_128_BLOCK_SIZE)
        {
            /* reversedMsg was allocated */
            (void)MEM_BufferFree(reversedMsg);
        }
    } while (false);

    return ret;
}
#endif /* ELE_FEATURE_MAC_MULTIPART */

/*! *********************************************************************************
 * \brief  This function performs AES-128-CMAC on a message block accepting input data
 *         which is in LSB first format and computing the authentication code
 *         starting from the end of the data.
 *
 * \param[in]  pInput Pointer to the location of the input message.
 *
 * \param[in]  inputLen Length of the input message in bytes.
 *             The input data must be provided LSB first.
 *
 * \param[in]  pKey Pointer to the location of the 128-bit key.
 *              The key must be provided MSB first.
 *
 * \param[out]  pOutput Pointer to the location to store the 16-byte authentication code.
 *              The code will be generated MSB first.
 *
 ********************************************************************************** */
secResultType_t SecLib_AES_128_CMAC_LsbFirstInput(const uint8_t *pInput,
                                                  uint32_t       inputLen,
                                                  const uint8_t *pKey,
                                                  uint8_t       *pOutput)
{
    secResultType_t ret;
    do
    {
        uint8_t reversedBlock[AES_128_BLOCK_SIZE] = {0};

        if ((pInput == NULL) || (pKey == NULL) || (pOutput == NULL))
        {
            RAISE_ERROR(ret, gSecBadArgument_c);
        }

#if defined(ELE_FEATURE_MAC_MULTIPART) && (ELE_FEATURE_MAC_MULTIPART != 0)
        ret = SecLib_AES_128_CMAC_LsbFirstInput_Multipart(pInput, inputLen, pKey, pOutput, reversedBlock);
#else  /* ELE_FEATURE_MAC_MULTIPART */
        ret = SecLib_AES_128_CMAC_LsbFirstInput_SinglePart(pInput, inputLen, pKey, pOutput, reversedBlock);
#endif /* ELE_FEATURE_MAC_MULTIPART */
    } while (false);

    return ret;
}

/*! *********************************************************************************
 * \brief  This function performs AES 128 CMAC Pseudo-Random Function (AES-CMAC-PRF-128),
 *         according to rfc4615, on a message block.
 * \details The AES-CMAC-PRF-128 algorithm behaves similar to teh AES CMAC 128 algorithm
 *          but removes 128 bit key size restriction.
 * \param[in]  pInput Pointer to the location of the input message.
 * \param[in]  inputLen Length of the input message in bytes.
 * \param[in]  pVarKey Pointer to the location of the variable length key.
 * \param[in]  varKeyLen Length of the input key in bytes
 * \param[out]  pOutput Pointer to the location to store the 16-byte pseudo random variable.
 *
 ********************************************************************************** */
secResultType_t SecLib_AES_CMAC_PRF_128(
    const uint8_t *pInput, uint32_t inputLen, const uint8_t *pVarKey, uint32_t varKeyLen, uint8_t *pOutput)
{
    secResultType_t ret;

    do
    {
        int                st;
        cmac_aes_context_t cmac_ctx;

        /* Validate input parameters - ensure no NULL pointers are passed */
        if ((pInput == NULL) || (pVarKey == NULL) || (pOutput == NULL))
        {
            RAISE_ERROR(ret, gSecBadArgument_c);
        }
        if (varKeyLen == 0u)
        {
            /* NIST SP 800‑38B and RFC 4493 allow empty message input.
             * RFC 4615 could mathematically accepts variable-length to be 0, nonetheless it is strongly discouraged
             * and ought to be rejected because of the lack of entropy. Using it could let the PRF be predictable
             * */
            RAISE_ERROR(ret, gSecBadArgument_c);
        }

        SECLIB_MUTEX_LOCK();

        /* Perform AES-CMAC-PRF-128 operation using the SSS library */
        st = SSS_aes_cmac_prf_128(&cmac_ctx, pVarKey, varKeyLen, pInput, inputLen, pOutput);

        /* Release mutex lock after operation completes */
        SECLIB_MUTEX_UNLOCK();

        if (st != kStatus_Success)
        {
            RAISE_ERROR(ret, gSecError_c);
        }

        /* Operation completed successfully */
        ret = gSecSuccess_c;
    } while (false);
    return ret;
}

/*! *********************************************************************************
 * \brief  This function performs AES-128-CCM on a message block.
 *
 * \param[in]  pInput       Pointer to the location of the input message (plaintext or ciphertext).
 * \param[in]  inputLen     Length of the input plaintext in bytes when encrypting.
 *                          Length of the input ciphertext without the MAC length when decrypting.
 * \param[in]  pAuthData    Pointer to the additional authentication data.
 * \param[in]  authDataLen  Length of additional authentication data.
 * \param[in]  pNonce       Pointer to the Nonce.
 * \param[in]  nonceSize    The size of the nonce (7-13).
 * \param[in]  pKey         Pointer to the location of the 128-bit key.
 * \param[out]  pOutput     Pointer to the location to store the plaintext data when decrypting.
 *                          Pointer to the location to store the ciphertext data when encrypting.
 * \param[out]  pCbcMac     Pointer to the location to store the Message Authentication Code (MAC) when encrypting.
 *                          Pointer to the location where the received MAC can be found when decrypting.
 * \param[out]  macSize     The size of the MAC.
 * \param[out]  flags       Select encrypt/decrypt operations (gSecLib_CCM_Encrypt_c, gSecLib_CCM_Decrypt_c)
 *
 * \return 0 if encryption/decryption was successful; otherwise, error code for failed encryption/decryption
 *
 * \remarks At decryption, MIC fail is also signaled by returning a non-zero value.
 *
 ********************************************************************************** */
secResultType_t SecLib_AES_128_CCM(const uint8_t *pInput,
                                   uint16_t       inputLen,
                                   const uint8_t *pAuthData,
                                   uint16_t       authDataLen,
                                   const uint8_t *pNonce,
                                   uint8_t        nonceSize,
                                   const uint8_t *pKey,
                                   uint8_t       *pOutput,
                                   uint8_t       *pCbcMac,
                                   uint8_t        macSize,
                                   uint32_t       flags)
{
    secResultType_t    ret = gSecError_c;
    sss_ccm_context_t  ccm_ctx;
    sss_ccm_context_t *pccm_ctx = NULL;

    /* Initialize CCM context to zero */
    FLib_MemSet(&ccm_ctx, 0, sizeof(sss_ccm_context_t));

    SECLIB_MUTEX_LOCK();
    do
    {
        int32_t status;

        /* Validate input parameters - all pointers must be non-NULL */
        if ((pInput == NULL) || (pAuthData == NULL) || (pNonce == NULL) || (pOutput == NULL) || (pKey == NULL) ||
            (pCbcMac == NULL))
        {
            RAISE_ERROR(ret, gSecBadArgument_c);
        }
        /* Key setup, the CCM operation and the key release all send ELE commands over the
         * shared MU, so the SecLib mutex covers all of them. */
        /* Set the 128-bit AES key in the CCM context */
        status = SSS_ccm_setkey(&ccm_ctx, pKey, 128);
        if (status != kStatus_Success)
        {
            break;
        }
        pccm_ctx = &ccm_ctx;
        /* Perform decryption or encryption based on flags */
        if ((flags & gSecLib_CCM_Decrypt_c) != 0U)
        {
            /* Decrypt and authenticate the input data */
            status = SSS_ccm_auth_decrypt(&ccm_ctx, inputLen, pNonce, nonceSize, pAuthData, authDataLen, pInput,
                                          pOutput, pCbcMac, macSize);
        }
        else
        {
            /* Encrypt the input data and generate authentication tag */
            status = SSS_ccm_encrypt_and_tag(&ccm_ctx, inputLen, pNonce, nonceSize, pAuthData, authDataLen, pInput,
                                             pOutput, pCbcMac, macSize);
        }

        if (status != kStatus_Success)
        {
            break;
        }

        /* Operation completed successfully */
        ret = gSecSuccess_c;
    } while (false);

    /* Free CCM context resources pccm_ctx is only set if SSS_ccm_setkey was successful */
    if (pccm_ctx != NULL)
    {
        SSS_ccm_free(pccm_ctx);
    }
    SECLIB_MUTEX_UNLOCK();

    return ret;
}

/*! *********************************************************************************
 * \brief  This function allocates a memory buffer for a SHA256 context structure
 *
 * \return    Address of the SHA256 context buffer
 *            Deallocate using SHA256_FreeCtx()
 *
 ********************************************************************************** */
void *SecLib_SHA256_AllocCtx(void)
{
    void *p_ctx = MEM_BufferAlloc(sizeof(sss_sha256_context_t));

    return p_ctx;
}

/*! *********************************************************************************
 * \brief  This function deallocates the memory buffer for the SHA256 context structure
 *
 * \param [in]    pContext    Address of the SHA256 context buffer
 *
 ********************************************************************************** */
void SecLib_SHA256_FreeCtx(void *pContext)
{
    (void)MEM_BufferFree(pContext);
}
/*! *********************************************************************************
 * \brief  This function clones SHA256 context.
 *         Make sure the size of the allocated destination context buffer is appropriate.
 *
 * \param [in]    pDestCtx    Address of the destination SHA256 context
 * \param [in]    pSourceCtx  Address of the source SHA256 context
 *
 ********************************************************************************** */
void SecLib_SHA256_CloneCtx(void *pDestCtx, void *pSourceCtx)
{
    SSS_sha256_clone(pDestCtx, pSourceCtx);
}

/*! *********************************************************************************
 * \brief  This function initializes the SHA256 context data
 *
 * \param [in]    pContext    Pointer to the SHA256 context data
 *                            Allocated using SHA256_AllocCtx()
 *
 ********************************************************************************** */
secResultType_t SecLib_SHA256_Init(void *pContext)
{
    secResultType_t st;
    if (pContext != NULL)
    {
        status_t              result;
        sss_sha256_context_t *pSha256Ctx = (sss_sha256_context_t *)pContext;

        SECLIB_MUTEX_LOCK();

        SSS_sha256_init(pSha256Ctx);

        /* Start the SHA256 operation */
        result = SSS_sha256_starts_ret(pSha256Ctx, false);
        st     = (result != kStatus_Success) ? gSecError_c : gSecSuccess_c;

        SECLIB_MUTEX_UNLOCK();
    }
    else
    {
        /* Invalid context pointer provided */
        st = gSecBadArgument_c;
    }
    return st;
}

/*! *********************************************************************************
 * \brief  This function performs SHA256 on multiple bytes and updates the context data
 *
 * \param [in]    pContext    Pointer to the SHA256 context data
 *                            Allocated using SHA256_AllocCtx()
 * \param [in]    pData       Pointer to the input data
 * \param [in]    numBytes    Number of bytes to hash
 *
 ********************************************************************************** */
secResultType_t SecLib_SHA256_HashUpdate(void *pContext, const uint8_t *pData, uint32_t numBytes)
{
    secResultType_t st;

    do
    {
        status_t              result;
        sss_sha256_context_t *pSha256Ctx = (sss_sha256_context_t *)pContext;
        if (pContext == NULL)
        {
            st = gSecBadArgument_c;
            break;
        }

        SECLIB_MUTEX_LOCK();

        /* Update the SHA256 hash with the provided data */
        result = SSS_sha256_update_ret(pSha256Ctx, pData, numBytes);
        if (result != kStatus_Success)
        {
            st = gSecError_c;
            SECLIB_MUTEX_UNLOCK();
            break;
        }

        /* Operation completed successfully */
        st = gSecSuccess_c;
        SECLIB_MUTEX_UNLOCK();

    } while (false);
    return st;
}

/*! *********************************************************************************
 * \brief  This function performs SHA256 on the last bytes of data and updates the context data.
 *         The final hash value is stored at the provided output location.
 *
 * \param [in]       pContext    Pointer to the SHA256 context data
 *                               Allocated using SHA256_AllocCtx()
 * \param [in,out]   pOutput     Pointer to the output location
 *
 ********************************************************************************** */
secResultType_t SecLib_SHA256_HashFinish(void *pContext, uint8_t *pOutput)
{
    secResultType_t st;

    do
    {
        status_t              result;
        sss_sha256_context_t *pSha256Ctx = (sss_sha256_context_t *)pContext;
        if (pContext == NULL)
        {
            st = gSecBadArgument_c;
            break;
        }

        SECLIB_MUTEX_LOCK();

        /* Finalize the SHA256 hash and store result in output buffer */
        result = SSS_sha256_finish_ret(pSha256Ctx, pOutput);
        if (result != kStatus_Success)
        {
            st = gSecError_c;
        }
        else
        {
            st = gSecSuccess_c;
        }
        SECLIB_MUTEX_UNLOCK();

        /* Free the SHA256 context */
        SSS_sha256_free(pSha256Ctx);

    } while (false);

    return st;
}

/*! *********************************************************************************
 * \brief  This function performs all SHA256 steps on multiple bytes: initialize,
 *         update, finish, and update context data.
 *         The final hash value is stored at the provided output location.
 *
 * \param [in]       pData       Pointer to the input data
 * \param [in]       numBytes    Number of bytes to hash
 * \param [in,out]   pOutput     Pointer to the output location
 *
 ********************************************************************************** */
secResultType_t SecLib_SHA256_Hash(const uint8_t *pData, uint32_t numBytes, uint8_t *pOutput)
{
    secResultType_t st;
    status_t        result;
    do
    {
        /* Validate input parameters */
        if ((pData == NULL) || (pOutput == NULL))
        {
            RAISE_ERROR(st, gSecBadArgument_c);
        }
        SECLIB_MUTEX_LOCK();

        /* Perform the complete SHA256 hash operation in one call */
        result = SSS_sha256_ret(pData, numBytes, pOutput, false);
        st     = (result != kStatus_Success) ? gSecError_c : gSecSuccess_c;

        SECLIB_MUTEX_UNLOCK();
    } while (false);
    return st;
}

/* HMAC_SHA256 is used by the Gen FSK AKE controller */

/*! *********************************************************************************
 * \brief  This function allocates a memory buffer for a HMAC SHA256 context structure
 *
 * \return    Address of the HMAC SHA256 context buffer
 *            Deallocate using HMAC_SHA256_FreeCtx()
 *
 ********************************************************************************** */
void *SecLib_HMAC_SHA256_AllocCtx(void)
{
    void *mdhmac_sha256Ctx = MEM_BufferAlloc(sizeof(sss_hmac_sha256_context_t));

    return mdhmac_sha256Ctx;
}

/*! *********************************************************************************
 * \brief  This function deallocates the memory buffer for the HMAC SHA256 context structure
 *
 * \param [in]    pContext    Address of the HMAC SHA256 context buffer
 *
 ********************************************************************************** */
void SecLib_HMAC_SHA256_FreeCtx(void *pContext)
{
    FLib_MemSet(pContext, 0, sizeof(sss_hmac_sha256_context_t));
    (void)MEM_BufferFree(pContext);
}

/*! *********************************************************************************
 * \brief  This function performs the initialization of the HMAC SHA256 context data
 *
 * \param [in]    pContext    Pointer to the HMAC SHA256 context data
 *                            Allocated using HMAC_SHA256_AllocCtx()
 * \param [in]    pKey        Pointer to the HMAC key
 * \param [in]    keyLen      Length of the HMAC key in bytes
 *
 ********************************************************************************** */
secResultType_t SecLib_HMAC_SHA256_Init(void *pContext, const uint8_t *pKey, uint32_t keyLen)
{
    secResultType_t st = gSecError_c;
    do
    {
        /* Validate input parameters */
        if ((pContext == NULL) || (pKey == NULL))
        {
            RAISE_ERROR(st, gSecBadArgument_c);
        }

        SECLIB_MUTEX_LOCK();

        /* Initialize HMAC SHA256 context with the provided key */
        if (SSS_md_hmac_sha256_starts((sss_hmac_sha256_context_t *)pContext, pKey, keyLen) == kStatus_Success)
        {
            st = gSecSuccess_c;
        }

        SECLIB_MUTEX_UNLOCK();
    } while (false);
    return st;
}

/*! *********************************************************************************
 * \brief  This function performs HMAC update with the input data.
 *
 * \param [in]    pContext    Pointer to the HMAC SHA256 context data
 *                            Allocated using HMAC_SHA256_AllocCtx()
 * \param [in]    pData       Pointer to the input data
 * \param [in]    numBytes    Number of bytes to hash
 *
 ********************************************************************************** */
secResultType_t SecLib_HMAC_SHA256_Update(void *pContext, const uint8_t *pData, uint32_t numBytes)
{
    secResultType_t st = gSecError_c;

    do
    {
        /* Validate input parameters */
        if ((pContext == NULL) || (pData == NULL))
        {
            RAISE_ERROR(st, gSecBadArgument_c);
        }

        SECLIB_MUTEX_LOCK();

        /* Update HMAC SHA256 context with the provided data */
        if (SSS_md_hmac_sha256_update((sss_hmac_sha256_context_t *)pContext, pData, numBytes) == kStatus_Success)
        {
            st = gSecSuccess_c;
        }

        SECLIB_MUTEX_UNLOCK();
    } while (false);
    return st;
}

/*! *********************************************************************************
 * \brief  This function finalizes the HMAC SHA256 computation and clears the context data.
 *         The final hash value is stored at the provided output location.
 *
 * \param [in]       pContext    Pointer to the HMAC SHA256 context data
 *                               Allocated using HMAC_SHA256_AllocCtx()
 * \param [in,out]   pOutput     Pointer to the output location
 *
 ********************************************************************************** */
secResultType_t SecLib_HMAC_SHA256_Finish(void *pContext, uint8_t *pOutput)
{
    secResultType_t st = gSecError_c;
    do
    {
        /* Validate input parameters */
        if ((pContext == NULL) || (pOutput == NULL))
        {
            RAISE_ERROR(st, gSecBadArgument_c);
        }

        SECLIB_MUTEX_LOCK();

        /* Finalize HMAC SHA256 computation and store result in output buffer */
        if (SSS_md_hmac_sha256_finish((sss_hmac_sha256_context_t *)pContext, pOutput) == kStatus_Success)
        {
            st = gSecSuccess_c;
        }
        SECLIB_MUTEX_UNLOCK();
    } while (false);

    return st;
}

/*! *********************************************************************************
 * \brief  This function performs all HMAC SHA256 steps on multiple bytes: initialize,
 *         update, finish, and update context data.
 *         The final HMAC value is stored at the provided output location.
 *
 * \param [in]       pKey        Pointer to the HMAC key
 * \param [in]       keyLen      Length of the HMAC key in bytes
 * \param [in]       pData       Pointer to the input data
 * \param [in]       numBytes    Number of bytes to perform HMAC on
 * \param [in,out]   pOutput     Pointer to the output location
 *
 ********************************************************************************** */
secResultType_t SecLib_HMAC_SHA256(
    const uint8_t *pKey, uint32_t keyLen, const uint8_t *pData, uint32_t numBytes, uint8_t *pOutput)
{
    secResultType_t st = gSecError_c;

    do
    {
        /* Validate input parameters */
        if ((pKey == NULL) || (pData == NULL) || (pOutput == NULL))
        {
            RAISE_ERROR(st, gSecBadArgument_c);
        }

        SECLIB_MUTEX_LOCK();
        sss_hmac_sha256_context_t hmac_ctx;
        /* Perform complete HMAC SHA256 operation in one call */
        if (SSS_md_hmac_sha256(&hmac_ctx, pKey, keyLen, pData, numBytes, pOutput) == kStatus_Success)
        {
            st = gSecSuccess_c;
        }
        SECLIB_MUTEX_UNLOCK();
    } while (false);

    return st;
}

/************************************************************************************
 * \brief Generates a new ECDH P256 Private/Public key pair
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
secResultType_t ECDH_P256_GenerateKeys(ecdhPublicKey_t *pOutPublicKey, ecdhPrivateKey_t *pOutPrivateKey)
{
    secResultType_t ret = gSecSuccess_c;
#if !(defined(gSecLibUseBleDebugKeys_d) && (gSecLibUseBleDebugKeys_d > 0))
    uint8_t *wrk_buf = NULL;

    SECLIB_MUTEX_LOCK();
    do
    {
        size_t wrk_buf_sz;
        if ((pOutPublicKey == NULL) || (pOutPrivateKey == NULL))
        {
            RAISE_ERROR(ret, gSecBadArgument_c);
        }
        if (pECPKeyPair != NULL)
        {
            /* Once the key oject gets destroyed context is not ready anymore */
            IsSecLibEcdhContextInit = false;
            /* need to release previous allocated key */
            (void)SSS_KEY_OBJ_FREE(&pECPKeyPair->OwnKey);
            FLib_MemSet(pECPKeyPair, 0, sizeof(sss_ecp256_context_t));
            pECPKeyPair = NULL;
        }

        wrk_buf_sz = sizeof(ecdhPublicKey_t); /* 2 * ECP256_COORDINATE_LEN */
        wrk_buf    = MEM_BufferAlloc(wrk_buf_sz);
        if (wrk_buf == NULL)
        {
            RAISE_ERROR(ret, gSecAllocError_c);
        }
        g_ECP_KeyPair.keyId = KEY_ID_BLE0;

        if (sss_ecdh_make_public_ecp256_key(&g_ECP_KeyPair, wrk_buf, wrk_buf_sz) != kStatus_Success)
        {
            RAISE_ERROR(ret, gSecError_c);
        }
        pECPKeyPair = &g_ECP_KeyPair;

        if (sss_sscp_key_store_export_key(&g_keyStore, &pECPKeyPair->OwnKey, ecdhKeyPairBlob, &ecdhKeyPairBlobSize,
                                          kSSS_blobType_ELKE_blob) != kStatus_SSS_Success)
        {
            RAISE_ERROR(ret, gSecError_c);
        }

        IsSecLibEcdhContextInit = true;

        /* pubKey returned by SSS in Big-Endian format: return it as Low Endian */
        ECP256_PointCopy_and_change_endianness(pOutPublicKey->raw, &wrk_buf[0]);
        /* From S200 A1 on, the private key is not passed in plain text so the pOutPrivateKey remains uninitialized */
        FLib_MemCpy(pOutPrivateKey->raw_8bit, &pECPKeyPair->PrivateKey, sizeof(ecdhPrivateKey_t));

    } while (false);
    SECLIB_MUTEX_UNLOCK();
    (void)MEM_BufferFree(wrk_buf);
#else  /* gSecLibUseBleDebugKeys_d */
    SECLIB_MUTEX_LOCK();
    do
    {
        if (pECPKeyPair != NULL)
        {
            break;
        }

        g_ECP_KeyPair.keyId = KEY_ID_BLE0;
        pECPKeyPair         = &g_ECP_KeyPair;

        if ((CRYPTO_InitHardware()) != kStatus_Success)
        {
            break;
        }

        if (sss_sscp_key_object_init(&pECPKeyPair->OwnKey, &g_keyStore) != kStatus_SSS_Success)
        {
            break;
        }

        if (sss_sscp_key_object_allocate_handle(&pECPKeyPair->OwnKey, KEY_ID_BLE0, kSSS_KeyPart_Pair,
                                                kSSS_CipherType_EC_NIST_P, 96u,
                                                mSecLibKeyPropCryptoAlgoAll_c) != kStatus_SSS_Success)
        {
            break;
        }

        if (sss_sscp_key_store_set_key(&g_keyStore, &pECPKeyPair->OwnKey, (const uint8_t *)&mBleDebugKeyPair, 96u, 256u,
                                       kSSS_KeyPart_Pair) != kStatus_SSS_Success)
        {
            break;
        }

        if (sss_sscp_key_store_export_key(&g_keyStore, &pECPKeyPair->OwnKey, ecdhKeyPairBlob, &ecdhKeyPairBlobSize,
                                          kSSS_blobType_ELKE_blob) != kStatus_SSS_Success)
        {
            RAISE_ERROR(ret, gSecError_c);
        }

        IsSecLibEcdhContextInit = true;
    } while (false);
    SECLIB_MUTEX_UNLOCK();

    /* The NCCL output is BE and BLE expected LE */
    ECP256_PointCopy_and_change_endianness((uint8_t *)pOutPublicKey, (const uint8_t *)&mBleDebugKeyPair.public_key);
    ECP256_coordinate_copy_and_change_endianness((uint8_t *)pOutPrivateKey,
                                                 (const uint8_t *)&mBleDebugKeyPair.private_key);
    (void)g_ECP_KeyPair;
#endif /* gSecLibUseBleDebugKeys_d */

    return ret;
}

/************************************************************************************
 * \brief Generates a public key from a scalar given as input
 *
 * This function performs the multiplication of the scalar by the EC P 256 G point.
 * The resulting point is the public key corresponding to the private key constituted by the scalar.
 * This calculation is also involved in the compute L stage in the SPAKE2+ where the W1 argument
 * plays the role of the private key argument after modular reduction.
 * S200 does not support scalar multiplication in hardware so this function uses software implementation.
 *
 * \return gSecEcp256Success_c or error
 *
 ************************************************************************************/
secEcp256Status_t ECP256_GeneratePublicKey(uint8_t       *pOutPublicKey,
                                           const uint8_t *pInPrivateKey,
                                           void          *pMultiplicationBuffer)
{
    secEcp256Status_t ret = gSecEcp256BadParameters_c;
    if ((pOutPublicKey != NULL) && (pInPrivateKey != NULL))
    {
#if !(defined gSecLibUseDspExtension_d && (gSecLibUseDspExtension_d != 0))
        if (pMultiplicationBuffer != NULL)
        {
            big_int256_t  privKey;
            ecp256Point_t out;
            FLib_MemCpyReverseOrder((uint8_t *)&privKey, pInPrivateKey, sizeof(big_int256_t));
            ret = ECP256_GeneratePublicKeySeg(&out.raw[0], (uint8_t *)&privKey, pMultiplicationBuffer);
            ECP256_PointCopy_and_change_endianness((uint8_t *)pOutPublicKey, &out.raw[0]);
        }
#else
        NOT_USED(pMultiplicationBuffer);
        ret = ECP256_GeneratePublicKeyUltraFast(pOutPublicKey, pInPrivateKey);
#endif
    }
    return ret;
}

/************************************************************************************
 * \brief Checks whether a public key is valid (point is on the curve).
 *
 * \return TRUE if valid, FALSE if not
 *
 ************************************************************************************/
bool_t ECP256_IsKeyValid(const ecp256Point_t *pKey)
{
    bool_t ret = false;

    if (ECP256_LePointValid(pKey))
    {
        ret = true;
    }

    return ret;
}

/************************************************************************************
 * \brief Generates a new ECDH P256 Private/Public key pair
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
secResultType_t ECDH_P256_GenerateKeysSeg(computeDhKeyParam_t *pDhKeyData)
{
    secResultType_t res = gSecBadArgument_c;
    if (pDhKeyData != NULL)
    {
        res = ECDH_P256_GenerateKeys(&pDhKeyData->outPoint, &pDhKeyData->privateKey);
    }
    return res;
}

/************************************************************************************
 * \brief Computes the Diffie-Hellman Key for an ECDH P256 key pair.
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
secResultType_t ECDH_P256_ComputeDhKey(const ecdhPrivateKey_t *pInPrivateKey,
                                       const ecdhPublicKey_t  *pInPeerPublicKey,
                                       ecdhDhKey_t            *pOutDhKey,
                                       const bool_t            keepBlobDhKey)

{
    secResultType_t ret     = gSecSuccess_c;
    uint8_t        *wrk_buf = NULL;
    SECLIB_MUTEX_LOCK();
    sss_ecdh_context_t ecdh_ctx = {0};

    ecdh_ctx.keepSharedSecret = keepBlobDhKey;
    do
    {
        ecdhPoint_t EcdhPubKey = {0U};
        size_t      wrk_buf_sz;

        if ((pInPrivateKey == NULL) || (pInPeerPublicKey == NULL) || (pOutDhKey == NULL))
        {
            ret = gSecBadArgument_c;
            break;
        }
        if (pECPKeyPair == NULL)
        {
            ret = gSecError_c;
            break;
        }
        if (!ECP256_LePointValid(pInPeerPublicKey))
        {
            ret = gSecInvalidPublicKey_c;
            break;
        }

        if (IsSecLibEcdhContextInit == false)
        {
            if ((sss_ecdh_init_key(pECPKeyPair)) != kStatus_Success)
            {
                break;
            }

            if (kStatus_SSS_Success != sss_sscp_key_store_import_key(&g_keyStore, &pECPKeyPair->OwnKey, ecdhKeyPairBlob,
                                                                     ecdhKeyPairBlobSize, 3U * ECP256_COORDINATE_BITLEN,
                                                                     kSSS_blobType_ELKE_blob))
            {
                break;
            }
            IsSecLibEcdhContextInit = true;
        }
        wrk_buf_sz = 3u * ECP256_COORDINATE_LEN;
        wrk_buf    = MEM_BufferAlloc(wrk_buf_sz);
        if (wrk_buf == NULL)
        {
            RAISE_ERROR(ret, gSecAllocError_c);
        }
        ecdh_ctx.ecdh_key_pair = pECPKeyPair;

        uint8_t *pubkey = &EcdhPubKey.raw[0];
        ECP256_PointCopy_and_change_endianness(pubkey, (const uint8_t *)&pInPeerPublicKey->raw[0]);

        FLib_MemCpy(&ecdh_ctx.Qp, &EcdhPubKey, sizeof(ecdhPoint_t));

        if (sss_ecdh_calc_secret(&ecdh_ctx, wrk_buf, wrk_buf_sz) != kStatus_Success)
        {
            RAISE_ERROR(ret, gSecError_c);
        }
        ECP256_PointCopy_and_change_endianness(pOutDhKey->raw, wrk_buf);

        (void)MEM_BufferFree(wrk_buf);
    } while (false);

    SECLIB_MUTEX_UNLOCK();

    if (ret == gSecSuccess_c)
    {
        /* Keep DHKey object for later use */
        if (ecdh_ctx.keepSharedSecret == true)
        {
            /* We store the sss_sscp_object_t structure as the DH Key :
             * this is assuming the structure is not larger than the DHKey (32 bytes) */
            FLib_MemCpy(pOutDhKey->raw, (void *)&ecdh_ctx.sharedSecret, sizeof(sss_sscp_object_t));
        }
    }
    return ret;
}

/************************************************************************************
 * \brief Computes the Diffie-Hellman Key for an ECDH P256 key pair.
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
secResultType_t ECDH_P256_ComputeDhKeySeg(computeDhKeyParam_t *pDhKeyData)
{
    secResultType_t res = gSecBadArgument_c;
    if (pDhKeyData != NULL)
    {
        res = ECDH_P256_ComputeDhKey(&pDhKeyData->privateKey, &pDhKeyData->peerPublicKey, &pDhKeyData->outPoint,
                                     pDhKeyData->keepInternalBlob);
    }
    return res;
}

/************************************************************************************
 * \brief Free any data allocated in the input structure.
 *
 * \param[in]  pDhKeyData Pointer to the structure holding information about the
 *                        multiplication
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
void ECDH_P256_FreeDhKeyDataSecure(computeDhKeyParam_t *pDhKeyData)
{
    /* turn into void* first to avoid MISRA 11.3 */
    void *pKeyData = &pDhKeyData->outPoint;
    /* Key release sends an ELE command over the shared MU */
    SECLIB_MUTEX_LOCK();
    (void)sss_sscp_key_object_free((sss_sscp_object_t *)pKeyData, kSSS_keyObjFree_KeysStoreDefragment);
    SECLIB_MUTEX_UNLOCK();
}

/************************************************************************************
 * \brief Function used to create the mac key and LTK using Bluetooth F5 algorithm.
 *        Higher security version all keys remain on security bus.
 *
 * \param  [out] pMacKey 128 bit MacKey output location (pointer)
 * \param  [out] pLtk    128 bit LTK output location (pointer)
 * \param  [in] pW       256 bit W (pointer) (DHKey) in the non secure version, but a pointer to
 *                       sss_sscp_object describing the DH Key in the secure version (28 bytes)
 * \param  [in] pN1      128 bit N1 (pointer) (Na)
 * \param  [in] pN2      128 bit N2 (pointer) (Nb)
 * \param  [in] a1at     8 bit A1 address type, 0 = Public, 1 = Random
 * \param  [in] pA1      48 bit A1 (pointer) (A)
 * \param  [in] a2at     8 bit A2 address type, 0 = Public, 1 = Random
 * \param  [in] pA2      48 bit A2 (pointer) (B)
 *
 * \retval gSecSuccess_c operation succeeded
 * \retval gSecError_c operation failed
 *
 ************************************************************************************/
secResultType_t SecLib_GenerateBluetoothF5KeysSecure(uint8_t       *pMacKey,
                                                     uint8_t       *pLtk,
                                                     const uint8_t *pW,
                                                     const uint8_t *pN1,
                                                     const uint8_t *pN2,
                                                     const uint8_t  a1at,
                                                     const uint8_t *pA1,
                                                     const uint8_t  a2at,
                                                     const uint8_t *pA2)
{
    secResultType_t result     = gSecError_c;
    const uint8_t   f5KeyId[4] = {0x62, 0x74, 0x6c, 0x65}; /*!< Big Endian, "btle" */
    uint8_t         f5CmacBuffer[1 + 4 + 16 + 16 + 7 + 7 +
                         2]; /* Counter[1] || keyId[4] || N1[16] || N2[16] || A1[7] || A2[7] || Length[2] = 53 */

    uint8_t f5CmacBuffer_Counter1[1 + 4 + 16 + 16 + 7 + 7 + 2]; /* Counter[1] || keyId[4] || N1[16] || N2[16] ||
                                                                       A1[7] || A2[7] || Length[2] = 53 */

    /*! Check for NULL output pointers and return with proper status if this is the case. */
    do
    {
        if ((NULL == pMacKey) || (NULL == pLtk) || (NULL == pW) || (NULL == pN1) || (NULL == pN2) || (NULL == pA1) ||
            (NULL == pA2))
        {
#if defined(gSmDebugEnabled_d) && (gSmDebugEnabled_d == 1U)
            SmDebug_Log(gSmDebugFileSmCrypto_c, __LINE__, smDebugLogTypeError_c, 0);
#endif /* gSmDebugEnabled_d */
            RAISE_ERROR(result, gSecBadArgument_c);
        }
        /*! Build the most significant part of the f5 input data to compute the MacKey */
        f5CmacBuffer[0] = 0; /* Counter = 0 */
        FLib_MemCpy(&f5CmacBuffer[1], (const uint8_t *)f5KeyId, 4);
        FLib_MemCpyReverseOrder(&f5CmacBuffer[5], (const uint8_t *)pN1, 16);
        FLib_MemCpyReverseOrder(&f5CmacBuffer[21], (const uint8_t *)pN2, 16);
        f5CmacBuffer[37] = 0x01U & a1at;
        FLib_MemCpyReverseOrder(&f5CmacBuffer[38], (const uint8_t *)pA1, 6);
        f5CmacBuffer[44] = 0x01U & a2at;
        FLib_MemCpyReverseOrder(&f5CmacBuffer[45], (const uint8_t *)pA2, 6);
        f5CmacBuffer[51] = 0x01; /* Length msB big endian = 0x01, Length = 256 */
        f5CmacBuffer[52] = 0x00; /* Length lsB big endian = 0x00, Length = 256 */

        /*! Build the least significant part of the f5 input data to compute the LTK.
         *  It is identical to the most significant part with the exception of the counter. */
        FLib_MemCpy(f5CmacBuffer_Counter1, f5CmacBuffer, 53u);
        f5CmacBuffer_Counter1[0] = 1; /* Counter = 1 */
        /* pW here is actually an sss_sscp_object */
        if (kStatus_SSS_Success !=
            ELKE_BLE_SM_F5_DeriveKeysSecure(pW, f5CmacBuffer, f5CmacBuffer_Counter1, pMacKey, pLtk))
        {
            RAISE_ERROR(result, gSecError_c);
        }
        result = gSecSuccess_c;
    } while (false);

    return result;
}

static void SecLib_BuildF5CmacBuffer(uint8_t       *pBuffer,
                                     uint8_t        counter,
                                     const uint8_t *pN1,
                                     const uint8_t *pN2,
                                     const uint8_t  a1at,
                                     const uint8_t *pA1,
                                     const uint8_t  a2at,
                                     const uint8_t *pA2)
{
    const uint8_t f5KeyId[4] = {0x62, 0x74, 0x6c, 0x65}; /*!< Big Endian, "btle" */

    pBuffer[0] = counter;
    FLib_MemCpy(&pBuffer[1], (const uint8_t *)f5KeyId, 4u);
    FLib_MemCpyReverseOrder(&pBuffer[5], (const uint8_t *)pN1, 16u);
    FLib_MemCpyReverseOrder(&pBuffer[21], (const uint8_t *)pN2, 16u);
    pBuffer[37] = 0x01U & a1at;
    FLib_MemCpyReverseOrder(&pBuffer[38], (const uint8_t *)pA1, 6u);
    pBuffer[44] = 0x01U & a2at;
    FLib_MemCpyReverseOrder(&pBuffer[45], (const uint8_t *)pA2, 6u);
    pBuffer[51] = 0x01; /* Length msB big endian = 0x01, Length = 256 */
    pBuffer[52] = 0x00; /* Length lsB big endian = 0x00, Length = 256 */
}

/************************************************************************************
 * \brief Function used to create the mac key and LTK using Bluetooth F5 algorithm.
 *        Less secure version not using secure bus.
 *
 * \param  [out] pMacKey 128 bit MacKey output location (pointer)
 * \param  [out] pLtk    128 bit LTK output location (pointer)
 * \param  [in] pW       256 bit W (pointer) (DHKey)
 * \param  [in] pN1      128 bit N1 (pointer) (Na)
 * \param  [in] pN2      128 bit N2 (pointer) (Nb)
 * \param  [in] a1at     8 bit A1 address type, 0 = Public, 1 = Random
 * \param  [in] pA1      48 bit A1 (pointer) (A)
 * \param  [in] a2at     8 bit A2 address type, 0 = Public, 1 = Random
 * \param  [in] pA2      48 bit A2 (pointer) (B)
 *
 * \retval gSecSuccess_c operation succeeded
 * \retval gSecError_c operation failed
 *
 ************************************************************************************/
secResultType_t SecLib_GenerateBluetoothF5Keys(uint8_t       *pMacKey,
                                               uint8_t       *pLtk,
                                               const uint8_t *pW,
                                               const uint8_t *pN1,
                                               const uint8_t *pN2,
                                               const uint8_t  a1at,
                                               const uint8_t *pA1,
                                               const uint8_t  a2at,
                                               const uint8_t *pA2)
{
    secResultType_t result = gSecError_c;
    uint8_t         f5CmacBuffer[1 + 4 + 16 + 16 + 7 + 7 + 2];
    /* Counter[1] || keyId[4] || N1[16] || N2[16] || A1[7] || A2[7] || Length[2] = 53 */

    uint8_t       f5T[16]    = {0};
    const uint8_t f5Salt[16] = {0x6C, 0x88, 0x83, 0x91, 0xAA, 0xF5, 0xA5, 0x38,
                                0x60, 0x37, 0x0B, 0xDB, 0x5A, 0x60, 0x83, 0xBE}; /*!< Big endian */

    do
    {
        uint8_t tempOut[16] = {0u};

        /*! Check for NULL output pointers and return with proper status if this is the case. */
        if ((NULL == pMacKey) || (NULL == pLtk) || (NULL == pW) || (NULL == pN1) || (NULL == pN2) || (NULL == pA1) ||
            (NULL == pA2))
        {
#if defined(gSmDebugEnabled_d) && (gSmDebugEnabled_d == 1U)
            SmDebug_Log(gSmDebugFileSmCrypto_c, __LINE__, smDebugLogTypeError_c, 0);
#endif /* gSmDebugEnabled_d */
            RAISE_ERROR(result, gSecBadArgument_c);
        }

        /*! Compute the f5 function key T using the predefined salt as key for AES-128-CMAC */
        result = SecLib_AES_128_CMAC_LsbFirstInput((const uint8_t *)pW, 32, (const uint8_t *)f5Salt, f5T);
        if (result != gSecSuccess_c)
        {
            break;
        }

        /*! Build the most significant part of the f5 input data to compute the MacKey */
        SecLib_BuildF5CmacBuffer(f5CmacBuffer, 0, pN1, pN2, a1at, pA1, a2at, pA2);

        /*! Compute the MacKey into the temporary buffer. */
        result = SecLib_AES_128_CMAC(f5CmacBuffer, sizeof(f5CmacBuffer), f5T, tempOut);
        if (result != gSecSuccess_c)
        {
            break;
        }

        /*! Copy the MacKey to the output location
         *  in reverse order. The CMAC result is generated MSB first. */
        FLib_MemCpyReverseOrder(pMacKey, (const uint8_t *)tempOut, 16u);

        /*! Build the least significant part of the f5 input data to compute the MacKey.
         *  It is identical to the most significant part with the exception of the counter. */
        f5CmacBuffer[0] = 1u; /* Counter = 1 */

        /*! Compute the LTK into the temporary buffer. */
        result = SecLib_AES_128_CMAC(f5CmacBuffer, sizeof(f5CmacBuffer), f5T, tempOut);
        if (result != gSecSuccess_c)
        {
            break;
        }
        /*! Copy the LTK to the output location
         *  in reverse order. The CMAC result is generated MSB first. */
        FLib_MemCpyReverseOrder(pLtk, (const uint8_t *)tempOut, 16u);

        result = gSecSuccess_c;

    } while (false);

    return result;
}

/************************************************************************************
 * \brief Function used to derive the Bluetooth SKD used in LL encryption.
 *        Only to be called for applications activating encrypted key blobs.
 *
 * \param  [in] pInSKD   pointer to the received SKD (16-byte array)
 * \param  [in] pLtkBlob pointer to the blob (40-byte array)
 * \param  [in] bOpenKey  if TRUE sends derived key to NBU
 * \param  [out] pOutSKD pointer to the resulted SKD (16-byte array)
 *
 * \retval gSecSuccess_c operation succeeded
 * \retval gSecError_c operation failed
 ************************************************************************************/
secResultType_t SecLib_DeriveBluetoothSKDSecure(const uint8_t *pInSKD,
                                                const uint8_t *pLtkBlob,
                                                bool_t         bOpenKey,
                                                uint8_t       *pOutSKD)
{
    secResultType_t       result     = gSecError_c;
    size_t                eskByteLen = 16U;
    size_t                keyBitLen  = 128U;
    sss_sscp_object_t     keyObjLTK;
    sss_sscp_object_t     keyObjSK;
    sss_sscp_derive_key_t ctxDeriveKey;
    uint8_t               aInSKD[16];
    bool                  bLTKObjectInitialized        = false;
    bool                  bSKObjectInitialized         = false;
    bool                  bDeriveKeyContextInitialized = false;

    SECLIB_MUTEX_LOCK();

    FLib_MemCpyReverseOrder(aInSKD, pInSKD, 16);
    do
    {
        if ((pInSKD == NULL) || (pLtkBlob == NULL) || (pOutSKD == NULL))
        {
            result = gSecBadArgument_c;
            break;
        }
        if ((CRYPTO_InitHardware()) != kStatus_Success)
        {
            break;
        }

        /* allocate LTK key object */
        if (sss_sscp_key_object_init(&keyObjLTK, &g_keyStore) != kStatus_SSS_Success)
        {
            break;
        }
        bLTKObjectInitialized = true;

        if (sss_sscp_key_object_allocate_handle(
                &keyObjLTK, ELE_S200_KEY_STORE_USER_ID_GENERIC, kSSS_KeyPart_Default, kSSS_CipherType_SYMMETRIC, 16u,
                kSSS_KeyProp_NoPlainRead | kSSS_KeyProp_NoPlainWrite | kSSS_KeyProp_CryptoAlgo_KDF) !=
            kStatus_SSS_Success)
        {
            break;
        }

        /* Allocate SK object */
        if (sss_sscp_key_object_init(&keyObjSK, &g_keyStore) != kStatus_SSS_Success)
        {
            break;
        }
        bSKObjectInitialized = true;

        if (sss_sscp_key_object_allocate_handle(
                &keyObjSK, ELE_S200_KEY_STORE_USER_ID_GENERIC, kSSS_KeyPart_Default, kSSS_CipherType_SYMMETRIC, 16u,
                kSSS_KeyProp_NoPlainRead | kSSS_KeyProp_NoPlainWrite) != kStatus_SSS_Success)
        {
            break;
        }

        /* import LTK blob into S200 */
        if (sss_sscp_key_store_import_key(&g_keyStore, &keyObjLTK, pLtkBlob, 40, keyBitLen, kSSS_blobType_ELKE_blob) !=
            kStatus_SSS_Success)
        {
            break;
        }

        /* compute encrypted sessionKey from LTK */
        if (sss_sscp_derive_key_context_init(&ctxDeriveKey, &g_sssSession, &keyObjLTK, kAlgorithm_SSS_AES_ECB,
                                             kMode_SSS_SymmetricKDF) != kStatus_SSS_Success)
        {
            break;
        }
        bDeriveKeyContextInitialized = true;

        if (sss_sscp_derive_key(&ctxDeriveKey, aInSKD, eskByteLen, &keyObjSK, 0U) != kStatus_SSS_Success)
        {
            break;
        }

        if (bOpenKey == TRUE)
        {
            sss_status_t ret;
            /* Generate random NBU_DKEY_SK and send it to NBU */
            PLATFORM_RemoteActiveReq();
            ret = sss_sscp_key_store_open_internal_key(&g_keyStore, kSSS_internalKey_NBU_DKEY_SK);
            PLATFORM_RemoteActiveRel();
            if (kStatus_SSS_Success != ret)
            {
                break;
            }
        }

        if (sss_sscp_key_store_export_key(&g_keyStore, &keyObjSK, pOutSKD, &eskByteLen, kSSS_blobType_NBU_ESK_blob) !=
            kStatus_SSS_Success)
        {
            break;
        }

        result = gSecSuccess_c;
    } while (false);

    /* de-allocate derive context and keys in S200 */
    if (bDeriveKeyContextInitialized == true)
    {
        (void)sss_sscp_derive_key_context_free(&ctxDeriveKey);
    }
    if (bLTKObjectInitialized == true)
    {
        (void)sss_sscp_key_object_free(&keyObjLTK, kSSS_keyObjFree_KeysStoreDefragment);
    }
    if (bSKObjectInitialized == true)
    {
        (void)sss_sscp_key_object_free(&keyObjSK, kSSS_keyObjFree_KeysStoreDefragment);
    }

    SECLIB_MUTEX_UNLOCK();
    return result;
}

/************************************************************************************
 * \brief Converts a plaintext symmetric key into a blob of blobType. Reverses key beforehand.
 *
 * \param[in]  pKey      Pointer to the key.
 *
 * \param[out] pBlob     Pointer to the blob (shall be allocated, 40 or 16, depending on blobType)
 *
 * \param[in]  blobType  Blob type.
 *                       1: kSSS_blobType_ELKE_blob     ELKE die unique blob,
 *                       2: kSSS_blobType_E2E_blob      Edge 2 Edge blob
 *                       3: kSSS_blobType_NBU_ESK_blob  NBU ESK blob
 *                       4: kSSS_blobType_NBU_EIRK_blob NBU EIRK blob
 *
 * Note that blob types above kSSS_blobType_NBU_EIRK_blob are unsupported.
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
secResultType_t SecLib_ObfuscateKeySecure(const uint8_t *pKey, uint8_t *pBlob, const uint8_t blobType)
{
    secResultType_t   result = gSecError_c;
    size_t            blobByteLen;
    sss_sscp_object_t keyObj;
    bool_t            keyInit = false;
    uint8_t           tempKey[16];

    FLib_MemCpyReverseOrder(tempKey, pKey, 16U);

    SECLIB_MUTEX_LOCK();
    do
    {
        if ((pKey == NULL) || (pBlob == NULL) || (blobType < kSSS_blobType_ELKE_blob) ||
            (blobType > kSSS_blobType_NBU_EIRK_blob))
        {
            RAISE_ERROR(result, gSecBadArgument_c);
        }

        blobByteLen = (blobType == kSSS_blobType_ELKE_blob) ? 40U : 16U;

        if ((CRYPTO_InitHardware()) != kStatus_Success)
        {
            break;
        }

        if (sss_sscp_key_object_init(&keyObj, &g_keyStore) != kStatus_SSS_Success)
        {
            break;
        }
        keyInit = true;

        if (sss_sscp_key_object_allocate_handle(&keyObj, ELE_S200_KEY_STORE_USER_ID_GENERIC, kSSS_KeyPart_Default,
                                                kSSS_CipherType_NONE, 16u,
                                                mSecLibKeyPropCryptoAlgoAll_c) != kStatus_SSS_Success)
        {
            break;
        }

        if (sss_sscp_key_store_set_key(&g_keyStore, &keyObj, (const uint8_t *)tempKey, 16u, 128u,
                                       kSSS_KeyPart_Default) != kStatus_SSS_Success)
        {
            break;
        }

        if (sss_sscp_key_store_export_key(&g_keyStore, &keyObj, pBlob, &blobByteLen, blobType) != kStatus_SSS_Success)
        {
            break;
        }

        result = gSecSuccess_c;
    } while (false);

    if (keyInit == true)
    {
        (void)sss_sscp_key_object_free(&keyObj, kSSS_keyObjFree_KeysStoreDefragment);
    }
    SECLIB_MUTEX_UNLOCK();
    return result;
}

/************************************************************************************
 * \brief Converts a blob of a symmetric key into the plaintext. Reverses key afterwards.
 *
 * \param[in]  pBlob    Pointer to the blob.
 *
 * \param[out] pKey     Pointer to the key.
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
secResultType_t SecLib_DeobfuscateKeySecure(const uint8_t *pBlob, uint8_t *pKey)
{
    secResultType_t   result    = gSecError_c;
    size_t            keyBitLen = 128U, keyByteLen = 16U;
    sss_sscp_object_t keyObj;
    bool_t            keyInit = false;
    uint8_t           tempKey[16];
    SECLIB_MUTEX_LOCK();
    do
    {
        if ((pKey == NULL) || (pBlob == NULL))
        {
            RAISE_ERROR(result, gSecBadArgument_c);
        }

        if ((CRYPTO_InitHardware()) != kStatus_Success)
        {
            break;
        }

        if (sss_sscp_key_object_init(&keyObj, &g_keyStore) != kStatus_SSS_Success)
        {
            break;
        }
        keyInit = true;

        if (sss_sscp_key_object_allocate_handle(&keyObj, ELE_S200_KEY_STORE_USER_ID_GENERIC, kSSS_KeyPart_Default,
                                                kSSS_CipherType_NONE, 16u,
                                                mSecLibKeyPropCryptoAlgoAll_c) != kStatus_SSS_Success)
        {
            break;
        }

        if (sss_sscp_key_store_import_key(&g_keyStore, &keyObj, pBlob, 40U, 8U * 40U, kSSS_blobType_ELKE_blob) !=
            kStatus_SSS_Success)
        {
            break;
        }

        if (sss_sscp_key_store_get_key(&g_keyStore, &keyObj, tempKey, &keyByteLen, &keyBitLen, kSSS_KeyPart_Default) !=
            kStatus_SSS_Success)
        {
            break;
        }

        result = gSecSuccess_c;
        FLib_MemCpyReverseOrder(pKey, tempKey, 16U);
    } while (false);

    if (keyInit == true)
    {
        (void)sss_sscp_key_object_free(&keyObj, kSSS_keyObjFree_KeysStoreDefragment);
    }
    SECLIB_MUTEX_UNLOCK();
    return result;
}

/*! *********************************************************************************
 * \brief  This function implements the SMP ah cryptographic toolbox function which
           calculates the hash part of a Resolvable Private Address.
 *         The key is kept in plaintext.
 *
 * \param[out]  pHash  Pointer where the 24 bit hash of a Resolvable Private Address value
 *                     will be written.
 *
 * \param[in]  pKey  Pointer to the 128 bit key.
 *
 * \param[in]  pR   Pointer to the 24 bit random value (Prand) of a Resolvable private Address.
 *                  The most significant bits of this field must be 0b01 for Resolvable Private
 *                  Addresses.
 *
 * \retval  gSecSuccess_c  All operations were successful.
 * \retval  gSecError_c The call failed.
 *
 ********************************************************************************** */
secResultType_t SecLib_VerifyBluetoothAh(uint8_t *pHash, const uint8_t *pKey, const uint8_t *pR)
{
    secResultType_t result                       = gSecError_c;
    uint8_t         tempAddrPart[AES_BLOCK_SIZE] = {0u};
    uint8_t         tempOutHash[AES_BLOCK_SIZE]  = {0u};
    uint8_t         tempKey[AES_128_KEY_BYTE_LEN];
    do
    {
        /*! Check for NULL output pointers and return with proper status if this is the case. */
        if ((NULL == pHash) || (NULL == pKey) || (NULL == pR))
        {
            RAISE_ERROR(result, gSecBadArgument_c);
        }
        /* Initialize the r' value in the temporary location. 3 bytes of random value.
         *  Initialize it reversed for AES.
         */
        for (uint8_t i = 0; i < 3u; i++)
        {
            tempAddrPart[AES_BLOCK_SIZE - 1u - i] = pR[i];
        }
        /* Regular operation with plaintext key */
        /*! Reverse the Key and place it in a temporary location. */
        FLib_MemCpyReverseOrder(tempKey, (const uint8_t *)pKey, AES_128_KEY_BYTE_LEN);

        /*! Compute the hash. */
        AES_128_Encrypt(tempAddrPart, tempKey, tempOutHash);

        /*! Copy the relevant bytes to the output. */
        for (uint8_t i = 0; i < 3u; i++)
        {
            pHash[i] = tempOutHash[AES_BLOCK_SIZE - 1u - i];
        }
        result = gSecSuccess_c;

    } while (false);

    return result;
}

/*! *********************************************************************************
 * \brief  This function implements the SMP ah cryptographic toolbox function which calculates the
 *         hash part of a Resolvable Private Address.
 *         The key is kept in a secure blob. It is never exposed on non secure bus.
 *
 * \param[out]  pHash  Pointer where the 24 bit hash value will be written.
 *                     24 bit hash field of a Resolvable Private Address (output)
 *
 * \param[in]  pKey  Pointer to the 128 bit key.
 *
 * \param[in]  pR   Pointer to the 24 bit random value (Prand). 24 bit random part of a Resolvable private Address.
 *                  The most significant bits of this field must be 0b01 for Resolvable Private Addresses.
 *
 * \retval  gSecSuccess_c  All operations were successful.
 * \retval  gSecError_c The call failed.
 *
 ********************************************************************************** */
secResultType_t SecLib_VerifyBluetoothAhSecure(uint8_t *pHash, const uint8_t *pKey, const uint8_t *pR)
{
    secResultType_t result = gSecError_c;

    sss_sscp_object_t    keyObj;
    sss_sscp_symmetric_t context;
    bool_t               keyInit          = false;
    bool_t               contextInit      = false;
    uint8_t              tempAddrPart[16] = {0};
    uint8_t              tempFullHash[16] = {0};
    SECLIB_MUTEX_LOCK();
    do
    {
        /*! Check for NULL output pointers and return with proper status if this is the case. */
        if ((NULL == pHash) || (NULL == pR) || (NULL == pKey))
        {
            result = gSecBadArgument_c;
            break;
        }
        if ((CRYPTO_InitHardware()) != kStatus_Success)
        {
            break;
        }

        if (sss_sscp_key_object_init(&keyObj, &g_keyStore) != kStatus_SSS_Success)
        {
            break;
        }
        keyInit = true;

        if (sss_sscp_key_object_allocate_handle(&keyObj, 0, kSSS_KeyPart_Default, kSSS_CipherType_NONE, 16u,
                                                SSS_KEYPROP_OPERATION_AES) != kStatus_SSS_Success)
        {
            break;
        }

        if (sss_sscp_key_store_import_key(&g_keyStore, &keyObj, pKey, 40U, 8U * 40U, kSSS_blobType_ELKE_blob) !=
            kStatus_SSS_Success)
        {
            break;
        }

        if (sss_sscp_symmetric_context_init(&context, g_keyStore.session, &keyObj, kAlgorithm_SSS_AES_ECB,
                                            kMode_SSS_Encrypt) != kStatus_SSS_Success)
        {
            break;
        }
        contextInit = true;

        /* Initialize the r' value in the temporary location. 3 bytes of random value.
         *  Initialize it reversed for AES.
         */
        for (uint8_t i = 0u; i < 3u; i++)
        {
            tempAddrPart[AES_BLOCK_SIZE - 1u - i] = pR[i];
        }

        if (sss_sscp_cipher_one_go(&context, NULL, 0, tempAddrPart, tempFullHash, 16U) != kStatus_SSS_Success)
        {
            break;
        }

        /*! Copy the relevant bytes to the output. */
        for (uint8_t i = 0; i < 3u; i++)
        {
            pHash[i] = tempFullHash[AES_BLOCK_SIZE - 1u - i];
        }

        result = gSecSuccess_c;

    } while (false);

    if (keyInit == true)
    {
        (void)sss_sscp_key_object_free(&keyObj, kSSS_keyObjFree_KeysStoreDefragment);
    }
    if (contextInit == true)
    {
        (void)sss_sscp_symmetric_context_free(&context);
    }
    SECLIB_MUTEX_UNLOCK();
    return result;
}

/************************************************************************************
 * \brief Generates a symmetric key in ELKE blob or plain text form .
 *
 * \param[in]  keySize the size of the generated key.
 *
 * \param[in] blobOutput true - blob, false - plain text output.
 *
 * \param[out] pOut   the address of the buffer to store the key.
 *                    Storage for sss_sscp_object_t key reference
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
secResultType_t SecLib_GenerateSymmetricKey(const uint32_t keySize, const bool_t blobOutput, void *pOut)
{
    secResultType_t   result     = gSecError_c;
    bool_t            keyObjFree = false;
    sss_sscp_object_t keyObj;
    SECLIB_MUTEX_LOCK();
    do
    {
        if (NULL == pOut)
        {
            result = gSecBadArgument_c;
            break;
        }
        if ((CRYPTO_InitHardware()) != kStatus_Success)
        {
            break;
        }

        if (kStatus_SSS_Success != sss_sscp_key_object_init(&keyObj, &g_keyStore))
        {
            break;
        }
        keyObjFree = true;
        if (kStatus_SSS_Success != sss_sscp_key_object_allocate_handle(&keyObj, ELE_S200_KEY_STORE_USER_ID_GENERIC,
                                                                       kSSS_KeyPart_Default, kSSS_CipherType_SYMMETRIC,
                                                                       keySize, mSecLibKeyPropCryptoAlgoAll_c))
        {
            break;
        }
        if (kStatus_SSS_Success != sss_sscp_key_store_generate_key(&g_keyStore, &keyObj, (size_t)(keySize << 3U), NULL))
        {
            break;
        }
        if (blobOutput == true)
        {
            size_t blobByteLen = gSecLibElkeBlobSize_c;
            if (kStatus_SSS_Success !=
                sss_sscp_key_store_export_key(&g_keyStore, &keyObj, pOut, &blobByteLen, kSSS_blobType_ELKE_blob))
            {
                break;
            }
        }
        else
        {
            size_t keyByteLen = (size_t)keySize;
            size_t keyBitLen  = (size_t)(keySize << 3U);
            if (kStatus_SSS_Success !=
                sss_sscp_key_store_get_key(&g_keyStore, &keyObj, pOut, &keyByteLen, &keyBitLen, kSSS_KeyPart_Default))
            {
                break;
            }
        }
        result = gSecSuccess_c;

    } while (false);

    if (keyObjFree == true)
    {
        (void)sss_sscp_key_object_free(&keyObj, kSSS_keyObjFree_KeysStoreDefragment);
    }
    SECLIB_MUTEX_UNLOCK();
    return result;
}

/************************************************************************************
 * \brief Generates an EIRK blob from an ELKE blob or plain text symmetric key.
 *
 * \param[in]  pIRK pointer to the input IRK key.
 *
 * \param[in] blobInput true - pIRK points to an ELKE blob, false - pIRK points to a plain text key.
 *
 * \param[in] generateDKeyIRK true - DKeyIRK is slso generated and provided to NBU.
 *
 * \param[out] pOutEIRKblob   the address of the buffer to store the EIRK blob.
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
secResultType_t SecLib_GenerateBluetoothEIRKBlobSecure(const void  *pIRK,
                                                       const bool_t blobInput,
                                                       const bool_t generateDKeyIRK,
                                                       uint8_t     *pOutEIRKblob)
{
    secResultType_t   result     = gSecError_c;
    bool_t            keyObjFree = false;
    sss_sscp_object_t keyObj;
#ifdef REVERSE_EIRK
    uint8_t tempKey[16];
#endif
    SECLIB_MUTEX_LOCK();
    do
    {
        if ((NULL == pIRK) || (NULL == pOutEIRKblob))
        {
            result = gSecBadArgument_c;
            break;
        }
        if ((CRYPTO_InitHardware()) != kStatus_Success)
        {
            break;
        }

        if (kStatus_SSS_Success != sss_sscp_key_object_init(&keyObj, &g_keyStore))
        {
            break;
        }
        keyObjFree = true;
        if (kStatus_SSS_Success != sss_sscp_key_object_allocate_handle(&keyObj, ELE_S200_KEY_STORE_USER_ID_GENERIC,
                                                                       kSSS_KeyPart_Default, kSSS_CipherType_SYMMETRIC,
                                                                       16U, mSecLibKeyPropCryptoAlgoAll_c))
        {
            break;
        }
        if (blobInput == true)
        {
            if (kStatus_SSS_Success != sss_sscp_key_store_import_key(&g_keyStore, &keyObj, pIRK, gSecLibElkeBlobSize_c,
                                                                     128U, kSSS_blobType_ELKE_blob))
            {
                break;
            }
        }
        else
        {
            if (kStatus_SSS_Success !=
                sss_sscp_key_store_set_key(&g_keyStore, &keyObj, pIRK, 16U, 128U, kSSS_KeyPart_Default))
            {
                break;
            }
        }

        if (generateDKeyIRK == true)
        {
            sss_status_t ret;
            /* Generate random NBU_DKEY_IRK and send it to NBU */
            PLATFORM_RemoteActiveReq();
            ret = sss_sscp_key_store_open_internal_key(&g_keyStore, kSSS_internalKey_NBU_DKEY_IRK);
            PLATFORM_RemoteActiveRel();
            if (kStatus_SSS_Success != ret)
            {
                break;
            }
        }

        size_t eirkBlobByteLen = gSecLibEirkBlobSize_c;

#ifdef REVERSE_EIRK
        if (kStatus_SSS_Success !=
            sss_sscp_key_store_export_key(&g_keyStore, &keyObj, tempKey, &eirkBlobByteLen, kSSS_blobType_NBU_EIRK_blob))
#else
        if (kStatus_SSS_Success != sss_sscp_key_store_export_key(&g_keyStore, &keyObj, pOutEIRKblob, &eirkBlobByteLen,
                                                                 kSSS_blobType_NBU_EIRK_blob))
#endif
        {
            break;
        }
        result = gSecSuccess_c;
#ifdef REVERSE_EIRK
        FLib_MemCpyReverseOrder(pOutEIRKblob, tempKey, 16U);
#endif
    } while (false);
    if (keyObjFree == true)
    {
        (void)sss_sscp_key_object_free(&keyObj, kSSS_keyObjFree_KeysStoreDefragment);
    }
    SECLIB_MUTEX_UNLOCK();
    return result;
}

/************************************************************************************
 * \brief Computes the Edgelock to Edgelock key for an ECDH P256 key pair.
 *
 * \param[in]   pInPeerPublicKey     pointer to the public key.
 * \param[out]  pOutE2EKey           pointer where the E2E key object is stored
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
secResultType_t ECDH_P256_ComputeA2BKeySecure(const ecdhPublicKey_t *pInPeerPublicKey, ecdhDhKey_t *pOutE2EKey)
{
    secResultType_t ret     = gSecError_c;
    uint8_t        *wrk_buf = NULL;
    SECLIB_MUTEX_LOCK();
    sss_ecdh_context_t ecdh_ctx = {0};
    do
    {
        if ((NULL == pInPeerPublicKey) || (NULL == pOutE2EKey))
        {
            ret = gSecBadArgument_c;
            break;
        }
        if (pECPKeyPair == NULL)
        {
            ret = gSecError_c;
            break;
        }

        size_t wrk_buf_sz = 3u * ECP256_COORDINATE_LEN;
        wrk_buf           = MEM_BufferAlloc(wrk_buf_sz);
        if (wrk_buf == NULL)
        {
            RAISE_ERROR(ret, gSecAllocError_c);
        }
        ecdh_ctx.ecdh_key_pair = pECPKeyPair;
        ECP256_PointCopy_and_change_endianness((uint8_t *)&ecdh_ctx.Qp, (const uint8_t *)&pInPeerPublicKey->raw[0]);
        ecdh_ctx.keepSharedSecret = true;

        if (sss_ecdh_calc_EL2EL_key(&ecdh_ctx, wrk_buf, wrk_buf_sz) != kStatus_Success)
        {
            RAISE_ERROR(ret, gSecError_c);
        }
        FLib_MemCpy(pOutE2EKey->raw, (void *)&ecdh_ctx.sharedSecret, sizeof(sss_sscp_object_t));
        (void)MEM_BufferFree(wrk_buf);

        ret = gSecSuccess_c;

    } while (false);
    SECLIB_MUTEX_UNLOCK();
    return ret;
}

/************************************************************************************
 * \brief Free E2E key object
 *
 * \param[in]  pE2EKeyData   Pointer to the E2E key data to be freed.
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
secResultType_t ECDH_P256_FreeE2EKeyDataSecure(ecdhDhKey_t *pE2EKeyData)
{
    secResultType_t result = gSecError_c;
    sscp_status_t   status = kStatus_SSCP_Fail;

    /* turn into void* first to avoid MISRA 11.3 */
    void *pKeyData = pE2EKeyData;

    /* Key release sends an ELE command over the shared MU */
    SECLIB_MUTEX_LOCK();
    status = sss_sscp_key_object_free((sss_sscp_object_t *)pKeyData, kSSS_keyObjFree_KeysStoreDefragment);
    SECLIB_MUTEX_UNLOCK();

    if (kStatus_SSS_Success == status)
    {
        result = gSecSuccess_c;
    }
    return result;
}

/************************************************************************************
 * \brief Generates an E2E blob from an ELKE blob or plain text symmetric key. This function needs to be preceded by
 *least one ECDH_P256_ComputeA2BKeySecure
 *
 * \param[in]  pKey      pointer to the input key.
 * \param[in]  keyType   input key type.
 * \param[out] pOutKey   pointer to where the output E2E blob will be copied.
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
secResultType_t SecLib_ExportA2BBlobSecure(const void *pKey, const secInputKeyType_t keyType, uint8_t *pOutKey)
{
    /* This function needs to be preceded by least one ECDH_P256_ComputeA2BKeySecure */
    secResultType_t   result     = gSecError_c;
    bool_t            keyObjFree = false;
    sss_sscp_object_t keyObj;

    SECLIB_MUTEX_LOCK();
    do
    {
        if ((NULL == pKey) || (NULL == pOutKey))
        {
            result = gSecBadArgument_c;
            break;
        }
        if ((CRYPTO_InitHardware()) != kStatus_Success)
        {
            break;
        }

        if (kStatus_SSS_Success != sss_sscp_key_object_init(&keyObj, &g_keyStore))
        {
            break;
        }
        keyObjFree = true;

        if (gSecPlainText_c == keyType)
        {
            uint8_t tempKey[16];

            FLib_MemCpyReverseOrder(tempKey, pKey, 16U);

            if (kStatus_SSS_Success != sss_sscp_key_object_allocate_handle(&keyObj, ELE_S200_KEY_STORE_USER_ID_GENERIC,
                                                                           kSSS_KeyPart_Default, kSSS_CipherType_NONE,
                                                                           16U, SSS_KEYPROP_OPERATION_AES))
            {
                break;
            }

            if (kStatus_SSS_Success !=
                sss_sscp_key_store_set_key(&g_keyStore, &keyObj, tempKey, 16U, 128U, kSSS_KeyPart_Default))
            {
                break;
            }
        }
        else if (gSecElkeBlob_c == keyType)
        {
            if (kStatus_SSS_Success !=
                sss_sscp_key_object_allocate_handle(&keyObj, ELE_S200_KEY_STORE_USER_ID_GENERIC, kSSS_KeyPart_Default,
                                                    kSSS_CipherType_SYMMETRIC, 16U, mSecLibKeyPropCryptoAlgoAll_c))
            {
                break;
            }

            if (kStatus_SSS_Success != sss_sscp_key_store_import_key(&g_keyStore, &keyObj, pKey, gSecLibElkeBlobSize_c,
                                                                     128U, kSSS_blobType_ELKE_blob))
            {
                break;
            }
        }
        else if (gSecLtkElkeBlob_c == keyType)
        {
            if (kStatus_SSS_Success !=
                sss_sscp_key_object_allocate_handle(
                    &keyObj, ELE_S200_KEY_STORE_USER_ID_GENERIC, kSSS_KeyPart_Default, kSSS_CipherType_SYMMETRIC, 16U,
                    kSSS_KeyProp_NoPlainRead | kSSS_KeyProp_NoPlainWrite | kSSS_KeyProp_CryptoAlgo_KDF))
            {
                break;
            }

            if (kStatus_SSS_Success != sss_sscp_key_store_import_key(&g_keyStore, &keyObj, pKey, gSecLibElkeBlobSize_c,
                                                                     128U, kSSS_blobType_ELKE_blob))
            {
                break;
            }
        }
        else
        {
            /* Invalid keyType. */
            result = gSecBadArgument_c;
            break;
        }

        size_t e2eBlobByteLen = gSecLibElkeBlobSize_c;

        if (kStatus_SSS_Success !=
            sss_sscp_key_store_export_key(&g_keyStore, &keyObj, pOutKey, &e2eBlobByteLen, kSSS_blobType_E2E_blob))
        {
            break;
        }
        result = gSecSuccess_c;
    } while (false);
    if (keyObjFree == true)
    {
        (void)sss_sscp_key_object_free(&keyObj, kSSS_keyObjFree_KeysStoreDefragment);
    }
    SECLIB_MUTEX_UNLOCK();
    return result;
}

/************************************************************************************
 * \brief Generates a symmetric key in ELKE blob or plain text form from an E2E blob. This function needs to be preceded
 *by least one ECDH_P256_ComputeA2BKeySecure
 *
 * \param[in]  pKey      pointer to the input E2E blob.
 * \param[in]  keyType   output key type.
 * \param[out] pOutKey   pointer to where the output key will be copied.
 *
 * \return gSecSuccess_c or error
 *
 ************************************************************************************/
secResultType_t SecLib_ImportA2BBlobSecure(const uint8_t *pKey, const secInputKeyType_t keyType, uint8_t *pOutKey)
{
    /* This function needs to be preceded by least one ECDH_P256_ComputeA2BKeySecure */
    secResultType_t   result    = gSecError_c;
    size_t            keyBitLen = 128U, keyByteLen = 16U;
    sss_sscp_object_t keyObj;
    bool_t            keyInit = false;
    uint8_t           tempKey[16];

    SECLIB_MUTEX_LOCK();
    do
    {
        if ((NULL == pKey) || (NULL == pOutKey))
        {
            result = gSecBadArgument_c;
            break;
        }
        if ((CRYPTO_InitHardware()) != kStatus_Success)
        {
            break;
        }

        if (sss_sscp_key_object_init(&keyObj, &g_keyStore) != kStatus_SSS_Success)
        {
            break;
        }
        keyInit = true;

        if (gSecPlainText_c == keyType)
        {
            if (sss_sscp_key_object_allocate_handle(&keyObj, ELE_S200_KEY_STORE_USER_ID_GENERIC, kSSS_KeyPart_Default,
                                                    kSSS_CipherType_NONE, 16u,
                                                    SSS_KEYPROP_OPERATION_AES) != kStatus_SSS_Success)
            {
                break;
            }

            if (sss_sscp_key_store_import_key(&g_keyStore, &keyObj, pKey, 40U, 8U * 40U, kSSS_blobType_E2E_blob) !=
                kStatus_SSS_Success)
            {
                break;
            }

            if (sss_sscp_key_store_get_key(&g_keyStore, &keyObj, tempKey, &keyByteLen, &keyBitLen,
                                           kSSS_KeyPart_Default) != kStatus_SSS_Success)
            {
                break;
            }

            FLib_MemCpyReverseOrder(pOutKey, tempKey, 16U);
        }
        else if (gSecElkeBlob_c == keyType)
        {
            size_t e2eBlobByteLen = gSecLibElkeBlobSize_c;

            if (kStatus_SSS_Success !=
                sss_sscp_key_object_allocate_handle(&keyObj, ELE_S200_KEY_STORE_USER_ID_GENERIC, kSSS_KeyPart_Default,
                                                    kSSS_CipherType_SYMMETRIC, 16U, mSecLibKeyPropCryptoAlgoAll_c))
            {
                break;
            }

            if (sss_sscp_key_store_import_key(&g_keyStore, &keyObj, pKey, 40U, 8U * 40U, kSSS_blobType_E2E_blob) !=
                kStatus_SSS_Success)
            {
                break;
            }

            if (kStatus_SSS_Success !=
                sss_sscp_key_store_export_key(&g_keyStore, &keyObj, pOutKey, &e2eBlobByteLen, kSSS_blobType_ELKE_blob))
            {
                break;
            }
        }
        else if (gSecLtkElkeBlob_c == keyType)
        {
            size_t e2eBlobByteLen = gSecLibElkeBlobSize_c;

            if (sss_sscp_key_object_allocate_handle(
                    &keyObj, ELE_S200_KEY_STORE_USER_ID_GENERIC, kSSS_KeyPart_Default, kSSS_CipherType_SYMMETRIC, 16u,
                    kSSS_KeyProp_NoPlainRead | kSSS_KeyProp_NoPlainWrite | kSSS_KeyProp_CryptoAlgo_KDF) !=
                kStatus_SSS_Success)
            {
                break;
            }

            if (sss_sscp_key_store_import_key(&g_keyStore, &keyObj, pKey, 40U, 8U * 40U, kSSS_blobType_E2E_blob) !=
                kStatus_SSS_Success)
            {
                break;
            }

            if (kStatus_SSS_Success !=
                sss_sscp_key_store_export_key(&g_keyStore, &keyObj, pOutKey, &e2eBlobByteLen, kSSS_blobType_ELKE_blob))
            {
                break;
            }
        }
        else
        {
            /* Invalid keyType */
            result = gSecBadArgument_c;
            break;
        }

        result = gSecSuccess_c;
    } while (false);

    if (keyInit == true)
    {
        (void)sss_sscp_key_object_free(&keyObj, kSSS_keyObjFree_KeysStoreDefragment);
    }
    SECLIB_MUTEX_UNLOCK();
    return result;
}

/*! *********************************************************************************
*************************************************************************************
* Private functions
*************************************************************************************
********************************************************************************** */

static bool ECP256_LePointValid(const ecp256Point_t *P)
{
#if gSecLibUseDspExtension_d
    ecp256Point_t tmp;
    ECP256_PointCopy_and_change_endianness(tmp.raw, P->raw);
    return ECP256_PointValid(&tmp);
#else
    extern bool_t EcP256_IsPointOnCurve(const uint32_t *X, const uint32_t *Y);
    return EcP256_IsPointOnCurve((const uint32_t *)&P->components_32bit.x[0],
                                 (const uint32_t *)&P->components_32bit.y[0]);
#endif
}

/************************************************************************************
 * \private
 * \brief Function used to create the mac key and LTK using Bluetooth F5 algorithm
 *        Only ever called in the secure (Key blobs) variant of the F5,
 *
 * \param  [in] pPubDhKeyObj             pointer to DH Key object
 * \param  [in] pDerivationDataMacKey    derivation data for MacKey
 * \param  [in] pDerivationDataLTK       derivation data for LTK
 * \param  [out] pMacKey                 pointer to mac key
 * \param  [out] pLTKBlob                pointer to LTK blob
 *
 * \return sss_status_t
 ************************************************************************************/
static sss_status_t ELKE_BLE_SM_F5_DeriveKeysSecure(const uint8_t *pPubDhKeyObj,
                                                    const uint8_t *pDerivationDataMacKey,
                                                    const uint8_t *pDerivationDataLTK,
                                                    uint8_t       *pMacKey,
                                                    uint8_t       *pLTKBlob)
{
    sss_sscp_object_t keyObj__MacKey;
    sss_sscp_object_t keyObj__LTK;
    sss_sscp_object_t keyObj__DHKey;

    sss_sscp_derive_key_t ctx_deriveKey;

    bool bInitialized_MacKey = false;
    bool bInitialized_LTK    = false;

    sss_status_t result = kStatus_SSS_Fail;

    SECLIB_MUTEX_LOCK();
    do
    {
        STATIC_ASSERT(sizeof(ec_p256_coordinate) == 32, "DH Key X coordinate is 32 bytes");
        STATIC_ASSERT(sizeof(sss_sscp_object_t) <= sizeof(ec_p256_coordinate),
                      "sss_sscp_object_t must fit in a ec_p256_coordinate (32 bytes)");
        FLib_MemCpy((uint8_t *)&keyObj__DHKey, pPubDhKeyObj, sizeof(sss_sscp_object_t));

        if ((CRYPTO_InitHardware()) != kStatus_Success)
        {
            break;
        }

        if (sss_sscp_key_object_init(&keyObj__MacKey, &g_keyStore) != kStatus_SSS_Success)
        {
            break;
        }
        bInitialized_MacKey = true;

        if (sss_sscp_key_object_allocate_handle(
                &keyObj__MacKey, ELE_S200_KEY_STORE_USER_ID_GENERIC, kSSS_KeyPart_Default, kSSS_CipherType_SYMMETRIC,
                16u, kSSS_KeyProp_NoPlainWrite | kSSS_KeyProp_CryptoAlgo_MAC) != kStatus_SSS_Success)
        {
            break;
        }

        if (sss_sscp_key_object_init(&keyObj__LTK, &g_keyStore) != kStatus_SSS_Success)
        {
            break;
        }
        bInitialized_LTK = true;

        if (sss_sscp_key_object_allocate_handle(
                &keyObj__LTK, ELE_S200_KEY_STORE_USER_ID_GENERIC, kSSS_KeyPart_Default, kSSS_CipherType_SYMMETRIC, 16u,
#if !gSecLibAllowLtkFromBlob_c
                kSSS_KeyProp_NoPlainRead |
#endif
                    kSSS_KeyProp_NoPlainWrite | kSSS_KeyProp_CryptoAlgo_KDF) != kStatus_SSS_Success)
        {
            break;
        }

        /* derive keys for f5() */
        if (sss_sscp_derive_key_context_init(&ctx_deriveKey, &g_sssSession, &keyObj__DHKey, kAlgorithm_SSS_BLE_F5,
                                             kMode_SSS_SymmetricKDF) != kStatus_SSS_Success)
        {
            break;
        }

        do
        {
            if (sss_sscp_derive_key(&ctx_deriveKey, pDerivationDataMacKey, 53u, &keyObj__MacKey, 0U) !=
                kStatus_SSS_Success)
            {
                break;
            }
            if (sss_sscp_derive_key(&ctx_deriveKey, pDerivationDataLTK, 53u, &keyObj__LTK, 0U) != kStatus_SSS_Success)
            {
                break;
            }
        } while (false);

        if (sss_sscp_derive_key_context_free(&ctx_deriveKey) != kStatus_SSS_Success)
        {
            break;
        }

        /* export keys from S200 */

        /* export MacKey */
        size_t  bufLen    = 16u;
        size_t  keyBitLen = 128u;
        uint8_t macData[16];
        if (sss_sscp_key_store_get_key(&g_keyStore, &keyObj__MacKey, macData, &bufLen, &keyBitLen,
                                       kSSS_KeyPart_Default) != kStatus_SSS_Success)
        {
            break;
        }
        FLib_MemCpyReverseOrder(pMacKey, macData, 16);

        /* export LTK blob */
        size_t ltkBlobByteLen = 40u;
        keyBitLen             = 128u;

        if (sss_sscp_key_store_export_key(&g_keyStore, &keyObj__LTK, pLTKBlob, &ltkBlobByteLen,
                                          kSSS_blobType_ELKE_blob) != kStatus_SSS_Success)
        {
            break;
        }

        result = kStatus_SSS_Success;
    } while (false);

    /* delete keys and contexts from S200 */
    if (bInitialized_MacKey)
    {
        (void)sss_sscp_key_object_free(&keyObj__MacKey, kSSS_keyObjFree_KeysStoreDefragment);
    }

    if (bInitialized_LTK)
    {
        (void)sss_sscp_key_object_free(&keyObj__LTK, kSSS_keyObjFree_KeysStoreDefragment);
    }

    /* DHkey object can be deleted here for SSS perspective  */
    (void)sss_sscp_key_object_free(&keyObj__DHKey, kSSS_keyObjFree_KeysStoreDefragment);

    SECLIB_MUTEX_UNLOCK();

    return result;
}

/*! *********************************************************************************
 * \brief  This function pads an incomplete 16 byte block of data, where padding is
 *         the concatenation of x and a single '1',
 *         followed by the minimum number of '0's, so that the total length is equal to 128 bits.
 * Padding scheme is ISO/IEC 7816-4: one 80h byte (1 bit), followed by as many 00h as
 * required to fill a 128 bit block.
 *
 * \param[in, out] lastb Pointer to the last block of message to be padded
 *
 * \param[in]  pad_block Padded block destination
 *
 * \param[in]  length    Number of message bytes in the block to be padded : must be in [0..AES_BLOCK_SIZE-1]
 *
 * \return  length of padding [1..AES_BLOCK_SIZE] if ok, 0 otherwise
 *
 ********************************************************************************** */
static uint8_t SecLib_Padding(const uint8_t *lastb, uint8_t pad_block[AES_BLOCK_SIZE], uint8_t length)
{
    uint8_t  padding_sz = 0;
    uint32_t j;
    if (length < AES_BLOCK_SIZE)
    {
        for (j = 0u; j < AES_BLOCK_SIZE; j++)
        {
            /* there may be 0 bytes to copy if message was a multiple of AES_BLOCK_SIZE */
            if (j < length)
            {
                /* original last block */
                pad_block[j] = lastb[j];
            }
            else if (j == length)
            {
                pad_block[j] = 0x80u;
            }
            else
            {
                pad_block[j] = 0x00u;
            }
        }
        padding_sz = AES_BLOCK_SIZE - length;
    }
    return padding_sz;
}

/*! *********************************************************************************
 * \brief  This function removes padding from an octet string (at most 16 bytes of data).
 *
 * \param[in] pIn Pointer to start of last AES block of a message to be depadded
 *
 * \return  if > 0 Final size of padding to be removed : must be in [1..AES_BLOCK_SIZE].
 *          if 0 : error occurred the last block does not contain expected padding patter.
 *
 ********************************************************************************** */
static uint8_t SecLib_DePadding(const uint8_t pad_block[AES_BLOCK_SIZE])
{
    uint8_t padding_sz = 0u;

    for (uint8_t i = AES_BLOCK_SIZE; i > 0u; i--)
    {
        uint8_t ch = pad_block[i - 1u];
        if (ch == 0x80u)
        {
            padding_sz = AES_BLOCK_SIZE - i + 1u;
            break;
        }
        else if (ch != 0x00u)
        {
            /* not padding */
            padding_sz = 0u;
            break;
        }
        else
        {
            /* MISRA rule 15.7 but useless */
            continue;
        }
    }
    return padding_sz;
}
