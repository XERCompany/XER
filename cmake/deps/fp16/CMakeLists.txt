cmake_minimum_required(VERSION 3.20)
# FP16 is header-only — install include/fp16.h into the prefix.
project(fp16 NONE)
install(DIRECTORY include/ DESTINATION include)
