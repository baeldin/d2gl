// Stand-in for d2gl/src/pch.h for test.cpp: Windows, the standard library, log macros.
#pragma once
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>
#define trace_log(format, ...) printf("[trace] " format "\n", ##__VA_ARGS__)
#define error_log(format, ...) printf("[error] " format "\n", ##__VA_ARGS__)
