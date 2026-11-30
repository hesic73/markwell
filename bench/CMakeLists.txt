# A benchmark, run by hand rather than by ctest; see bench.cpp.
add_executable(ot-bench bench.cpp)
target_link_libraries(ot-bench PRIVATE ot_lib ot_warnings)

# Renders a file to a picture, to compare looks without a desktop; see shot.cpp.
add_executable(ot-shot shot.cpp)
target_link_libraries(ot-shot PRIVATE ot_lib ot_warnings)

add_executable(ot-ui-shot ui_shot.cpp)
target_link_libraries(ot-ui-shot PRIVATE ot_lib ot_warnings)
