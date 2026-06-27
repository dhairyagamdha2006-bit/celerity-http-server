# Each test file is a self-contained executable using the lightweight framework
# in test_framework.hpp, registered with ctest.

function(celerity_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE celerity_core)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 60)
endfunction()

celerity_add_test(parser_tests)
celerity_add_test(response_tests)
celerity_add_test(router_tests)
celerity_add_test(static_path_tests)
celerity_add_test(thread_pool_tests)
celerity_add_test(integration_tests)
