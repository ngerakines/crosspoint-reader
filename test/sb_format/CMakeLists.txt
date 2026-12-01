add_executable(SbFormatTest
  SbFormatTest.cpp
  ${REPO_ROOT}/lib/SbFormat/SbDoc.cpp
  ${REPO_ROOT}/lib/SbFormat/SbIndex.cpp
)

target_include_directories(SbFormatTest PRIVATE
  ${REPO_ROOT}/lib/SbFormat
)

# The reference character's device file. In the character-reader monorepo the
# firmware is a submodule and the golden file sits two levels up; tests that
# need it are skipped when it is absent.
set(SB_GOLDEN_FILE "${REPO_ROOT}/../tests/golden/481017.sb" CACHE FILEPATH "Golden .sb file for SbFormatTest")
target_compile_definitions(SbFormatTest PRIVATE SB_GOLDEN_FILE="${SB_GOLDEN_FILE}")

target_link_libraries(SbFormatTest PRIVATE
  crosspoint_test_common
  GTest::gtest_main
)

gtest_discover_tests(SbFormatTest)
