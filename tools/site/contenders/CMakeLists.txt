# The contenders tool (contenders.cpp), against the libraries build.sh builds; not part of
# libphash's own build.
cmake_minimum_required(VERSION 3.21)
project(contenders CXX)

set(CMAKE_CXX_STANDARD 17)
find_package(phash CONFIG REQUIRED)
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs img_hash)
find_package(Threads REQUIRED)
find_package(JPEG REQUIRED)
find_package(PNG REQUIRED)
find_package(TIFF REQUIRED)

add_executable(contenders contenders.cpp)
# pHash.h includes CImg.h from pHash's third-party tree and its generated config.
target_include_directories(contenders PRIVATE ${PHASH_SOURCE}/src ${PHASH_SOURCE}/third-party/CImg)
target_link_libraries(contenders PRIVATE phash::phash ${OpenCV_LIBS} ${PHASH_BUILD}/libpHash.a
    JPEG::JPEG PNG::PNG TIFF::TIFF Threads::Threads)
