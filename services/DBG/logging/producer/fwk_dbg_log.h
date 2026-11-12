/* -------------------------------------------------------------------------- */
/*                           Copyright 2026 NXP                               */
/*                    SPDX-License-Identifier: BSD-3-Clause                   */
/* -------------------------------------------------------------------------- */

/*
 * Dynamic log producer.
 *
 * Writes self-describing records into the log ring (layout and record format
 * in fwk_dbg_log_ring.h). Safe from thread and ISR context. An extractor
 * (extractor/), on the same core or on another core that shares the memory,
 * copies the raw words; the host parser (parser/) decodes them.
 *
 * Storage: one FwkDbgLog_t object holds the header and the ring. It is local
 * to the producer; FwkDbgLog_GetLog() returns it (for an extractor on the
 * same core and for tests).
 *
 * Build settings, all optional. Each one is either not defined (the default
 * below is used) or defined to the value wanted:
 *   FWK_DBG_LOG_BUF_WORDS    ring size in words, power of two. Default 1024.
 *                            A producer and an extractor on two cores must
 *                            use the same value.
 *   FWK_DBG_LOG_SECTION      name of the section of the default log object,
 *                            a string, for example ".trackbuf" (Kconfig
 *                            option of the producer, default on the NBU
 *                            platforms: the NBU linker files place that
 *                            section at dbg_ext_logging_start, in memory that
 *                            the application core reads at its own
 *                            dbg_ext_logging_start). Default: a plain .bss
 *                            object.
 *   FWK_DBG_LOG_PTR_INIT     address of the log object, to use memory
 *                            provided elsewhere (for example a linker symbol).
 *                            The default object is then not created. Default:
 *                            the default object.
 *                            Any region used must hold sizeof(FwkDbgLog_t)
 *                            bytes.
 *   FWK_DBG_LOG_SITE_STR     1: every FWK_DBG_LOG_ADD() call logs the address
 *                            of its own constant string
 *                            "<file>:<line>\x1F<fmt>" instead of fmt, so the
 *                            host finds the exact call site in the ELF even
 *                            when several calls share the same fmt. Built at
 *                            compile time, no run time cost. Default 0: the
 *                            format string itself is logged.
 *   FWK_DBG_LOG_FMT_SECTION  name of the section of the logged strings, a
 *                            string, for example ".logging". The strings
 *                            take no flash only if the linker file does not
 *                            load that section; the ELF still holds them for
 *                            the host parser. Applies to the plain
 *                            format strings and to the site strings. Default:
 *                            the strings stay with the other constants. The
 *                            producer never reads them, only the host. Each
 *                            call site gets its own string: identical formats
 *                            are not merged, so in a flashed section they take
 *                            more space than plain literals.
 *   FWK_DBG_LOG_FILE         file name used in the site strings. Default:
 *                            __FILE_NAME__ when the compiler has it, else
 *                            __FILE__ (with IAR, build with
 *                            --no_path_in_file_macros to drop the path).
 *
 * With FWK_DBG_LOG_SITE_STR or FWK_DBG_LOG_FMT_SECTION, fmt must be a string
 * literal: the string is built at the call site.
 *
 * Never log from the extract or send path (extractor, its send callback and
 * the transport behind it): on a single core this feeds the ring being drained.
 */

#ifndef FWK_DBG_LOG_H
#define FWK_DBG_LOG_H

#include <stdint.h>

#include "fwk_dbg_log_ring.h"

#if defined(__cplusplus)
extern "C" {
#endif

/* -------------------------------------------------------------------------- */
/*                                Public macros                               */
/* -------------------------------------------------------------------------- */

#ifndef FWK_DBG_LOG_SITE_STR
#define FWK_DBG_LOG_SITE_STR 0U
#endif /* FWK_DBG_LOG_SITE_STR */

/* Section attribute from a section name (FWK_DBG_LOG_SECTION and
 * FWK_DBG_LOG_FMT_SECTION). GCC, IAR and armclang share this syntax. */
#if defined(__GNUC__) || defined(__ICCARM__) || defined(__ARMCC_VERSION)
#define FWK_DBG_LOG_SECTION_ATTR_(name) __attribute__((section(name)))
#elif defined(FWK_DBG_LOG_SECTION) || defined(FWK_DBG_LOG_FMT_SECTION)
#error "FWK_DBG_LOG_SECTION / FWK_DBG_LOG_FMT_SECTION: no section attribute for this compiler"
#endif /* compiler */

#ifndef FWK_DBG_LOG_FILE
#if defined(__FILE_NAME__)
#define FWK_DBG_LOG_FILE __FILE_NAME__
#else
#define FWK_DBG_LOG_FILE __FILE__
#endif /* __FILE_NAME__ */
#endif /* FWK_DBG_LOG_FILE */

#define FWK_DBG_LOG_STR_(x) #x
#define FWK_DBG_LOG_STR(x)  FWK_DBG_LOG_STR_(x)

/*
 * Number of data arguments of a log call (format string not counted), 0 to 6,
 * or N_TOO_MANY. The trailing dummy token keeps the variadic part of
 * FWK_DBG_LOG_ARG_N non-empty for 0 data arguments (ISO C99).
 */
#define FWK_DBG_LOG_ARG_N(_fmt, _1, _2, _3, _4, _5, _6, _7, N, ...) N
#define FWK_DBG_LOG_NARG(...)                                       FWK_DBG_LOG_ARG_N(__VA_ARGS__, N_TOO_MANY, 6, 5, 4, 3, 2, 1, 0, ~)
#define FWK_DBG_LOG_CAT_(a, b)                                      a##b
#define FWK_DBG_LOG_CAT(a, b)                                       FWK_DBG_LOG_CAT_(a, b)

/* Text of the logged string. fmt is not in parentheses: it must stay a string
 * literal so that it can be concatenated. */
#if (FWK_DBG_LOG_SITE_STR != 0U)
#define FWK_DBG_LOG_FMT_STR_(fmt) FWK_DBG_LOG_FILE ":" FWK_DBG_LOG_STR(__LINE__) "\x1F" fmt
#else
#define FWK_DBG_LOG_FMT_STR_(fmt) fmt
#endif /* FWK_DBG_LOG_SITE_STR */

/* Placement of the logged string. */
#if defined(FWK_DBG_LOG_FMT_SECTION)
#define FWK_DBG_LOG_FMT_ATTR_ FWK_DBG_LOG_SECTION_ATTR_(FWK_DBG_LOG_FMT_SECTION)
#else
#define FWK_DBG_LOG_FMT_ATTR_
#endif /* FWK_DBG_LOG_FMT_SECTION */

#if (FWK_DBG_LOG_SITE_STR != 0U) || defined(FWK_DBG_LOG_FMT_SECTION)

/* One constant string per call site, with the text and placement chosen
 * above. One macro per argument count, with named arguments, so no empty
 * variadic argument and no comma deletion is needed (ISO C99). */
#define FWK_DBG_LOG_FMT_DO_(fmt, call)                                                          \
    do                                                                                          \
    {                                                                                           \
        static const char fwk_dbg_log_fmt_[] FWK_DBG_LOG_FMT_ATTR_ = FWK_DBG_LOG_FMT_STR_(fmt); \
        call;                                                                                   \
    } while (0 != 0)

#define FWK_DBG_LOG_FMT_0(fmt)             FWK_DBG_LOG_FMT_DO_(fmt, FwkDbgLog_Add0(fwk_dbg_log_fmt_))
#define FWK_DBG_LOG_FMT_1(fmt, a0)         FWK_DBG_LOG_FMT_DO_(fmt, FwkDbgLog_Add1(fwk_dbg_log_fmt_, (a0)))
#define FWK_DBG_LOG_FMT_2(fmt, a0, a1)     FWK_DBG_LOG_FMT_DO_(fmt, FwkDbgLog_Add2(fwk_dbg_log_fmt_, (a0), (a1)))
#define FWK_DBG_LOG_FMT_3(fmt, a0, a1, a2) FWK_DBG_LOG_FMT_DO_(fmt, FwkDbgLog_Add3(fwk_dbg_log_fmt_, (a0), (a1), (a2)))
#define FWK_DBG_LOG_FMT_4(fmt, a0, a1, a2, a3) \
    FWK_DBG_LOG_FMT_DO_(fmt, FwkDbgLog_Add4(fwk_dbg_log_fmt_, (a0), (a1), (a2), (a3)))
#define FWK_DBG_LOG_FMT_5(fmt, a0, a1, a2, a3, a4) \
    FWK_DBG_LOG_FMT_DO_(fmt, FwkDbgLog_Add5(fwk_dbg_log_fmt_, (a0), (a1), (a2), (a3), (a4)))
#define FWK_DBG_LOG_FMT_6(fmt, a0, a1, a2, a3, a4, a5) \
    FWK_DBG_LOG_FMT_DO_(fmt, FwkDbgLog_Add6(fwk_dbg_log_fmt_, (a0), (a1), (a2), (a3), (a4), (a5)))

/*!
 * \brief Log a record: FWK_DBG_LOG_ADD(fmt, a0, ..., a5), 0 to 6 data
 *        arguments (format string not counted). More than 6 fails at build
 *        time (FWK_DBG_LOG_FMT_N_TOO_MANY is not defined).
 */
#define FWK_DBG_LOG_ADD(...) FWK_DBG_LOG_CAT(FWK_DBG_LOG_FMT_, FWK_DBG_LOG_NARG(__VA_ARGS__))(__VA_ARGS__)

#else

/*!
 * \brief Log a record: FWK_DBG_LOG_ADD(fmt, a0, ..., a5), 0 to 6 data
 *        arguments (format string not counted). More than 6 fails at link
 *        time (FwkDbgLog_AddN_TOO_MANY is not defined).
 */
#define FWK_DBG_LOG_ADD(...) FWK_DBG_LOG_CAT(FwkDbgLog_Add, FWK_DBG_LOG_NARG(__VA_ARGS__))(__VA_ARGS__)

#endif /* FWK_DBG_LOG_SITE_STR || FWK_DBG_LOG_FMT_SECTION */

/* -------------------------------------------------------------------------- */
/*                              Public prototypes                             */
/* -------------------------------------------------------------------------- */

/*!
 * \brief Clear the ring and set every header field of the log object. Call
 *        once before any log call. Every field is written, so the result does
 *        not depend on what the startup code does with the section.
 */
void FwkDbgLog_Init(void);

/*!
 * \brief Log object written by the producer: the default object (placed in
 *        FWK_DBG_LOG_SECTION when defined), or FWK_DBG_LOG_PTR_INIT when
 *        defined.
 */
FwkDbgLog_t *FwkDbgLog_GetLog(void);

/* Writers, one per argument count. Use FWK_DBG_LOG_ADD() rather than calling them. */
void FwkDbgLog_Add0(const char *fmt);
void FwkDbgLog_Add1(const char *fmt, uint32_t a0);
void FwkDbgLog_Add2(const char *fmt, uint32_t a0, uint32_t a1);
void FwkDbgLog_Add3(const char *fmt, uint32_t a0, uint32_t a1, uint32_t a2);
void FwkDbgLog_Add4(const char *fmt, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);
void FwkDbgLog_Add5(const char *fmt, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);
void FwkDbgLog_Add6(const char *fmt, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5);

#if defined(__cplusplus)
}
#endif /* __cplusplus */

#endif /* FWK_DBG_LOG_H */
