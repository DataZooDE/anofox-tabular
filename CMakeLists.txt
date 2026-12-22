cmake_minimum_required(VERSION 3.10...3.29)

set(TARGET_NAME anofox_tabular)
set(EXTENSION_NAME ${TARGET_NAME}_extension)
set(LOADABLE_EXTENSION_NAME ${TARGET_NAME}_loadable_extension)

project(${TARGET_NAME} LANGUAGES C CXX)
include_directories(src/include)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Set CMake policy to suppress FindBoost warning
if(POLICY CMP0167)
  cmake_policy(SET CMP0167 NEW)
endif()

# --- Dependencies ---

# pkg-config is needed for some dependencies (libpostal, sentencepiece fallback)
find_package(PkgConfig)

# Lightweight deps via vcpkg
include(CMakeFindDependencyMacro)
find_package(spdlog CONFIG REQUIRED)
find_package(c-ares CONFIG REQUIRED)
find_package(CURL CONFIG REQUIRED)

# Shared CPU ggml adapter, compiled into both extension targets.
include(${CMAKE_CURRENT_SOURCE_DIR}/vendor/anofox-ggml-adapter/cmake/anofox_ggml_adapter.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_ner_resources.cmake)
add_compile_definitions(HAVE_NER_GGML=1)
set(SENTENCEPIECE_FOUND FALSE)

# Libphonenumber: Custom implementation (no external dependency)

# Libpostal via pkg-config (system-installed, CI preferred)
# Note: libpostal is NOT supported on Windows - postal module will be disabled

# Libpostal is installed by configure_ci (Makefile) before CMake runs.
# The install script (scripts/install-deps-ci.sh) builds from source with -fPIC
# and installs to /usr/local for both Alpine (musl) and Ubuntu (glibc).
#
# In multi-container CI workflows, configure_ci runs in one container and CMake
# in another whose /usr/local is empty again. configure_ci therefore keeps the
# library in build/.ci-deps/libpostal (shared workspace), which is searched
# below; running the install script from CMake is the last resort.
#
# Linux CI builds must contain the postal module: there a missing libpostal is
# a fatal error, not a warning, so it cannot drop out of a release unnoticed.
# ANOFOX_REQUIRE_LIBPOSTAL=1 asks for the same outside CI.
set(ANOFOX_LIBPOSTAL_CI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/.ci-deps/libpostal")
if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    set(ANOFOX_LIBPOSTAL_LINUX TRUE)
else()
    set(ANOFOX_LIBPOSTAL_LINUX FALSE)
endif()

# ANOFOX_TABULAR_NO_LIBPOSTAL=1 builds without the postal module and skips the
# search, including the from-source fallback below (a libpostal build downloads
# ~2 GB of model data). Used by CI jobs that test other parts of the extension.
if(DEFINED ENV{ANOFOX_TABULAR_NO_LIBPOSTAL} AND "$ENV{ANOFOX_TABULAR_NO_LIBPOSTAL}" STREQUAL "1")
    message(STATUS "libpostal: skipped (ANOFOX_TABULAR_NO_LIBPOSTAL=1)")
    set(LIBPOSTAL_FOUND FALSE)
# Check for source build in /usr/local (standard install location)
elseif(EXISTS "/usr/local/lib/libpostal.a" AND EXISTS "/usr/local/include/libpostal/libpostal.h")
    message(STATUS "Found libpostal in /usr/local (static library with -fPIC)")
    set(LIBPOSTAL_LDFLAGS "/usr/local/lib/libpostal.a")
    set(LIBPOSTAL_INCLUDE_DIRS "/usr/local/include")
    set(LIBPOSTAL_FOUND TRUE)
# Linux CI: the copy configure_ci kept in the shared workspace
elseif(ANOFOX_LIBPOSTAL_LINUX AND EXISTS "${ANOFOX_LIBPOSTAL_CI_DIR}/lib/libpostal.a"
       AND EXISTS "${ANOFOX_LIBPOSTAL_CI_DIR}/include/libpostal/libpostal.h")
    message(STATUS "Found libpostal in ${ANOFOX_LIBPOSTAL_CI_DIR} (kept by configure_ci)")
    set(LIBPOSTAL_LDFLAGS "${ANOFOX_LIBPOSTAL_CI_DIR}/lib/libpostal.a")
    set(LIBPOSTAL_INCLUDE_DIRS "${ANOFOX_LIBPOSTAL_CI_DIR}/include")
    set(LIBPOSTAL_FOUND TRUE)
# Fallback: Check Alpine system package location (if install script changes)
elseif(EXISTS "/usr/lib/libpostal.a" AND EXISTS "/usr/include/libpostal/libpostal.h")
    message(STATUS "Found libpostal in /usr/lib (static library)")
    set(LIBPOSTAL_LDFLAGS "/usr/lib/libpostal.a")
    set(LIBPOSTAL_INCLUDE_DIRS "/usr/include")
    set(LIBPOSTAL_FOUND TRUE)
else()
    # Try pkg-config (if available)
    if(PkgConfig_FOUND)
        pkg_check_modules(LIBPOSTAL libpostal)
        if(LIBPOSTAL_FOUND)
            message(STATUS "Found libpostal via pkg-config")
        endif()
    endif()

    if(NOT LIBPOSTAL_FOUND)
        # Last resort: run the install script from CMake
        # This handles multi-container CI where configure_ci runs in different container
        message(STATUS "libpostal not found, running install script from CMake...")
        execute_process(
            COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/install-deps-ci.sh
            RESULT_VARIABLE INSTALL_RESULT
            OUTPUT_VARIABLE INSTALL_OUTPUT
            ERROR_VARIABLE INSTALL_ERROR
        )

        if(INSTALL_RESULT EQUAL 0)
            message(STATUS "Install script completed, rechecking for libpostal...")
            # Check again after installation
            if(EXISTS "/usr/local/lib/libpostal.a" AND EXISTS "/usr/local/include/libpostal/libpostal.h")
                message(STATUS "Found libpostal in /usr/local after installation")
                set(LIBPOSTAL_LDFLAGS "/usr/local/lib/libpostal.a")
                set(LIBPOSTAL_INCLUDE_DIRS "/usr/local/include")
                set(LIBPOSTAL_FOUND TRUE)
            elseif(EXISTS "/usr/lib/libpostal.a" AND EXISTS "/usr/include/libpostal/libpostal.h")
                message(STATUS "Found libpostal in /usr/lib after installation")
                set(LIBPOSTAL_LDFLAGS "/usr/lib/libpostal.a")
                set(LIBPOSTAL_INCLUDE_DIRS "/usr/include")
                set(LIBPOSTAL_FOUND TRUE)
            endif()
        else()
            message(STATUS "libpostal install script failed (exit code: ${INSTALL_RESULT})\n"
                           "--- stdout ---\n${INSTALL_OUTPUT}\n--- stderr ---\n${INSTALL_ERROR}")
        endif()

        if(NOT LIBPOSTAL_FOUND)
            set(LIBPOSTAL_FOUND FALSE)
            # LINUX_CI_IN_DOCKER=0 marks the CI host outside the build container,
            # where the install script deliberately installs nothing.
            if(ANOFOX_LIBPOSTAL_LINUX AND NOT "$ENV{LINUX_CI_IN_DOCKER}" STREQUAL "0"
               AND ("$ENV{CI}" STREQUAL "true" OR "$ENV{GITHUB_ACTIONS}" STREQUAL "true"
                    OR "$ENV{LINUX_CI_IN_DOCKER}" STREQUAL "1"
                    OR "$ENV{ANOFOX_REQUIRE_LIBPOSTAL}" STREQUAL "1"))
                message(FATAL_ERROR "libpostal is required on Linux CI builds, but it was not found and "
                                    "scripts/install-deps-ci.sh did not provide it (exit code: ${INSTALL_RESULT}). "
                                    "Without it the extension would ship without the postal module. "
                                    "Set ANOFOX_TABULAR_NO_LIBPOSTAL=1 to build without the postal module on purpose.")
            else()
                # macOS, Windows, WASM and local Linux builds: libpostal is optional
                message(WARNING "libpostal not found (install script exit code: ${INSTALL_RESULT}) - postal module will be disabled")
            endif()
        endif()
    endif()
endif()

# Set HAVE_LIBPOSTAL define for conditional compilation. The marker tells the
# Makefile test targets whether this build has the postal module (POSTAL_AVAILABLE).
set(ANOFOX_POSTAL_MARKER "${CMAKE_BINARY_DIR}/anofox_postal_enabled.marker")
if(LIBPOSTAL_FOUND)
    message(STATUS "libpostal support: ENABLED")
    add_compile_definitions(HAVE_LIBPOSTAL=1)
    file(WRITE "${ANOFOX_POSTAL_MARKER}" "${LIBPOSTAL_LDFLAGS}\n")
else()
    message(STATUS "libpostal support: DISABLED (postal module functions will not be available)")
    add_compile_definitions(HAVE_LIBPOSTAL=0)
    file(REMOVE "${ANOFOX_POSTAL_MARKER}")
endif()

# --- Telemetry ---
# Build telemetry as OBJECT library to avoid link order issues with DuckDB symbols
# The telemetry library uses DuckDB's StringUtil::Format which depends on exception symbols
find_package(OpenSSL REQUIRED)

add_library(posthog_telemetry_obj OBJECT
    ${CMAKE_CURRENT_SOURCE_DIR}/posthog-telemetry/src/telemetry.cpp
)

target_include_directories(posthog_telemetry_obj PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/posthog-telemetry/include
    ${CMAKE_CURRENT_SOURCE_DIR}/duckdb/src/include
    ${CMAKE_CURRENT_SOURCE_DIR}/duckdb/third_party
    ${CMAKE_CURRENT_SOURCE_DIR}/duckdb/third_party/httplib
    ${OPENSSL_INCLUDE_DIR}
)

target_compile_features(posthog_telemetry_obj PUBLIC cxx_std_17)

# --- Build ---

set(EXTENSION_SOURCES
        ${ANOFOX_GGML_ADAPTER_SOURCES}
        ${NER_BUNDLED_RESOURCES_SRC}
        src/anofox_tabular_extension.cpp
        src/anofox_diff.cpp
        src/anofox_postal.cpp
        src/anofox_phonenumber.cpp
        src/anofox_phonenumber_metadata.cpp
        src/anofox_email.cpp
        src/anofox_email_dns.cpp
        src/anofox_email_smtp.cpp
        src/anofox_metric.cpp
        src/anofox_check.cpp
        src/anofox_check_suite.cpp
        src/anofox_contract.cpp
        src/anofox_peg_dialect.cpp
        src/anofox_profile.cpp
        src/anofox_sql_utils.cpp
        src/anofox_id_column.cpp
        src/anofox_isolation_forest.cpp
        src/anofox_dbscan.cpp
        src/anofox_outlier_tree.cpp
        src/anofox_money.cpp
        src/anofox_money_currency.cpp
        src/anofox_vat.cpp
        src/anofox_vat_country.cpp
        src/anofox_vat_checksum.cpp
        src/anofox_pii.cpp
        src/anofox_pii_recognizers_extra.cpp
        src/anofox_pii_names.cpp
        src/anofox_text_runtime.cpp
        src/anofox_text.cpp
        src/anofox_ner.cpp
        src/anofox_tokenizer_unigram.cpp
        src/anofox_text_embed.cpp
        src/anofox_text_embed_sql.cpp
        src/anofox_text_match_records.cpp
        src/anofox_text_dedupe_plan.cpp
        src/anofox_text_dedupe_execution.cpp
        src/anofox_text_dedupe.cpp
        src/anofox_text_match.cpp
        src/include/anofox_text_match.hpp
        src/anofox_text_catalogue.cpp
        src/anofox_text_numbers.cpp
        src/anofox_text_extract.cpp
        src/anofox_text_extract_sql.cpp
        src/anofox_ner_ggml.cpp
        src/anofox_curl_ca.cpp
)

# Exact catalogue scores use one summation order across all block/worker paths.
if(MSVC)
    set_source_files_properties(
        src/anofox_text_catalogue.cpp
        src/anofox_text_dedupe_execution.cpp
        test/cpp/test_text_numbers.cpp
        test/cpp/test_text_dedupe.cpp
        test/cpp/test_text_dedupe_storage.cpp
        test/cpp/test_text_dedupe_kernel.cpp
        PROPERTIES COMPILE_FLAGS "/fp:strict")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(
        src/anofox_text_catalogue.cpp
        src/anofox_text_dedupe_execution.cpp
        test/cpp/test_text_numbers.cpp
        test/cpp/test_text_dedupe.cpp
        test/cpp/test_text_dedupe_storage.cpp
        test/cpp/test_text_dedupe_kernel.cpp
        PROPERTIES COMPILE_FLAGS "-fno-fast-math -ffp-contract=off")
endif()

add_library(anofox_trace_obj OBJECT src/anofox_trace.cpp)
set_property(TARGET anofox_trace_obj PROPERTY INCLUDE_DIRECTORIES "")
target_include_directories(anofox_trace_obj PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/include)

# Feedback banner (header-only). Telemetry ON so a printed banner counts as a
# banner_shown event through the instance configured above. The include path is
# global rather than via target_link_libraries: DuckDB's extension macros do not
# reliably propagate an INTERFACE include (see anofox-forecast, where that cost
# a build).
set(DATAZOO_BANNER_TELEMETRY ON CACHE BOOL "" FORCE)
set(DATAZOO_BANNER_TELEMETRY_INCLUDE_DIR
    ${CMAKE_CURRENT_SOURCE_DIR}/posthog-telemetry/include CACHE PATH "" FORCE)
add_subdirectory(datazoo-banner)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/datazoo-banner/include)

# One source tree for DuckDB v1.5.6 and 2.0: API differences sit behind the
# header-only duckdb-compat helpers (namespace duckdb_compat, see
# docs/UPDATING.md). Include path only - never target_link_libraries: DuckDB
# exports the extension targets, and an interface library outside that export
# set fails the generate step.
add_subdirectory(duckdb-compat)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/duckdb-compat/include)

build_static_extension(${TARGET_NAME} ${EXTENSION_SOURCES})
build_loadable_extension(${TARGET_NAME} " " ${EXTENSION_SOURCES})

# The sources and duckdb-compat need C++17. DuckDB sets CMAKE_CXX_STANDARD 11
# for its own targets; GCC's default happens to be newer, but Apple Clang and
# Emscripten then compile as C++11.
target_compile_features(${EXTENSION_NAME} PRIVATE cxx_std_17)
target_compile_features(${LOADABLE_EXTENSION_NAME} PRIVATE cxx_std_17)

target_sources(${EXTENSION_NAME} PRIVATE $<TARGET_OBJECTS:anofox_trace_obj>)
target_sources(${LOADABLE_EXTENSION_NAME} PRIVATE $<TARGET_OBJECTS:anofox_trace_obj>)

# Add telemetry objects to both extension targets
target_sources(${EXTENSION_NAME} PRIVATE $<TARGET_OBJECTS:posthog_telemetry_obj>)
target_sources(${LOADABLE_EXTENSION_NAME} PRIVATE $<TARGET_OBJECTS:posthog_telemetry_obj>)

# Add telemetry include path for telemetry.hpp header
target_include_directories(${EXTENSION_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/posthog-telemetry/include)
target_include_directories(${LOADABLE_EXTENSION_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/posthog-telemetry/include)


# --- Linking ---

# Link dependencies
target_link_libraries(${EXTENSION_NAME}
    c-ares::cares
    spdlog::spdlog_header_only
    CURL::libcurl
    ${LIBPOSTAL_LDFLAGS}
    OpenSSL::SSL
    OpenSSL::Crypto
)

target_link_libraries(${EXTENSION_NAME} anofox_ggml)
add_dependencies(${EXTENSION_NAME} ggml)

# Link SentencePiece for multilingual tokenization (if available)
if(SENTENCEPIECE_FOUND)
    if(sentencepiece_FOUND)
        target_link_libraries(${EXTENSION_NAME} sentencepiece)
    else()
        target_link_libraries(${EXTENSION_NAME} ${SENTENCEPIECE_LDFLAGS})
        target_include_directories(${EXTENSION_NAME} PRIVATE ${SENTENCEPIECE_INCLUDE_DIRS})
    endif()
endif()

# Add include directories from dependencies
target_include_directories(${EXTENSION_NAME} PRIVATE
    ${LIBPOSTAL_INCLUDE_DIRS}
)
# spdlog configuration is handled by the header-only target
# No need to manually define SPDLOG_* flags; spdlog_header_only sets them correctly
get_target_property(SPDLOG_INTERFACE_INCLUDES spdlog::spdlog_header_only INTERFACE_INCLUDE_DIRECTORIES)
if(SPDLOG_INTERFACE_INCLUDES)
    list(GET SPDLOG_INTERFACE_INCLUDES 0 SPDLOG_PRIMARY_INCLUDE)
    if(SPDLOG_PRIMARY_INCLUDE)
        target_include_directories(${EXTENSION_NAME} BEFORE PRIVATE "${SPDLOG_PRIMARY_INCLUDE}/spdlog/fmt/bundled")
        target_include_directories(${LOADABLE_EXTENSION_NAME} BEFORE PRIVATE "${SPDLOG_PRIMARY_INCLUDE}/spdlog/fmt/bundled")
        target_include_directories(anofox_trace_obj PRIVATE "${SPDLOG_PRIMARY_INCLUDE}" "${SPDLOG_PRIMARY_INCLUDE}/spdlog/fmt/bundled" ${CMAKE_CURRENT_SOURCE_DIR}/src/include)
    endif()
endif()
target_link_libraries(${LOADABLE_EXTENSION_NAME}
    c-ares::cares
    spdlog::spdlog_header_only
    CURL::libcurl
    ${LIBPOSTAL_LDFLAGS}
    OpenSSL::SSL
    OpenSSL::Crypto
)

target_link_libraries(${LOADABLE_EXTENSION_NAME} anofox_ggml)
add_dependencies(${LOADABLE_EXTENSION_NAME} ggml)

# Link SentencePiece for multilingual tokenization (if available)
if(SENTENCEPIECE_FOUND)
    if(sentencepiece_FOUND)
        target_link_libraries(${LOADABLE_EXTENSION_NAME} sentencepiece)
    else()
        target_link_libraries(${LOADABLE_EXTENSION_NAME} ${SENTENCEPIECE_LDFLAGS})
        target_include_directories(${LOADABLE_EXTENSION_NAME} PRIVATE ${SENTENCEPIECE_INCLUDE_DIRS})
    endif()
endif()

# Add include directories from dependencies
target_include_directories(${LOADABLE_EXTENSION_NAME} PRIVATE
    ${LIBPOSTAL_INCLUDE_DIRS}
)

# posthog-telemetry reads the machine id from the IORegistry on macOS
# (IORegistryEntryFromPath et al.), which requires linking IOKit explicitly.
# DuckDB 2.0's httplib (used by posthog-telemetry) reads the macOS keychain
# when built with OpenSSL, which needs Security.
if(APPLE)
    target_link_libraries(${EXTENSION_NAME} "-framework IOKit" "-framework CoreFoundation" "-framework Security")
    target_link_libraries(${LOADABLE_EXTENSION_NAME} "-framework IOKit" "-framework CoreFoundation" "-framework Security")
endif()

# Work around GCC 14 COMDAT vs non-COMDAT conflict on Linux for DuckDB v1.5+.
# DuckDB compiles with C++11 (setting static constexpr defs as non-COMDAT), while
# this extension uses C++17 (GCC 14 emits COMDAT for the same inline constexpr
# members in DuckDB headers). The linker rejects both definitions as duplicates.
# --allow-multiple-definition silences this harmless ODR quirk on Linux.
if(UNIX AND NOT APPLE)
    # PUBLIC so the flag propagates to the duckdb CLI binary that links this static library
    target_link_options(${EXTENSION_NAME} PUBLIC -Wl,--allow-multiple-definition)
    target_link_options(${LOADABLE_EXTENSION_NAME} PRIVATE -Wl,--allow-multiple-definition)
endif()

# --- C++ unit tests (Catch2, compiled into DuckDB's test/unittest binary) ---

# This CMakeLists is processed via add_subdirectory() from the DuckDB build
# before duckdb/test/ creates the `unittest` target, so the test sources are
# registered through a call deferred to the end of the top-level (DuckDB)
# directory scope. The tests are compiled as an OBJECT library so that the
# Catch2 auto-registration translation units are linked into the unittest
# binary directly (archive members without referenced symbols would be
# dropped by the linker).
#
# Note: not gated on ENABLE_UNITTEST_CPP_TESTS — that option only controls
# DuckDB's own C++ test subdirectories (extension-ci-tools disables it), while
# these tests belong to this extension and should always ship with `unittest`.
if(NOT CLANG_TIDY AND NOT EMSCRIPTEN AND CMAKE_VERSION VERSION_GREATER_EQUAL "3.19")
    add_library(anofox_tabular_unittest_tests OBJECT
        test/cpp/test_anofox_dbscan.cpp
        test/cpp/test_anofox_isolation_forest.cpp
        test/cpp/test_anofox_outlier_tree.cpp
        test/cpp/test_email_internal.cpp
        test/cpp/test_curl_ca.cpp
        test/cpp/test_pii_name_dictionary.cpp
        test/cpp/test_postal_path.cpp
        test/cpp/test_ner_vocab.cpp
        test/cpp/test_tokenizer_unigram.cpp
        test/cpp/test_text_embed.cpp
        test/cpp/test_text_numbers.cpp
        test/cpp/test_text_match_material_z.cpp
        test/cpp/test_text_catalogue_sql.cpp
        test/cpp/test_text_dedupe.cpp
        test/cpp/test_text_dedupe_formula.cpp
        test/cpp/test_text_dedupe_storage.cpp
        test/cpp/test_text_dedupe_kernel.cpp
        test/cpp/test_text_runtime.cpp
        test/cpp/test_text_extract.cpp
        test/cpp/test_ner_fp32_parity.cpp
        test/cpp/test_ner_batch_coalescing.cpp
        test/cpp/test_tabular_peg_dialect.cpp
    )
    target_compile_definitions(anofox_tabular_unittest_tests PRIVATE ANOFOX_TEXT_EXTRACT_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/test/data/text_extract")
    target_compile_features(anofox_tabular_unittest_tests PRIVATE cxx_std_17)
    target_compile_definitions(anofox_tabular_unittest_tests PRIVATE ANOFOX_CATALOGUE_SQL_TEST="${CMAKE_CURRENT_SOURCE_DIR}/test/sql/anofox_text_catalogue_deterministic.slt")
    target_include_directories(anofox_tabular_unittest_tests PRIVATE ${CMAKE_SOURCE_DIR}/test/sqlite ${CMAKE_SOURCE_DIR}/test/include)
    target_compile_definitions(anofox_tabular_unittest_tests PRIVATE ANOFOX_TEXT_EMBED_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/test/data/text_embed")
    target_compile_definitions(anofox_tabular_unittest_tests PRIVATE ANOFOX_TEXT_NUMBERS_GOLDEN="${CMAKE_CURRENT_SOURCE_DIR}/test/data/text_numbers/development.golden")
    target_include_directories(anofox_tabular_unittest_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/vendor/anofox-ggml-adapter/include)
    target_include_directories(anofox_tabular_unittest_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/include
        ${CMAKE_SOURCE_DIR}/third_party/catch
        ${CMAKE_SOURCE_DIR}/third_party/yyjson/include
    )
    # Propagate DuckDB's include directories (compile-time usage requirements
    # only — the objects are linked into unittest, which links duckdb itself).
    target_link_libraries(anofox_tabular_unittest_tests PRIVATE duckdb_static OpenSSL::Crypto)

    function(anofox_tabular_register_cpp_tests)
        if(TARGET unittest)
            target_sources(unittest PRIVATE $<TARGET_OBJECTS:anofox_tabular_unittest_tests>)
            # The tests call extension internals (DBSCAN, IsolationForest, the
            # email helpers). DuckDB 2.0 no longer links out-of-tree extensions
            # into unittest, so link the static extension here; on v1.5.6 it is
            # already on the link line and the linker takes each archive member
            # once. (Named literally: this runs deferred in DuckDB's top-level
            # directory scope, where EXTENSION_NAME is not set.)
            target_link_libraries(unittest anofox_tabular_extension)
        endif()
    endfunction()
    cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL anofox_tabular_register_cpp_tests)
endif()

# --- C++ unit tests (standalone Catch2 binary) ---

# Standalone Catch2 unit test binary for extension-internal data structures
# (e.g. the NER LRU cache). Uses the Catch2 header bundled with DuckDB.
# Run: ./build/<config>/extension/anofox_tabular/anofox_tabular_cpp_tests
#
# Not built on Windows/MSVC: these tests pull in DuckDB types through the
# anofox headers (e.g. LogicalType/Value via the NER LRU cache), and MSVC
# eagerly emits "default constructor closures" that reference DuckDB's
# out-of-line symbols, so the standalone executable fails to link (LNK2019).
# GCC/clang never reference those symbols here, so it links on Linux/macOS.
# On Linux and macOS it runs with `make test` (and test_debug / test_reldebug),
# hence in the distribution matrix, with `make test_cpp` on its own, and as a
# step of Next20Tests.yml; a missing binary fails there. The tests' logic is
# platform-independent, so skipping Windows loses little coverage.
set(DUCKDB_CATCH_DIR "${CMAKE_CURRENT_SOURCE_DIR}/duckdb/third_party/catch")
if(NOT EXISTS "${DUCKDB_CATCH_DIR}/catch.hpp")
    # Built from within the DuckDB build tree (extension template): the top-level
    # CMake project is DuckDB itself
    set(DUCKDB_CATCH_DIR "${CMAKE_SOURCE_DIR}/third_party/catch")
endif()
if(NOT WIN32 AND EXISTS "${DUCKDB_CATCH_DIR}/catch.hpp")
    add_executable(anofox_tabular_cpp_tests
        test/cpp/test_ner_lru_cache.cpp
        test/cpp/test_ner_input_bounding.cpp
        test/cpp/test_anofox_raii.cpp
    )
    target_include_directories(anofox_tabular_cpp_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/include
        ${DUCKDB_CATCH_DIR}
    )
    find_package(Threads REQUIRED)
    target_link_libraries(anofox_tabular_cpp_tests PRIVATE Threads::Threads)
elseif(WIN32)
    message(STATUS "Skipping standalone anofox_tabular_cpp_tests on Windows (MSVC link limitation)")
else()
    message(STATUS "Catch2 header not found - skipping anofox_tabular_cpp_tests")
endif()

# --- Installation ---

# Explicit developer target: replay original fp32 logits through the production
# tokenizer, BIO merge and public PII span rules. Not shipped with the extension.
if(NOT EMSCRIPTEN)
    add_executable(anofox_ner_reference EXCLUDE_FROM_ALL bench/ner/reference_replay.cpp)
    target_compile_features(anofox_ner_reference PRIVATE cxx_std_17)
    target_link_libraries(anofox_ner_reference PRIVATE anofox_tabular_extension duckdb_static)
endif()

install(
  TARGETS ${EXTENSION_NAME}
  EXPORT "${DUCKDB_EXPORT_SET}"
  LIBRARY DESTINATION "${INSTALL_LIB_DIR}"
  ARCHIVE DESTINATION "${INSTALL_LIB_DIR}")

install(
  TARGETS ${LOADABLE_EXTENSION_NAME}
  LIBRARY DESTINATION "${INSTALL_LIB_DIR}"
  ARCHIVE DESTINATION "${INSTALL_LIB_DIR}")
