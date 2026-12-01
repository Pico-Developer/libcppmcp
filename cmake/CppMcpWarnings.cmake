# Copyright (c) 2026 ByteDance Ltd. and/or its affiliates
# SPDX-License-Identifier: Apache-2.0
# Centralized first-party compiler warning policy.
#
# Call cppmcp_apply_warnings(<target>) on every target we own (the library, the
# examples, and the test fixtures). Third-party headers are unaffected: jsoncons
# is included as SYSTEM and the POCO/OpenSSL imported targets expose their
# includes as SYSTEM by default, so these flags only judge our own code.
#
# Flags are attached PRIVATE on purpose. Consumers of the installed package must
# never inherit our warning settings -- their build should not fail because a
# newer compiler warns about our code. For the same reason -Werror is opt-in via
# CPPMCP_WERROR (CI turns it on); local and consumer builds stay
# warning-but-not-error so a new diagnostic never blocks them.

option(CPPMCP_WERROR "Treat first-party compiler warnings as errors" OFF)

function(cppmcp_apply_warnings target)
    if(MSVC)
        # Covers cl.exe and clang-cl (both set MSVC). /W4 is the practical
        # high-signal level; /Wall on MSVC includes noisy system-header lint.
        set(_cppmcp_warn_flags /W4)
        if(CPPMCP_WERROR)
            list(APPEND _cppmcp_warn_flags /WX)
        endif()
    else()
        # GCC and Clang. -Wshadow catches the class of bug where a local hides a
        # member or outer variable; the rest is the standard release baseline.
        # -Wno-missing-field-initializers: -Wextra flags partial aggregate init
        # even when the omitted trailing members are value-initialized, which is
        # well-defined and used intentionally (e.g. optional struct fields left
        # empty). Silencing only this sub-warning keeps the high-signal rest.
        set(_cppmcp_warn_flags
            -Wall -Wextra -Wpedantic -Wshadow -Wno-missing-field-initializers)
        if(CPPMCP_WERROR)
            list(APPEND _cppmcp_warn_flags -Werror)
        endif()
    endif()
    target_compile_options(${target} PRIVATE ${_cppmcp_warn_flags})
endfunction()
