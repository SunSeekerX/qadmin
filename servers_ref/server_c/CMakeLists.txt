# qadmin server_c —— CMake 构建（可选，等价 Makefile）
# 用法：cmake -B build && cmake --build build  → build/qadmin_c
cmake_minimum_required(VERSION 3.16)
project(qadmin_c C)
find_package(CURL REQUIRED)
find_package(OpenSSL REQUIRED)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_compile_definitions(_GNU_SOURCE)
add_compile_options(-O2 -Wall -Wextra)

file(GLOB_RECURSE SOURCES "src/*.c")
add_executable(qadmin_c ${SOURCES})
target_include_directories(qadmin_c PRIVATE src)

# 依赖库（系统包；libbcrypt/libjwt 需自行安装，见 Dockerfile.dev）
target_link_libraries(qadmin_c
  microhttpd
  hiredis
  mysqlclient
  cjson
  jwt
  bcrypt
  crypto
  pthread
  CURL::libcurl
  OpenSSL::Crypto
)
if(NOT WIN32)
 target_link_libraries(qadmin_c m)
endif()
