find_package(Qt6 REQUIRED COMPONENTS Test)

foreach(name tst_document tst_editor tst_largedoc tst_app tst_math)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE markwell_lib Qt6::Test markwell_warnings)
  target_compile_definitions(${name} PRIVATE MARKWELL_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endforeach()
