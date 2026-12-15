#pragma once

#include <windows.h>

#include <string>

enum class InjectCode : int {
    Ok = 0,
    Api = 1,
    Image = 2,
    Bitness = 3,
    Cave = 4,
    Write = 5,
    Alloc = 6,
    Entry = 7
};

InjectCode InstallClockLoader(HANDLE process, HANDLE thread, const std::wstring& dllPath);
