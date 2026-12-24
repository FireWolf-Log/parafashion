#pragma once

#include <string>

void EnableXErrorLimiter();
void HandleXErrorForTests(int error_code, int request_code);
void ResetXErrorLimiterForTests();
std::string XErrorLogFilePath();
