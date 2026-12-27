#pragma once

template <class... Args>
void NoLog(const Args&...) {}

#define REXSYS_INFO(...) NoLog(__VA_ARGS__)
#define REXSYS_WARN(...) NoLog(__VA_ARGS__)
#define REXSYS_ERROR(...) NoLog(__VA_ARGS__)
