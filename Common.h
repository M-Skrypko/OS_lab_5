#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>

struct employee
{
    int num;
    char name[10];
    double hours;
};

constexpr int MAX_EMPLOYEES = 1000;
constexpr int MAX_CLIENTS = 50;
constexpr DWORD PIPE_BUFFER_SIZE = 4096;

enum class RequestType : int32_t
{
    ReadBegin = 1,
    ModifyBegin = 2,
    ModifyCommit = 3,
    Unlock = 4,
    Exit = 5
};

enum class ResponseStatus : int32_t
{
    Ok = 0,
    NotFound = 1,
    Error = 2
};

struct RequestMessage
{
    RequestType type{};
    int employeeId{};
    employee record{};
};

struct ResponseMessage
{
    ResponseStatus status{};
    employee record{};
};

class UniqueHandle
{
private:
    HANDLE handle_ = nullptr;

    static bool IsValid(HANDLE h) noexcept
    {
        return h != nullptr && h != INVALID_HANDLE_VALUE;
    }

public:
    explicit UniqueHandle(HANDLE h = nullptr) noexcept : handle_(h) {}

    ~UniqueHandle()
    {
        reset();
    }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept : handle_(other.handle_)
    {
        other.handle_ = nullptr;
    }

    UniqueHandle& operator=(UniqueHandle&& other) noexcept
    {
        if (this != &other)
        {
            reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    void reset(HANDLE h = nullptr) noexcept
    {
        if (IsValid(handle_))
        {
            CloseHandle(handle_);
        }
        handle_ = h;
    }

    HANDLE get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return IsValid(handle_); }
};

class ScopedSrwLock
{
private:
    SRWLOCK* lock_ = nullptr;
    bool exclusive_ = false;

public:
    ScopedSrwLock() noexcept = default;

    ~ScopedSrwLock()
    {
        Release();
    }

    ScopedSrwLock(const ScopedSrwLock&) = delete;
    ScopedSrwLock& operator=(const ScopedSrwLock&) = delete;

    void AcquireShared(SRWLOCK* lock)
    {
        Release();
        AcquireSRWLockShared(lock);
        lock_ = lock;
        exclusive_ = false;
    }

    void AcquireExclusive(SRWLOCK* lock)
    {
        Release();
        AcquireSRWLockExclusive(lock);
        lock_ = lock;
        exclusive_ = true;
    }

    void Release() noexcept
    {
        if (lock_ != nullptr)
        {
            if (exclusive_)
            {
                ReleaseSRWLockExclusive(lock_);
            }
            else
            {
                ReleaseSRWLockShared(lock_);
            }
            lock_ = nullptr;
            exclusive_ = false;
        }
    }

    bool IsHeld() const noexcept { return lock_ != nullptr; }
    bool IsExclusive() const noexcept { return lock_ != nullptr && exclusive_; }
};

inline std::wstring Utf8ToWideStr(const std::string& text)
{
    if (text.empty())
    {
        return std::wstring();
    }
    const int len = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (len <= 0)
    {
        return std::wstring();
    }
    std::wstring res(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &res[0], len);
    return res;
}

inline std::wstring TrimWide(const std::wstring& s)
{
    const size_t first = s.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos)
    {
        return std::wstring();
    }
    const size_t last = s.find_last_not_of(L" \t\r\n");
    return s.substr(first, last - first + 1);
}

inline std::wstring ReadInputLine(const char* prompt)
{
    std::cout << prompt << std::flush;
    HANDLE hInput = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    if (hInput != nullptr && hInput != INVALID_HANDLE_VALUE && GetConsoleMode(hInput, &mode))
    {
        std::wstring result;
        wchar_t buf[256]{};
        while (true)
        {
            DWORD readChars = 0;
            if (!ReadConsoleW(hInput, buf, 256, &readChars, nullptr))
            {
                throw std::runtime_error("Ошибка чтения из консоли");
            }
            if (readChars == 0)
            {
                if (result.empty())
                {
                    throw std::runtime_error("Поток ввода закрыт");
                }
                break;
            }
            result.append(buf, readChars);
            if (result.back() == L'\n')
            {
                break;
            }
        }
        while (!result.empty() && (result.back() == L'\n' || result.back() == L'\r'))
        {
            result.pop_back();
        }
        return result;
    }

    std::string line;
    if (!std::getline(std::cin, line))
    {
        throw std::runtime_error("Поток ввода закрыт");
    }
    if (!line.empty() && line.back() == '\r')
    {
        line.pop_back();
    }
    return Utf8ToWideStr(line);
}

inline std::string ReadTokenUtf8(const char* prompt, const char* emptyErr)
{
    while (true)
    {
        const std::wstring w = TrimWide(ReadInputLine(prompt));
        if (w.empty())
        {
            std::cerr << emptyErr << "\n";
            continue;
        }
        if (w.find_first_of(L" \t") != std::wstring::npos)
        {
            std::cerr << "Ошибка: значение не должно содержать пробелов.\n";
            continue;
        }
        const int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        if (len <= 0)
        {
            std::cerr << emptyErr << "\n";
            continue;
        }
        std::string out(static_cast<size_t>(len), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &out[0], len, nullptr, nullptr);
        return out;
    }
}

inline int ReadInt(const char* prompt)
{
    while (true)
    {
        const std::wstring line = TrimWide(ReadInputLine(prompt));
        if (!line.empty())
        {
            wchar_t* end = nullptr;
            errno = 0;
            const long value = std::wcstol(line.c_str(), &end, 10);
            if (end == line.c_str() + line.size() && errno != ERANGE && value >= INT_MIN && value <= INT_MAX)
            {
                return static_cast<int>(value);
            }
        }
        std::cerr << "Ошибка: ожидалось целое число типа int (от -2147483648 до 2147483647).\n";
    }
}

inline int ReadIntInRange(const char* prompt, int minVal, int maxVal)
{
    while (true)
    {
        const int value = ReadInt(prompt);
        if (value >= minVal && value <= maxVal)
        {
            return value;
        }
        std::cerr << "Ошибка: введите число от " << minVal << " до " << maxVal << ".\n";
    }
}

inline double ReadDoubleNonNegative(const char* prompt)
{
    while (true)
    {
        std::wstring line = TrimWide(ReadInputLine(prompt));
        for (wchar_t& ch : line)
        {
            if (ch == L',')
            {
                ch = L'.';
            }
        }
        if (!line.empty())
        {
            wchar_t* end = nullptr;
            errno = 0;
            const double value = std::wcstod(line.c_str(), &end);
            if (end == line.c_str() + line.size() && errno != ERANGE && std::isfinite(value))
            {
                if (value >= 0.0)
                {
                    return value;
                }
                std::cerr << "Ошибка: значение не может быть отрицательным.\n";
                continue;
            }
        }
        std::cerr << "Ошибка: ожидалось неотрицательное число.\n";
    }
}

inline void ReadEmployeeName(const char* prompt, char (&dst)[10])
{
    constexpr size_t maxChars = sizeof(dst) - 1;
    while (true)
    {
        const std::wstring wname = TrimWide(ReadInputLine(prompt));
        if (wname.empty())
        {
            std::cerr << "Ошибка: имя сотрудника не может быть пустым.\n";
            continue;
        }
        if (wname.find_first_of(L" \t") != std::wstring::npos)
        {
            std::cerr << "Ошибка: введите имя одним словом без пробелов.\n";
            continue;
        }
        if (wname.size() > maxChars)
        {
            std::cerr << "Ошибка: имя сотрудника не должно превышать 9 символов.\n";
            continue;
        }

        char encoded[10]{};
        BOOL usedDefault = FALSE;
        const int bytes = WideCharToMultiByte(
            1251,
            WC_NO_BEST_FIT_CHARS,
            wname.data(),
            static_cast<int>(wname.size()),
            encoded,
            static_cast<int>(maxChars),
            nullptr,
            &usedDefault);
        if (bytes <= 0 || static_cast<size_t>(bytes) > maxChars || usedDefault)
        {
            std::cerr << "Ошибка: имя содержит недопустимые символы (используйте русские или латинские буквы).\n";
            continue;
        }

        std::memset(dst, 0, sizeof(dst));
        std::memcpy(dst, encoded, static_cast<size_t>(bytes));
        return;
    }
}

inline void WaitEnter(const char* prompt)
{
    ReadInputLine(prompt);
}

inline std::string ExtractEmployeeName(const employee& emp)
{
    const int len = static_cast<int>(strnlen(emp.name, sizeof(emp.name)));
    if (len == 0)
    {
        return std::string();
    }
    wchar_t wide[10]{};
    const int wlen = MultiByteToWideChar(1251, 0, emp.name, len, wide, 10);
    if (wlen <= 0)
    {
        return std::string(emp.name, static_cast<size_t>(len));
    }
    char utf8[40]{};
    const int ulen = WideCharToMultiByte(CP_UTF8, 0, wide, wlen, utf8, sizeof(utf8), nullptr, nullptr);
    if (ulen <= 0)
    {
        return std::string(emp.name, static_cast<size_t>(len));
    }
    return std::string(utf8, static_cast<size_t>(ulen));
}

inline void PrintEmployee(const employee& emp)
{
    std::cout << "  ID: " << emp.num
              << " | Имя: " << ExtractEmployeeName(emp)
              << " | Часы: " << std::fixed << std::setprecision(2) << emp.hours << "\n";
}

inline std::string MakePipeName(DWORD serverPid)
{
    return "\\\\.\\pipe\\OS_Lab5_EmployeePipe_" + std::to_string(serverPid);
}

template <typename T>
inline void SendMsg(HANDLE pipe, const T& msg)
{
    DWORD written = 0;
    if (!WriteFile(pipe, &msg, static_cast<DWORD>(sizeof(T)), &written, nullptr) ||
        written != static_cast<DWORD>(sizeof(T)))
    {
        throw std::runtime_error("Ошибка записи в именованный канал (код " + std::to_string(GetLastError()) + ")");
    }
}

template <typename T>
inline bool TryRecvMsg(HANDLE pipe, T& msg)
{
    DWORD bytesRead = 0;
    if (!ReadFile(pipe, &msg, static_cast<DWORD>(sizeof(T)), &bytesRead, nullptr))
    {
        const DWORD err = GetLastError();
        if (err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED || err == ERROR_OPERATION_ABORTED)
        {
            return false;
        }
        throw std::runtime_error("Ошибка чтения из именованного канала (код " + std::to_string(err) + ")");
    }
    if (bytesRead == 0)
    {
        return false;
    }
    if (bytesRead != static_cast<DWORD>(sizeof(T)))
    {
        throw std::runtime_error("Получено неполное сообщение из канала");
    }
    return true;
}

template <typename T>
inline void RecvMsg(HANDLE pipe, T& msg)
{
    if (!TryRecvMsg(pipe, msg))
    {
        throw std::runtime_error("Соединение с каналом разорвано");
    }
}
