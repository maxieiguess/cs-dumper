#include "Process.hpp"

#include <TlHelp32.h>

#include <cwchar>

namespace li {

std::optional<Process> Process::Attach(const wchar_t* exeName) {
    UniqueHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap || snap.get() == INVALID_HANDLE_VALUE) return std::nullopt;

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL ok = Process32FirstW(snap.get(), &entry); ok; ok = Process32NextW(snap.get(), &entry)) {
        if (_wcsicmp(entry.szExeFile, exeName) != 0) continue;
        HANDLE h = OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION |
                                   PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE,
                               FALSE, entry.th32ProcessID);
        if (h) return Process(h, entry.th32ProcessID);
    }
    return std::nullopt;
}

bool Process::IsAlive() const {
    return handle_ && WaitForSingleObject(handle_.get(), 0) == WAIT_TIMEOUT;
}

std::optional<ModuleInfo> Process::FindModule(const wchar_t* moduleName) const {
    UniqueHandle snap;
    for (int attempt = 0; attempt < 5; ++attempt) {
        snap.reset(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid_));
        if (snap && snap.get() != INVALID_HANDLE_VALUE) break;
        snap.reset();
        if (GetLastError() != ERROR_BAD_LENGTH) return std::nullopt;
    }
    if (!snap) return std::nullopt;

    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL ok = Module32FirstW(snap.get(), &entry); ok; ok = Module32NextW(snap.get(), &entry)) {
        if (_wcsicmp(entry.szModule, moduleName) == 0) {
            return ModuleInfo{reinterpret_cast<uintptr_t>(entry.modBaseAddr), entry.modBaseSize};
        }
    }
    return std::nullopt;
}

bool Process::ReadRaw(uintptr_t address, void* out, size_t size) const {
    if (!handle_ || !IsUserPointer(address) || size == 0) return false;
    SIZE_T got = 0;
    if (!ReadProcessMemory(handle_.get(), reinterpret_cast<LPCVOID>(address), out, size, &got)) return false;
    return got == size;
}

bool Process::WriteRaw(uintptr_t address, const void* data, size_t size) const {
    if (!handle_ || !IsUserPointer(address) || size == 0) return false;
    SIZE_T put = 0;
    if (!WriteProcessMemory(handle_.get(), reinterpret_cast<LPVOID>(address), data, size, &put)) return false;
    return put == size;
}

}  // namespace li
