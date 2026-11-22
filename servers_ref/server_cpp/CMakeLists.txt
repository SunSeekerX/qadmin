cmake_minimum_required(VERSION 3.16)
project(qadmin_cpp C CXX)
set(CMAKE_C_STANDARD 11)
find_package(CURL REQUIRED)
find_path(CJSON_INCLUDE_DIR cjson/cJSON.h REQUIRED)
find_library(CJSON_LIBRARY NAMES cjson REQUIRED)
find_path(HIREDIS_INCLUDE_DIR hiredis/hiredis.h REQUIRED)
find_library(HIREDIS_LIBRARY NAMES hiredis REQUIRED)
find_path(MYSQL_INCLUDE_DIR mysql/mysql.h REQUIRED)
find_library(MYSQL_LIBRARY NAMES mysqlclient mariadb libmariadb REQUIRED)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 生产交付：标准路径 Jenkins + Docker（Dockerfile/Jenkinsfile/deploy.sh，见 [人工决策-2026-07-03 13:26:21]）；
# 也可产原生二进制（对齐 [人工决策-2026-06-29 12:48:41] 中可产二进制的后端思路）
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ===== 依赖 =====
# Drogon（自带 HTTP + DbClient + Redis client + jsoncpp/trantor）
find_package(Drogon CONFIG REQUIRED)
# OpenSSL：字段加密 AES-256-GCM（CryptoUtil EVP）+ base64/SHA256；Drogon 已依赖，显式链接 Crypto
find_package(OpenSSL REQUIRED)
# ZLIB：XLSX 导入需 raw inflate 解压 DEFLATE 条目（Drogon 已传递依赖）；ZipReader 用
find_package(ZLIB REQUIRED)
# jwt-cpp（header-only，HS256）；vcpkg/系统装均可
find_package(jwt-cpp CONFIG QUIET)

# bcrypt：libbcrypt（C 库，crypt_blowfish 实现）。容器内 Dockerfile.dev 从源码装到 /usr/local
find_library(BCRYPT_LIB NAMES bcrypt libbcrypt PATHS /usr/local/lib /usr/lib)
find_path(BCRYPT_INCLUDE_DIR NAMES bcrypt.h PATHS /usr/local/include /usr/include PATH_SUFFIXES bcrypt)

# libxls：解析老式 .xls(OLE2+BIFF8) 导入（github.com/libxls/libxls，BSD）。容器内 Dockerfile.dev 从源码装到 /usr/local
# 头文件 xls.h 在 <prefix>/include（库内部 #include "libxls/..."）
find_library(XLS_LIB NAMES xlsreader libxlsreader xls PATHS /usr/local/lib /usr/lib)
find_path(XLS_INCLUDE_DIR NAMES xls.h PATHS /usr/local/include /usr/include)
if(NOT XLS_LIB OR NOT XLS_INCLUDE_DIR)
  message(FATAL_ERROR "libxls 未找到（.xls 导入依赖）。dev 见 Dockerfile.dev；生产构建机需先装 libxls")
endif()

file(GLOB_RECURSE SRC
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cc
  ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc
  ${CMAKE_CURRENT_SOURCE_DIR}/src/modules/monitor/frontend_native.c
)

add_executable(${PROJECT_NAME} ${SRC})

target_include_directories(${PROJECT_NAME} PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${BCRYPT_INCLUDE_DIR}
  ${XLS_INCLUDE_DIR}
  ${CJSON_INCLUDE_DIR} ${HIREDIS_INCLUDE_DIR} ${MYSQL_INCLUDE_DIR}
)

target_link_libraries(${PROJECT_NAME} PRIVATE Drogon::Drogon ${BCRYPT_LIB} ${XLS_LIB} OpenSSL::Crypto OpenSSL::SSL ZLIB::ZLIB)
target_link_libraries(${PROJECT_NAME} PRIVATE CURL::libcurl ${CJSON_LIBRARY} ${HIREDIS_LIBRARY} ${MYSQL_LIBRARY})

if(TARGET jwt-cpp::jwt-cpp)
  target_link_libraries(${PROJECT_NAME} PRIVATE jwt-cpp::jwt-cpp)
endif()
