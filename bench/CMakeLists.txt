# A benchmark, run by hand rather than by ctest; see bench.cpp.
add_executable(markwell-bench bench.cpp)
target_link_libraries(markwell-bench PRIVATE markwell_lib markwell_warnings)

# Renders a file to a picture, to compare looks without a desktop; see shot.cpp.
add_executable(markwell-shot shot.cpp)
target_link_libraries(markwell-shot PRIVATE markwell_lib markwell_warnings)

add_executable(markwell-ui-shot ui_shot.cpp)
target_link_libraries(markwell-ui-shot PRIVATE markwell_lib markwell_warnings)
