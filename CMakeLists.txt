cmake_minimum_required(VERSION 3.16)

project(simcm
    VERSION 1.0.0
    DESCRIPTION "SIM card contact manager"
    LANGUAGES CXX
)

# ---------------------------------------------------------------------------
# C++ standard
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# Compilation database for clangd / IDE tooling
# ---------------------------------------------------------------------------
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---------------------------------------------------------------------------
# Compiler warnings
# ---------------------------------------------------------------------------
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(
        -Wall
        -Wextra
        -Wpedantic
        -Wno-unused-parameter
    )
endif()

# ---------------------------------------------------------------------------
# Feature-test macros
#
# _DEFAULT_SOURCE exposes POSIX.1-2008 + BSD extensions in glibc headers,
# including explicit_bzero() declared in <strings.h>.  Must be set before
# any system header is included, so it is passed as a compiler definition
# rather than added inside individual source files.
# ---------------------------------------------------------------------------
add_compile_definitions(_DEFAULT_SOURCE)

# ---------------------------------------------------------------------------
# Host architecture detection
#
# CMAKE_SIZEOF_VOID_P == 8  →  64-bit host: build simcm (64-bit) + simcm32 (-m32)
# CMAKE_SIZEOF_VOID_P == 4  →  32-bit host: build simcm32 (native) only
# ---------------------------------------------------------------------------
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(HOST_IS_64BIT TRUE)
else()
    set(HOST_IS_64BIT FALSE)
endif()

# ---------------------------------------------------------------------------
# Version header - generated from src/version.hpp.in so that the version
# string in messages.cpp stays in sync with the CMake project version.
# ---------------------------------------------------------------------------
configure_file(
    "${CMAKE_SOURCE_DIR}/src/version.hpp.in"
    "${CMAKE_BINARY_DIR}/generated/version.hpp"
    @ONLY
)

# ---------------------------------------------------------------------------
# Find pcsclite via pkg-config (64-bit / native)
# ---------------------------------------------------------------------------
find_package(PkgConfig REQUIRED)
pkg_check_modules(PCSC REQUIRED libpcsclite)

# ---------------------------------------------------------------------------
# Source files (all .cpp files under src/)
# ---------------------------------------------------------------------------
set(SIMCM_SOURCES
    src/main.cpp
    src/messages.cpp
    src/pcsc_manager.cpp
    src/sim_filesystem.cpp
    src/sim_encoding_bcd.cpp
    src/sim_encoding_gsm7.cpp
    src/sim_encoding_ucs2.cpp
    src/sim_adn_record.cpp
    src/sim_phonebook.cpp
    src/transliteration.cpp
    src/csv_handler.cpp
)

# ---------------------------------------------------------------------------
# GNUInstallDirs (needed by both install rules and compile definitions)
# ---------------------------------------------------------------------------
include(GNUInstallDirs)

# ---------------------------------------------------------------------------
# 64-bit target - only on a 64-bit host
# ---------------------------------------------------------------------------
if(HOST_IS_64BIT)
    add_executable(simcm ${SIMCM_SOURCES})

    target_include_directories(simcm PRIVATE
        src/
        third_party/
        ${CMAKE_BINARY_DIR}/generated
    )

    target_include_directories(simcm SYSTEM PRIVATE
        ${PCSC_INCLUDE_DIRS}
    )

    target_compile_options(simcm PRIVATE ${PCSC_CFLAGS_OTHER})

    target_compile_definitions(simcm PRIVATE
        SIMCM_INSTALL_MESSAGES_DIR="${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/simcm/messages"
    )

    target_link_libraries(simcm PRIVATE
        ${PCSC_LIBRARIES}
    )

    # Copy messages/ next to the 64-bit binary after each build.
    add_custom_command(TARGET simcm POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/messages"
            "$<TARGET_FILE_DIR:simcm>/messages"
        COMMENT "Copying message files to build directory (simcm)"
    )

    install(TARGETS simcm
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
endif()

# ---------------------------------------------------------------------------
# 32-bit target - always built
#   • On a 64-bit host: cross-compiled with -m32; links against lib32 pcsclite.
#   • On a 32-bit host: native build; links against the normal pcsclite.
# ---------------------------------------------------------------------------
add_executable(simcm32 ${SIMCM_SOURCES})

target_include_directories(simcm32 PRIVATE
    src/
    third_party/
    ${CMAKE_BINARY_DIR}/generated
)

target_include_directories(simcm32 SYSTEM PRIVATE
    ${PCSC_INCLUDE_DIRS}
)

if(HOST_IS_64BIT)
    # Cross-compile flags; pkg-config returns 64-bit paths so link by name only.
    target_compile_options(simcm32 PRIVATE
        ${PCSC_CFLAGS_OTHER}
        -m32
    )
    target_link_options(simcm32 PRIVATE -m32)
    target_link_libraries(simcm32 PRIVATE -lpcsclite)
else()
    # Native 32-bit build - use the pkg-config flags directly.
    target_compile_options(simcm32 PRIVATE ${PCSC_CFLAGS_OTHER})
    target_link_libraries(simcm32 PRIVATE ${PCSC_LIBRARIES})
endif()

target_compile_definitions(simcm32 PRIVATE
    SIMCM_INSTALL_MESSAGES_DIR="${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/simcm/messages"
)

set_target_properties(simcm32 PROPERTIES OUTPUT_NAME simcm32)

# Copy messages/ next to the 32-bit binary after each build.
add_custom_command(TARGET simcm32 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/messages"
        "$<TARGET_FILE_DIR:simcm32>/messages"
    COMMENT "Copying message files to build directory (simcm32)"
)

install(TARGETS simcm32
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

# ---------------------------------------------------------------------------
# Shared install rules (messages + bash completion)
# ---------------------------------------------------------------------------
install(DIRECTORY messages/
    DESTINATION ${CMAKE_INSTALL_DATADIR}/simcm/messages
)

# Bash completion - one script, symlink covers simcm32 as well.
set(BASH_COMPLETION_INSTALL_DIR
    "${CMAKE_INSTALL_DATADIR}/bash-completion/completions")

install(FILES completion/simcm.bash
    DESTINATION "${BASH_COMPLETION_INSTALL_DIR}"
    RENAME simcm
)

install(CODE "
    set(_dest \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${BASH_COMPLETION_INSTALL_DIR}\")
    set(_link \"\${_dest}/simcm32\")
    set(_target \"simcm\")
    message(STATUS \"Installing: \${_link} -> \${_target}\")
    file(CREATE_LINK \"\${_target}\" \"\${_link}\" SYMBOLIC)
")

# ---------------------------------------------------------------------------
# Doxygen target (optional)
# ---------------------------------------------------------------------------
find_package(Doxygen OPTIONAL_COMPONENTS dot)

if(DOXYGEN_FOUND)
    configure_file(
        "${CMAKE_SOURCE_DIR}/Doxyfile.in"
        "${CMAKE_BINARY_DIR}/Doxyfile"
        @ONLY
    )
    file(MAKE_DIRECTORY "${CMAKE_SOURCE_DIR}/docs/doxygen")
    add_custom_target(docs
        COMMAND ${DOXYGEN_EXECUTABLE} "${CMAKE_BINARY_DIR}/Doxyfile"
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        COMMENT "Generating API documentation with Doxygen"
        VERBATIM
    )
endif()

# ---------------------------------------------------------------------------
# Tests - GoogleTest via FetchContent
#
# simcm_tests is always built as a native binary (matching the host word size)
# so that it can run directly on the build machine.
# ---------------------------------------------------------------------------
option(BUILD_TESTS "Build unit tests" ON)

if(BUILD_TESTS)
    include(FetchContent)
    FetchContent_Declare(
        googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG        b514bdc898e2951020cbdca1304b75f5950d1f59  # v1.17.0
    )
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    enable_testing()

    # Source files shared with tests (everything except main.cpp and pcsc_manager.cpp)
    set(SIMCM_LIB_SOURCES
        src/messages.cpp
        src/sim_filesystem.cpp
        src/sim_encoding_bcd.cpp
        src/sim_encoding_gsm7.cpp
        src/sim_encoding_ucs2.cpp
        src/sim_adn_record.cpp
        src/sim_phonebook.cpp
        src/transliteration.cpp
        src/csv_handler.cpp
    )

    set(SIMCM_TEST_SOURCES
        ${SIMCM_LIB_SOURCES}
        test/pcsc_types_stub.cpp
        test/test_bcd_encoding.cpp
        test/test_gsm7bit_encoding.cpp
        test/test_ucs2_encoding.cpp
        test/test_fci_parsing.cpp
        test/test_csv_handler.cpp
        test/test_sim_filesystem.cpp
        test/test_phonebook_integration.cpp
        test/test_messages.cpp
        test/test_national_chars.cpp
    )

    add_executable(simcm_tests ${SIMCM_TEST_SOURCES})

    # test/ include dir FIRST so pcsc_types_stub.hpp wins over any PCSC header
    target_include_directories(simcm_tests PRIVATE
        test/           # pcsc_types_stub.hpp and mock_scard_api.hpp
        src/            # project headers
        third_party/    # csv.hpp
        ${CMAKE_BINARY_DIR}/generated  # version.hpp
    )

    # Force-include the stub header as the very first thing in every TU so
    # that SCARD_S_SUCCESS is defined before iscard_api.hpp is processed and
    # its #ifndef guard prevents pulling in the real <winscard.h>.
    target_compile_options(simcm_tests PRIVATE
        -include "${CMAKE_CURRENT_SOURCE_DIR}/test/pcsc_types_stub.hpp"
    )

    target_compile_definitions(simcm_tests PRIVATE
        TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/test/test_data"
        MESSAGES_DIR="${CMAKE_SOURCE_DIR}/messages"
        SIMCM_TEST_BUILD
    )

    # Do NOT link libpcsclite - stub provides all PCSC symbols
    target_link_libraries(simcm_tests PRIVATE
        GTest::gmock_main
    )

    include(GoogleTest)
    gtest_discover_tests(simcm_tests)
endif()
