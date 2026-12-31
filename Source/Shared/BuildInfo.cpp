#include "BuildInfo.h" // generowany przez cmake/BuildInfo.cmake

// Osobny plik, żeby zmiana czasu budowania nie kompilowała od nowa całego okna.
const char* looperBuildInfo();
const char* looperBuildInfo() { return LOOPER_BUILD_INFO; }
