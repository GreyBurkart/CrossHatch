add_executable(SiteSurveyDataTest SurveyDataTest.cpp ${REPO_ROOT}/lib/SiteSurvey/SiteSurveyData.cpp)
target_include_directories(SiteSurveyDataTest PRIVATE ${REPO_ROOT}/lib/SiteSurvey)
target_link_libraries(SiteSurveyDataTest PRIVATE crosspoint_test_common)
add_test(NAME SiteSurveyDataTest COMMAND SiteSurveyDataTest)
