# Sanitizer configuration module
# Supports: AddressSanitizer, UndefinedBehaviorSanitizer, ThreadSanitizer, LeakSanitizer, MemorySanitizer

# Options are declared once in the root CMakeOptions.cmake.

if(CLEARTTY_BUILD_FUZZERS)
    if(NOT CMAKE_C_COMPILER_ID STREQUAL "MSVC" OR NOT ENABLE_SANITIZER_ADDRESS)
        message(FATAL_ERROR "The VT fuzz profile requires MSVC with AddressSanitizer")
    endif()
    if(CLEARTTY_BUILD_TESTS OR CLEARTTY_BUILD_APP OR CLEARTTY_BUILD_PACKAGE)
        message(FATAL_ERROR "Select the isolated VT fuzz profile with ordinary tests, app and packaging disabled")
    endif()
endif()

# Global sanitizer setup (applies to all targets)
if(ENABLE_SANITIZER_ADDRESS OR ENABLE_SANITIZER_UNDEFINED OR ENABLE_SANITIZER_LEAK OR 
   ENABLE_SANITIZER_THREAD OR ENABLE_SANITIZER_MEMORY)
    message(STATUS "=== Sanitizers Configuration ===")
    message(STATUS "AddressSanitizer: ${ENABLE_SANITIZER_ADDRESS}")
    message(STATUS "UndefinedBehaviorSanitizer: ${ENABLE_SANITIZER_UNDEFINED}")
    message(STATUS "LeakSanitizer: ${ENABLE_SANITIZER_LEAK}")
    message(STATUS "ThreadSanitizer: ${ENABLE_SANITIZER_THREAD}")
    message(STATUS "MemorySanitizer: ${ENABLE_SANITIZER_MEMORY}")
    message(STATUS "================================")

    if(ENABLE_SANITIZER_THREAD AND (ENABLE_SANITIZER_ADDRESS OR ENABLE_SANITIZER_LEAK OR ENABLE_SANITIZER_MEMORY))
        message(FATAL_ERROR "ThreadSanitizer cannot be combined with AddressSanitizer, LeakSanitizer, or MemorySanitizer")
    endif()

    if(ENABLE_SANITIZER_MEMORY AND (ENABLE_SANITIZER_ADDRESS OR ENABLE_SANITIZER_LEAK OR ENABLE_SANITIZER_THREAD))
        message(FATAL_ERROR "MemorySanitizer cannot be combined with other sanitizers")
    endif()

    set(SANITIZER_COMPILE_FLAGS "")
    set(SANITIZER_LINK_FLAGS "")

    if(CLEARTTY_BUILD_FUZZERS)
        # The compiler adds its /MD-matching libFuzzer default library. Only
        # the dedicated campaign graph owns a libFuzzer-provided main.
        list(APPEND SANITIZER_COMPILE_FLAGS /fsanitize=fuzzer)
    endif()

    if(ENABLE_SANITIZER_ADDRESS)
        if(MSVC)
            list(APPEND SANITIZER_COMPILE_FLAGS /fsanitize=address)
            # Instrumented MSVC objects select the matching runtime through
            # /INFERASANLIBS; /fsanitize is not a link.exe option.
        else()
            list(APPEND SANITIZER_COMPILE_FLAGS -fsanitize=address -fno-omit-frame-pointer -fno-optimize-sibling-calls)
            list(APPEND SANITIZER_LINK_FLAGS -fsanitize=address)
        endif()
    endif()

    if(ENABLE_SANITIZER_UNDEFINED)
        if(MSVC)
            message(FATAL_ERROR "UndefinedBehaviorSanitizer is not supported by MSVC")
        else()
            list(APPEND SANITIZER_COMPILE_FLAGS -fsanitize=undefined -fno-omit-frame-pointer)
            list(APPEND SANITIZER_LINK_FLAGS -fsanitize=undefined)
        endif()
    endif()

    if(ENABLE_SANITIZER_LEAK)
        if(MSVC)
            message(FATAL_ERROR "LeakSanitizer is not supported by MSVC")
        else()
            list(APPEND SANITIZER_COMPILE_FLAGS -fsanitize=leak -fno-omit-frame-pointer)
            list(APPEND SANITIZER_LINK_FLAGS -fsanitize=leak)
        endif()
    endif()

    if(ENABLE_SANITIZER_THREAD)
        if(MSVC)
            message(FATAL_ERROR "ThreadSanitizer is not supported by MSVC")
        else()
            list(APPEND SANITIZER_COMPILE_FLAGS -fsanitize=thread -fno-omit-frame-pointer)
            list(APPEND SANITIZER_LINK_FLAGS -fsanitize=thread)
        endif()
    endif()

    if(ENABLE_SANITIZER_MEMORY)
        if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
            message(FATAL_ERROR "MemorySanitizer is only supported by Clang")
        endif()
        if(MSVC)
            message(FATAL_ERROR "MemorySanitizer is not supported by MSVC")
        else()
            list(APPEND SANITIZER_COMPILE_FLAGS -fsanitize=memory -fno-omit-frame-pointer -fsanitize-memory-track-origins)
            list(APPEND SANITIZER_LINK_FLAGS -fsanitize=memory)
        endif()
    endif()

    if(SANITIZER_COMPILE_FLAGS)
        add_compile_options(${SANITIZER_COMPILE_FLAGS})
        add_link_options(${SANITIZER_LINK_FLAGS})
    endif()

endif()
