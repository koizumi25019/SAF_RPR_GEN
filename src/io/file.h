#pragma once
#include <stdio.h>
#include <stdbool.h>

bool SamePath(const char* a, const char* b);

void fileOpen(FILE** fileptr, const char* filename, const char* mode);
