if(NOT DEFINED INPUT_HEADER OR NOT DEFINED OUTPUT_HEADER OR NOT DEFINED FRAMEWORK_NAME)
    message(FATAL_ERROR "INPUT_HEADER, OUTPUT_HEADER, and FRAMEWORK_NAME are required")
endif()

file(READ "${INPUT_HEADER}" header_contents)

# Source-tree headers use sibling quoted includes so standalone CMake builds
# remain portable. Public headers inside an Apple framework must address those
# same siblings through the framework namespace.
string(REGEX REPLACE
    "#include[ \t]+\"([A-Za-z0-9_./-]+\\.hpp)\""
    "#include <${FRAMEWORK_NAME}/\\1>"
    staged_header_contents
    "${header_contents}")

get_filename_component(output_directory "${OUTPUT_HEADER}" DIRECTORY)
file(MAKE_DIRECTORY "${output_directory}")
file(WRITE "${OUTPUT_HEADER}" "${staged_header_contents}")
