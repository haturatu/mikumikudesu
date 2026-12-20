cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(dayo_gateway LANGUAGES CXX)
  include(CTest)
  option(DAYO_FETCH_DEPENDENCIES "Download gateway dependencies" ON)
  set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
  find_package(nlohmann_json 3.6.1 REQUIRED)
endif()
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "The renderer socket gateway requires Linux")
endif()

include(FetchContent)
if(DAYO_FETCH_DEPENDENCIES)
  set(OATPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(OATPP_INSTALL OFF CACHE BOOL "" FORCE)
  set(OATPP_MODULES_LOCATION CUSTOM CACHE STRING "" FORCE)
  FetchContent_Declare(
    oatpp
    URL https://codeload.github.com/oatpp/oatpp/tar.gz/1.3.1
    URL_HASH SHA256=9dd31f005ab0b3e8895a478d750d7dbce99e42750a147a3c42a9daecbddedd64
  )
  FetchContent_MakeAvailable(oatpp)
  set(OATPP_DIR_SRC "${oatpp_SOURCE_DIR}/src" CACHE PATH "" FORCE)
  FetchContent_Declare(
    oatpp_swagger
    URL https://codeload.github.com/oatpp/oatpp-swagger/tar.gz/1.3.1
    URL_HASH SHA256=c2ec7d07f4dedbd4a2fef5ee450a839000b59be73fadbe1fbe67857752482a9f
  )
  FetchContent_Declare(
    oatpp_websocket
    URL https://codeload.github.com/oatpp/oatpp-websocket/tar.gz/d95c8ee6262d5e8051099018983715ebf4873db5
    URL_HASH SHA256=85121ab7c9a7acb3561a1f88268ebb714bec5d96a63cf72ceebba7636051e213
  )
  FetchContent_MakeAvailable(oatpp_swagger oatpp_websocket)
  set(gateway_libs oatpp oatpp-swagger oatpp-websocket)
  set(swagger_dir "${oatpp_swagger_SOURCE_DIR}/res")
else()
  find_package(oatpp 1.3 REQUIRED)
  find_package(oatpp-swagger 1.3 REQUIRED)
  find_package(oatpp-websocket 1.3 REQUIRED)
  set(gateway_libs oatpp::oatpp oatpp::oatpp-swagger oatpp::oatpp-websocket)
  find_path(swagger_dir swagger-ui-bundle.js HINTS ENV OATPP_SWAGGER_RES_PATH REQUIRED)
endif()

add_executable(dayo-gateway main.cpp controller.cpp rpc_client.cpp websocket.cpp)
target_compile_features(dayo-gateway PRIVATE cxx_std_20)
target_link_libraries(dayo-gateway PRIVATE ${gateway_libs} nlohmann_json::nlohmann_json)
set(assets "${swagger_dir}/swagger-ui.css" "${swagger_dir}/swagger-ui-bundle.js")
add_custom_command(
  TARGET dayo-gateway
  POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:dayo-gateway>/swagger"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${assets} "$<TARGET_FILE_DIR:dayo-gateway>/swagger"
  VERBATIM
)
install(TARGETS dayo-gateway RUNTIME DESTINATION bin)
install(FILES ${assets} DESTINATION share/mikumikudesu/swagger)

if(BUILD_TESTING)
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(
      NAME gateway_contract
      COMMAND
        "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/gateway_tests.py"
        $<TARGET_FILE:dayo-gateway>
    )
    set_tests_properties(gateway_contract PROPERTIES TIMEOUT 60)
  endif()
endif()
