cmake_minimum_required(VERSION 3.20)
# FXdiv is header-only — install include/fxdiv.h into the prefix.
project(fxdiv NONE)
install(DIRECTORY include/ DESTINATION include)
