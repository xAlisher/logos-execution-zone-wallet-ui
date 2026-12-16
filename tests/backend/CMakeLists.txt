cmake_minimum_required(VERSION 3.21)
project(lez_wallet_ui_backend_test LANGUAGES CXX)

# LezIntents, compiled against fakes/logos_sdk.h instead of the typed clients the builder
# generates: its deliveries, answers and asks run here end to end, answered by the test.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Core Test)

set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_executable(backend_test
    backend_test.cpp
    ${SRC}/lez_intents.h
    ${SRC}/lez_intents.cpp
    ${SRC}/deposit_requests.cpp
    ${SRC}/payment_request.cpp)
# logos_module_context.h is the SDK's own (LOGOS_SDK_INCLUDE); logos_sdk.h is the fake.
target_include_directories(backend_test BEFORE PRIVATE fakes ${SRC} ${LOGOS_SDK_INCLUDE})
target_link_libraries(backend_test PRIVATE Qt6::Core Qt6::Test)
