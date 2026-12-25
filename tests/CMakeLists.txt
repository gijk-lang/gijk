foreach(name arena interner source diag messages lexer parser)
  add_executable(test_${name} test_${name}.cpp)
  target_link_libraries(test_${name} PRIVATE gijk_frontend)
  target_compile_definitions(test_${name} PRIVATE GIJK_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME ${name} COMMAND test_${name})
endforeach()

add_executable(test_fmt test_fmt.cpp)
target_link_libraries(test_fmt PRIVATE gijk_fmt)
target_compile_definitions(test_fmt PRIVATE GIJK_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME fmt COMMAND test_fmt)

add_executable(test_sema test_sema.cpp)
target_link_libraries(test_sema PRIVATE gijk_sema)
target_compile_definitions(test_sema PRIVATE GIJK_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME sema COMMAND test_sema)

add_executable(test_hir test_hir.cpp)
target_link_libraries(test_hir PRIVATE gijk_hir)
target_compile_definitions(test_hir PRIVATE GIJK_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME hir COMMAND test_hir)

add_executable(test_regions test_regions.cpp)
target_link_libraries(test_regions PRIVATE gijk_verify)
target_compile_definitions(test_regions PRIVATE GIJK_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME regions COMMAND test_regions)

add_executable(test_install_help test_install_help.cpp)
target_link_libraries(test_install_help PRIVATE gijk_driver)
target_compile_definitions(test_install_help PRIVATE GIJK_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME install_help COMMAND test_install_help)

add_executable(test_lsp test_lsp.cpp)
target_link_libraries(test_lsp PRIVATE gijk_lsp_server)
target_compile_definitions(test_lsp PRIVATE GIJK_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME lsp COMMAND test_lsp)

add_executable(syntax_check syntax_check.cpp)
target_link_libraries(syntax_check PRIVATE gijk_fmt)

# SPEC.md must stay readable by the reference parser.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME compare_parsers COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/compare_parsers.py
                                        $<TARGET_FILE:syntax_check> 1000)
  add_test(NAME cli COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_cli.py $<TARGET_FILE:gijk>)
  add_test(NAME rejected COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_rejected.py $<TARGET_FILE:gijk>)
  # Programs and the runtime, with every C compiler that is here. On a Mac, gcc is another name for clang.
  set(c_compilers clang gcc)
  if(APPLE OR WIN32)
    set(c_compilers clang)
  endif()
  foreach(cc ${c_compilers})
    find_program(GIJK_TEST_${cc} ${cc})
    if(GIJK_TEST_${cc})
      add_test(NAME runtime_${cc} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_runtime.py ${cc})
      add_test(NAME programs_${cc} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_programs.py $<TARGET_FILE:gijk> ${cc})
      string(REPLACE "gcc" "g++" cxx ${cc})
      string(REPLACE "clang" "clang++" cxx ${cxx})
      add_test(NAME input_${cc} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_input.py $<TARGET_FILE:gijk> ${cc})
      add_test(NAME files_${cc} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_files.py $<TARGET_FILE:gijk> ${cc})
      add_test(NAME library_${cc} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_library.py $<TARGET_FILE:gijk> ${cc} ${cxx})
      if(GIJK_ENABLE_LIBCLANG)
        add_test(NAME c_import_${cc} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_c_import.py $<TARGET_FILE:gijk> ${cc})
      endif()
      add_test(NAME model_diff_${cc} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/model_diff/model_diff.py $<TARGET_FILE:gijk> ${cc} --sample)
    endif()
  endforeach()
  add_test(NAME spec_parses COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/gijk_parse.py
                                    --md ${CMAKE_SOURCE_DIR}/SPEC.md)
endif()

# An unknown message code must not compile.
if(NOT MSVC)
  set(syntax_only ${CMAKE_CXX_COMPILER} -std=c++20 -fsyntax-only -I${CMAKE_SOURCE_DIR}/src)
  if(CMAKE_OSX_SYSROOT)
    list(APPEND syntax_only -isysroot ${CMAKE_OSX_SYSROOT})
  endif()
  add_test(NAME unknown_code_rejected
           COMMAND ${syntax_only} ${CMAKE_CURRENT_SOURCE_DIR}/reject/unknown_code.cpp)
  add_test(NAME known_code_accepted
           COMMAND ${syntax_only} -DKNOWN_CODE ${CMAKE_CURRENT_SOURCE_DIR}/reject/unknown_code.cpp)
  set_tests_properties(unknown_code_rejected PROPERTIES WILL_FAIL TRUE)
endif()
