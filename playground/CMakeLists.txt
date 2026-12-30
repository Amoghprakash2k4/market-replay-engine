# The engine behind the website's playground: a library that the tests use too, and either a
# WebAssembly module (`make site`) or a normal program that gives the same answers.
add_library(lobsim_playground STATIC demo.cpp market.cpp)
target_include_directories(lobsim_playground PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# The ITCH writer lives with the tests. The playground makes real ITCH bytes with it.
target_include_directories(lobsim_playground PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(lobsim_playground PUBLIC lobsim_engine PRIVATE lobsim_warnings)

if(EMSCRIPTEN)
  add_executable(engine web.cpp)
  target_link_libraries(engine PRIVATE lobsim_playground lobsim_warnings)
  # One file with the WebAssembly inside, so the page also works from a folder.
  target_link_options(engine PRIVATE -sMODULARIZE -sEXPORT_NAME=createEngine -sSINGLE_FILE
                      -sALLOW_MEMORY_GROWTH -sENVIRONMENT=web,node -sFILESYSTEM=0
                      -sEXPORTED_RUNTIME_METHODS=ccall)
else()
  add_executable(playground_native native.cpp)
  target_link_libraries(playground_native PRIVATE lobsim_playground lobsim_warnings)
endif()
