cmake_minimum_required(VERSION 3.20)

project(tlps_cpp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
enable_testing()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

message(STATUS "TLPS C++ compiler: ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "TLPS C++ compiler driver: ${CMAKE_CXX_COMPILER}")

if(MSVC)
    set(TLPS_CPP_WARNING_OPTIONS /W4 /permissive-)
else()
    set(TLPS_CPP_WARNING_OPTIONS -Wall -Wextra -Wpedantic -Wconversion)
endif()
string(JOIN " " TLPS_CPP_WARNING_POLICY ${TLPS_CPP_WARNING_OPTIONS})
message(STATUS "TLPS C++ warning policy: ${TLPS_CPP_WARNING_POLICY}")

include(CheckCXXCompilerFlag)
if(MSVC)
    check_cxx_compiler_flag("/fsanitize=address" TLPS_CPP_HAS_ADDRESS_SANITIZER)
    set(TLPS_CPP_HAS_UNDEFINED_SANITIZER FALSE)
    set(TLPS_CPP_HAS_LEAK_SANITIZER FALSE)
else()
    check_cxx_compiler_flag("-fsanitize=address" TLPS_CPP_HAS_ADDRESS_SANITIZER)
    check_cxx_compiler_flag("-fsanitize=undefined" TLPS_CPP_HAS_UNDEFINED_SANITIZER)
    check_cxx_compiler_flag("-fsanitize=leak" TLPS_CPP_HAS_LEAK_SANITIZER)
    check_cxx_compiler_flag("-fsanitize=fuzzer-no-link" TLPS_CPP_HAS_LIBFUZZER)
endif()
if(MSVC)
    set(TLPS_CPP_HAS_LIBFUZZER FALSE)
endif()
find_program(TLPS_CPP_VALGRIND_EXECUTABLE NAMES valgrind)
message(STATUS "TLPS C++ AddressSanitizer flag support: ${TLPS_CPP_HAS_ADDRESS_SANITIZER}")
message(STATUS "TLPS C++ UndefinedBehaviorSanitizer flag support: ${TLPS_CPP_HAS_UNDEFINED_SANITIZER}")
message(STATUS "TLPS C++ LeakSanitizer flag support: ${TLPS_CPP_HAS_LEAK_SANITIZER}")
message(STATUS "TLPS C++ LibFuzzer instrumentation flag support: ${TLPS_CPP_HAS_LIBFUZZER}")
if(TLPS_CPP_VALGRIND_EXECUTABLE)
    message(STATUS "TLPS C++ Valgrind executable: ${TLPS_CPP_VALGRIND_EXECUTABLE}")
else()
    message(STATUS "TLPS C++ Valgrind executable: not found")
endif()

function(tlps_cpp_enable_warnings target)
    target_compile_options(${target} PRIVATE ${TLPS_CPP_WARNING_OPTIONS})
endfunction()

add_library(tlps_cpp
    budget.cpp
    diagnostic.cpp
    number.cpp
    document.cpp
    native_builder.cpp
    syntax.cpp
    lexer/source.cpp
    lexer/token.cpp
    lexer/lexer.cpp
    parser/recovery.cpp
    parser/parser.cpp
    ast/ast_builder.cpp
    resolver/resolver.cpp
)
target_compile_features(tlps_cpp PUBLIC cxx_std_20)
target_include_directories(tlps_cpp PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(tlps_cpp PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
set_target_properties(tlps_cpp PROPERTIES CXX_EXTENSIONS OFF)
tlps_cpp_enable_warnings(tlps_cpp)

add_executable(tlps_cpp_api_test tests/api/api_test.cpp)
target_link_libraries(tlps_cpp_api_test PRIVATE tlps_cpp)
add_test(NAME tlps_cpp_api_boundary COMMAND tlps_cpp_api_test)
add_test(NAME tlps_cpp_source_boundary
    COMMAND ${CMAKE_COMMAND} -DCPP_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/api/check_boundary.cmake)

add_executable(tlps_cpp_unit_result tests/unit/result_test.cpp)
target_link_libraries(tlps_cpp_unit_result PRIVATE tlps_cpp)
add_test(NAME tlps_cpp_unit_result COMMAND tlps_cpp_unit_result)

add_executable(tlps_cpp_unit_diagnostic tests/unit/diagnostic_test.cpp)
target_link_libraries(tlps_cpp_unit_diagnostic PRIVATE tlps_cpp)
add_test(NAME tlps_cpp_unit_diagnostic COMMAND tlps_cpp_unit_diagnostic)

add_executable(tlps_cpp_unit_budget tests/unit/budget_test.cpp)
target_link_libraries(tlps_cpp_unit_budget PRIVATE tlps_cpp)
target_include_directories(tlps_cpp_unit_budget PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME tlps_cpp_unit_limits COMMAND tlps_cpp_unit_budget)

add_executable(tlps_cpp_unit_number tests/unit/number_test.cpp)
target_link_libraries(tlps_cpp_unit_number PRIVATE tlps_cpp)
add_test(NAME tlps_cpp_unit_number COMMAND tlps_cpp_unit_number)

add_executable(tlps_cpp_unit_document tests/unit/document_test.cpp)
target_link_libraries(tlps_cpp_unit_document PRIVATE tlps_cpp)
add_test(NAME tlps_cpp_api_views COMMAND tlps_cpp_unit_document)
add_test(NAME tlps_cpp_unit_canonical COMMAND tlps_cpp_unit_document)

add_executable(tlps_cpp_unit_lexer tests/unit/lexer_test.cpp)
target_link_libraries(tlps_cpp_unit_lexer PRIVATE tlps_cpp)
target_include_directories(tlps_cpp_unit_lexer PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME tlps_cpp_unit_lexer COMMAND tlps_cpp_unit_lexer)

add_executable(tlps_cpp_unit_source tests/unit/source_test.cpp)
target_link_libraries(tlps_cpp_unit_source PRIVATE tlps_cpp)
target_include_directories(tlps_cpp_unit_source PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME tlps_cpp_unit_source COMMAND tlps_cpp_unit_source)

add_executable(tlps_cpp_unit_cst tests/unit/cst_test.cpp)
target_link_libraries(tlps_cpp_unit_cst PRIVATE tlps_cpp)
target_include_directories(tlps_cpp_unit_cst PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME tlps_cpp_unit_cst COMMAND tlps_cpp_unit_cst)

add_executable(tlps_cpp_unit_ast tests/unit/ast_test.cpp)
target_link_libraries(tlps_cpp_unit_ast PRIVATE tlps_cpp)
target_include_directories(tlps_cpp_unit_ast PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME tlps_cpp_unit_ast COMMAND tlps_cpp_unit_ast)

add_executable(tlps_cpp_unit_resolver tests/unit/resolver_test.cpp)
target_link_libraries(tlps_cpp_unit_resolver PRIVATE tlps_cpp)
add_test(NAME tlps_cpp_unit_resolve COMMAND tlps_cpp_unit_resolver)
add_test(NAME tlps_cpp_unit_validate COMMAND tlps_cpp_unit_resolver)

add_executable(tlps_cpp_unit_convert tests/unit/convert_test.cpp)
target_link_libraries(tlps_cpp_unit_convert PRIVATE tlps_cpp)
target_include_directories(tlps_cpp_unit_convert PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME tlps_cpp_unit_convert COMMAND tlps_cpp_unit_convert)
add_test(NAME tlps_cpp_unit_traits COMMAND tlps_cpp_unit_convert)
add_test(NAME tlps_cpp_unit_to_value COMMAND tlps_cpp_unit_convert)

function(add_tlps_cpp_example name)
    add_executable(tlps_cpp_example_${name} examples/${name}.cpp)
    target_link_libraries(tlps_cpp_example_${name} PRIVATE tlps_cpp)
endfunction()

add_tlps_cpp_example(introspection)
add_tlps_cpp_example(exact_numbers)
add_tlps_cpp_example(conversion)
add_tlps_cpp_example(unions)
add_tlps_cpp_example(limits)
add_tlps_cpp_example(diagnostics)
add_tlps_cpp_example(canonical)

add_executable(tlps_cpp_fuzz_replay
    fuzz/replay.cpp
    fuzz/replay_main.cpp
)
target_link_libraries(tlps_cpp_fuzz_replay PRIVATE tlps_cpp)
target_include_directories(tlps_cpp_fuzz_replay PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME tlps_cpp_fuzz_replay
    COMMAND tlps_cpp_fuzz_replay ${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures/fuzz)
add_test(NAME tlps_cpp_fuzz_replay_selftest COMMAND tlps_cpp_fuzz_replay --selftest)

set_tests_properties(
    tlps_cpp_fuzz_replay
    tlps_cpp_fuzz_replay_selftest
    PROPERTIES TIMEOUT 60
)

add_executable(tlps_cpp_spec_runner tests/spec/runner.cpp)
target_link_libraries(tlps_cpp_spec_runner PRIVATE tlps_cpp)
function(add_tlps_cpp_spec_test test_name category)
    add_test(NAME ${test_name}
        COMMAND tlps_cpp_spec_runner ${category} ${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures/spec)
endfunction()
add_test(NAME tlps_cpp_spec_runner_selftest
    COMMAND tlps_cpp_spec_runner selftest ${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures/spec)
add_tlps_cpp_spec_test(tlps_cpp_spec_valid valid)
add_tlps_cpp_spec_test(tlps_cpp_spec_invalid invalid)
add_tlps_cpp_spec_test(tlps_cpp_spec_canonical canonical)
add_tlps_cpp_spec_test(tlps_cpp_spec_limits limits)
