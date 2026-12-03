cmake_minimum_required(VERSION 3.20)

project(CustomMemoryAllocator LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "CustomMemoryAllocator currently supports Windows only.")
endif()

add_library(memory_allocator
    src/memory_allocator.cpp
)

target_include_directories(memory_allocator
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(memory_allocator PUBLIC cxx_std_17)

if(MSVC)
    target_compile_options(memory_allocator PRIVATE /W4 /WX /permissive-)
endif()

include(CTest)

if(BUILD_TESTING)
    add_executable(memory_allocator_tests
        tests/memory_allocator_tests.cpp
    )
    target_link_libraries(memory_allocator_tests PRIVATE memory_allocator)
    if(MSVC)
        target_compile_options(memory_allocator_tests PRIVATE /W4 /WX /permissive-)
    endif()
    add_test(NAME memory_allocator_tests COMMAND memory_allocator_tests)
endif()
