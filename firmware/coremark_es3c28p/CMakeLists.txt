cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(COREMARK_ITERATIONS "0" CACHE STRING "CoreMark iterations; 0 selects iterations for a 10-100 s run")
project(coremark_es3c28p)
