cmake_minimum_required(VERSION 3.22)
project(BRSEMessengerLinux VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK4 REQUIRED IMPORTED_TARGET gtk4)
find_package(OpenSSL REQUIRED)
find_package(CURL REQUIRED)

add_executable(brse-messenger
    src/main.cpp
    src/crypto_e2ee.cpp
    src/supabase_client.cpp
)

target_include_directories(brse-messenger PRIVATE src)
target_link_libraries(brse-messenger PRIVATE
    PkgConfig::GTK4
    OpenSSL::Crypto
    OpenSSL::SSL
    CURL::libcurl
)

install(TARGETS brse-messenger DESTINATION bin)
