#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <type_traits>

namespace li {

struct HandleCloser {
    using pointer = HANDLE;
    void operator()(HANDLE h) const {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
};
using UniqueHandle = std::unique_ptr<void, HandleCloser>;

struct ModuleInfo {
    uintptr_t base{};
    size_t size{};
    bool Contains(uintptr_t address, size_t length = 1) const {
        return address >= base && length <= size && address - base <= size - length;
    }
};

inline bool IsUserPointer(uintptr_t p) { return p >= 0x10000 && p < 0x00007FFFFFFF0000ull; }

class Process {
public:
    static std::optional<Process> Attach(const wchar_t* exeName);

    bool IsAlive() const;
    DWORD Pid() const { return pid_; }
    std::optional<ModuleInfo> FindModule(const wchar_t* moduleName) const;

    // A partial read is a failure, never a zero-filled success.
    bool ReadRaw(uintptr_t address, void* out, size_t size) const;
    bool WriteRaw(uintptr_t address, const void* data, size_t size) const;

    template <class T>
    std::optional<T> Read(uintptr_t address) const {
        static_assert(std::is_trivially_copyable_v<T>);
        T value{};
        if (!ReadRaw(address, &value, sizeof(T))) return std::nullopt;
        return value;
    }
    template <class T>
    bool Write(uintptr_t address, const T& value) const {
        static_assert(std::is_trivially_copyable_v<T>);
        return WriteRaw(address, &value, sizeof(T));
    }

private:
    Process(HANDLE h, DWORD pid) : handle_(h), pid_(pid) {}
    UniqueHandle handle_;
    DWORD pid_{};
};

}  // namespace li
