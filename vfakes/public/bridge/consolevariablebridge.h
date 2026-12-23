#pragma once

int CVarGetInteger(const char* name, int defaultValue);
void CVarSetInteger(const char* name, int value);
const char* CVarGetString(const char* name, const char* defaultValue);
