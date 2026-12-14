#include "Common.h"

#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace
{
    void CreateEmployeeFile(const std::string& filePath, const std::vector<employee>& records)
    {
        std::ofstream out(Utf8ToWideStr(filePath), std::ios::binary | std::ios::trunc);
        if (!out)
        {
            throw std::runtime_error("Не удалось создать бинарный файл: " + filePath);
        }
        if (!records.empty())
        {
            out.write(reinterpret_cast<const char*>(records.data()),
                      static_cast<std::streamsize>(records.size() * sizeof(employee)));
        }
        out.flush();
        if (!out)
        {
            throw std::runtime_error("Ошибка записи в бинарный файл: " + filePath);
        }
    }

    std::vector<employee> ReadAllEmployees(const std::string& filePath)
    {
        std::ifstream in(Utf8ToWideStr(filePath), std::ios::binary | std::ios::ate);
        if (!in)
        {
            throw std::runtime_error("Не удалось открыть бинарный файл: " + filePath);
        }
        const std::streamsize fileSize = in.tellg();
        if (fileSize < 0 || static_cast<size_t>(fileSize) % sizeof(employee) != 0)
        {
            throw std::runtime_error("Некорректный размер бинарного файла");
        }
        const size_t count = static_cast<size_t>(fileSize) / sizeof(employee);
        std::vector<employee> records(count);
        if (count > 0)
        {
            in.seekg(0, std::ios::beg);
            in.read(reinterpret_cast<char*>(records.data()), fileSize);
            if (!in)
            {
                throw std::runtime_error("Ошибка чтения бинарного файла");
            }
        }
        return records;
    }

    void PrintEmployeesTable(const std::vector<employee>& records)
    {
        std::cout << "+------------+------------+------------+\n";
        std::cout << "| " << std::left << std::setw(10) << "ID"
                  << " | Имя        "
                  << "| " << std::right << std::setw(10) << "Часы" << " |\n";
        std::cout << "+------------+------------+------------+\n";
        for (const employee& emp : records)
        {
            const size_t charLen = strnlen(emp.name, sizeof(emp.name));
            const std::string paddedName = ExtractEmployeeName(emp) + std::string(10 - charLen, ' ');
            std::cout << "| " << std::left << std::setw(10) << emp.num
                      << " | " << paddedName
                      << " | " << std::right << std::setw(10) << std::fixed << std::setprecision(2) << emp.hours << " |\n";
        }
        std::cout << "+------------+------------+------------+\n";
    }

    int FindEmployeeIndex(const std::string& filePath, int employeeId, std::mutex& fileMutex)
    {
        std::lock_guard<std::mutex> lock(fileMutex);
        std::ifstream in(Utf8ToWideStr(filePath), std::ios::binary);
        if (!in)
        {
            throw std::runtime_error("Не удалось открыть файл для поиска записи");
        }
        employee rec{};
        int index = 0;
        while (in.read(reinterpret_cast<char*>(&rec), sizeof(rec)))
        {
            if (rec.num == employeeId)
            {
                return index;
            }
            ++index;
        }
        return -1;
    }

    employee ReadEmployeeAt(const std::string& filePath, int index, std::mutex& fileMutex)
    {
        std::lock_guard<std::mutex> lock(fileMutex);
        std::ifstream in(Utf8ToWideStr(filePath), std::ios::binary);
        in.seekg(static_cast<std::streamoff>(index) * static_cast<std::streamoff>(sizeof(employee)), std::ios::beg);
        employee rec{};
        if (!in.read(reinterpret_cast<char*>(&rec), sizeof(rec)))
        {
            throw std::runtime_error("Ошибка чтения записи из файла");
        }
        return rec;
    }

    void WriteEmployeeAt(const std::string& filePath, int index, const employee& rec, std::mutex& fileMutex)
    {
        std::lock_guard<std::mutex> lock(fileMutex);
        std::fstream io(Utf8ToWideStr(filePath), std::ios::binary | std::ios::in | std::ios::out);
        io.seekp(static_cast<std::streamoff>(index) * static_cast<std::streamoff>(sizeof(employee)), std::ios::beg);
        io.write(reinterpret_cast<const char*>(&rec), sizeof(rec));
        io.flush();
        if (!io)
        {
            throw std::runtime_error("Ошибка записи измененной записи в файл");
        }
    }

    std::string GetClientExePath()
    {
        char buffer[MAX_PATH]{};
        const DWORD len = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
        if (len == 0 || len >= MAX_PATH)
        {
            throw std::runtime_error("Ошибка GetModuleFileNameA");
        }
        std::string path(buffer, len);
        const size_t slash = path.find_last_of("\\/");
        path = (slash == std::string::npos) ? "Client.exe" : path.substr(0, slash + 1) + "Client.exe";
        if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            throw std::runtime_error("Не найден файл клиента: " + path);
        }
        return path;
    }

    UniqueHandle LaunchClient(const std::string& clientExe, const std::string& pipeName, int clientIndex)
    {
        std::string cmd = "\"" + clientExe + "\" \"" + pipeName + "\" " + std::to_string(clientIndex);
        STARTUPINFOA si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessA(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, nullptr, &si, &pi))
        {
            throw std::runtime_error("Не удалось запустить Client.exe (код " + std::to_string(GetLastError()) + ")");
        }
        CloseHandle(pi.hThread);
        return UniqueHandle(pi.hProcess);
    }

    struct WorkerThreads
    {
        std::vector<std::thread> threads;

        void JoinAll()
        {
            for (std::thread& t : threads)
            {
                if (t.joinable())
                {
                    CancelSynchronousIo(t.native_handle());
                    t.join();
                }
            }
            threads.clear();
        }

        ~WorkerThreads()
        {
            JoinAll();
        }
    };

    struct ClientProcessGroup
    {
        std::vector<UniqueHandle> handles;
        bool active = true;

        ~ClientProcessGroup()
        {
            if (!active)
            {
                return;
            }
            for (const UniqueHandle& h : handles)
            {
                if (h && WaitForSingleObject(h.get(), 0) != WAIT_OBJECT_0)
                {
                    TerminateProcess(h.get(), 1);
                }
            }
        }
    };

    void ClientWorker(
        int clientIndex,
        HANDLE rawPipe,
        const std::string& filePath,
        std::vector<SRWLOCK>& recordLocks,
        std::mutex& fileMutex,
        std::mutex& logMutex)
    {
        UniqueHandle pipe(rawPipe);

        auto log = [&](const std::string& text)
        {
            std::lock_guard<std::mutex> lock(logMutex);
            std::cout << "[Сервер | Клиент #" << clientIndex << "] " << text << std::endl;
        };

        try
        {
            if (!ConnectNamedPipe(pipe.get(), nullptr))
            {
                const DWORD err = GetLastError();
                if (err == ERROR_OPERATION_ABORTED)
                {
                    return;
                }
                if (err != ERROR_PIPE_CONNECTED)
                {
                    throw std::runtime_error("Ошибка ConnectNamedPipe (код " + std::to_string(err) + ")");
                }
            }

            log("Подключился к каналу.");

            ScopedSrwLock activeLock;
            int lockedIndex = -1;
            int lockedEmployeeId = 0;
            RequestMessage req{};

            while (TryRecvMsg(pipe.get(), req))
            {
                ResponseMessage resp{};

                if (req.type == RequestType::ReadBegin || req.type == RequestType::ModifyBegin)
                {
                    activeLock.Release();
                    lockedIndex = -1;
                    lockedEmployeeId = 0;

                    const int index = FindEmployeeIndex(filePath, req.employeeId, fileMutex);
                    if (index < 0)
                    {
                        resp.status = ResponseStatus::NotFound;
                        log("ID " + std::to_string(req.employeeId) + " не найден.");
                    }
                    else
                    {
                        if (req.type == RequestType::ReadBegin)
                        {
                            activeLock.AcquireShared(&recordLocks[static_cast<size_t>(index)]);
                            log("Выдана блокировка чтения на ID " + std::to_string(req.employeeId) + ".");
                        }
                        else
                        {
                            activeLock.AcquireExclusive(&recordLocks[static_cast<size_t>(index)]);
                            log("Выдана блокировка записи на ID " + std::to_string(req.employeeId) + ".");
                        }
                        lockedIndex = index;
                        resp.record = ReadEmployeeAt(filePath, index, fileMutex);
                        lockedEmployeeId = resp.record.num;
                        resp.status = ResponseStatus::Ok;
                    }
                }
                else if (req.type == RequestType::ModifyCommit)
                {
                    if (!activeLock.IsExclusive() || lockedIndex < 0)
                    {
                        resp.status = ResponseStatus::Error;
                    }
                    else
                    {
                        employee updated = req.record;
                        updated.num = lockedEmployeeId;
                        updated.name[sizeof(updated.name) - 1] = '\0';
                        WriteEmployeeAt(filePath, lockedIndex, updated, fileMutex);
                        resp.record = updated;
                        resp.status = ResponseStatus::Ok;
                        log("Запись ID " + std::to_string(lockedEmployeeId) + " сохранена.");
                    }
                }
                else if (req.type == RequestType::Unlock)
                {
                    if (activeLock.IsHeld())
                    {
                        log("Снята блокировка с ID " + std::to_string(lockedEmployeeId) + ".");
                    }
                    activeLock.Release();
                    lockedIndex = -1;
                    lockedEmployeeId = 0;
                    resp.status = ResponseStatus::Ok;
                }
                else if (req.type == RequestType::Exit)
                {
                    activeLock.Release();
                    log("Завершил работу.");
                    break;
                }
                else
                {
                    resp.status = ResponseStatus::Error;
                }

                SendMsg(pipe.get(), resp);
            }
        }
        catch (const std::exception& ex)
        {
            log(std::string("Ошибка сервера: ") + ex.what());
        }

        FlushFileBuffers(pipe.get());
        DisconnectNamedPipe(pipe.get());
    }
}

int main()
{
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);

    try
    {
        std::cout << "=== СЕРВЕР (Лабораторная работа №5) ===\n\n";

        const std::string filePath = ReadTokenUtf8(
            "Введите имя бинарного файла: ",
            "Ошибка: имя файла не может быть пустым.");

        const int employeeCount = ReadIntInRange("Введите количество сотрудников (1 - 1000): ", 1, MAX_EMPLOYEES);
        std::vector<employee> employees;
        employees.reserve(static_cast<size_t>(employeeCount));

        for (int i = 0; i < employeeCount; ++i)
        {
            std::cout << "\n--- Сотрудник #" << (i + 1) << " ---\n";
            employee emp{};
            while (true)
            {
                emp.num = ReadInt("ID сотрудника: ");
                bool duplicate = false;
                for (const employee& existing : employees)
                {
                    if (existing.num == emp.num)
                    {
                        duplicate = true;
                        break;
                    }
                }
                if (!duplicate)
                {
                    break;
                }
                std::cerr << "Ошибка: сотрудник с таким ID уже существует.\n";
            }
            ReadEmployeeName("Имя (до 9 символов): ", emp.name);
            emp.hours = ReadDoubleNonNegative("Отработанные часы: ");
            employees.push_back(emp);
        }

        CreateEmployeeFile(filePath, employees);
        std::cout << "\nИсходное содержимое файла:\n";
        PrintEmployeesTable(ReadAllEmployees(filePath));

        const int clientCount = ReadIntInRange("\nВведите количество клиентов (1 - 50): ", 1, MAX_CLIENTS);
        const std::string clientExe = GetClientExePath();
        const std::string pipeName = MakePipeName(GetCurrentProcessId());

        std::vector<SRWLOCK> recordLocks(employees.size());
        for (SRWLOCK& lock : recordLocks)
        {
            InitializeSRWLock(&lock);
        }

        std::mutex fileMutex;
        std::mutex logMutex;
        WorkerThreads workers;
        ClientProcessGroup clients;

        for (int i = 0; i < clientCount; ++i)
        {
            HANDLE rawPipe = CreateNamedPipeA(
                pipeName.c_str(),
                PIPE_ACCESS_DUPLEX,
                PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                static_cast<DWORD>(clientCount),
                PIPE_BUFFER_SIZE,
                PIPE_BUFFER_SIZE,
                0,
                nullptr);
            if (rawPipe == INVALID_HANDLE_VALUE)
            {
                throw std::runtime_error("Ошибка CreateNamedPipeA (код " + std::to_string(GetLastError()) + ")");
            }
            workers.threads.emplace_back(
                ClientWorker,
                i + 1,
                rawPipe,
                std::cref(filePath),
                std::ref(recordLocks),
                std::ref(fileMutex),
                std::ref(logMutex));
        }

        std::vector<HANDLE> rawClientHandles;
        rawClientHandles.reserve(static_cast<size_t>(clientCount));
        for (int i = 0; i < clientCount; ++i)
        {
            UniqueHandle proc = LaunchClient(clientExe, pipeName, i + 1);
            rawClientHandles.push_back(proc.get());
            clients.handles.push_back(std::move(proc));
        }

        std::cout << "\n[Сервер] Ожидание завершения всех клиентов...\n\n" << std::flush;
        if (WaitForMultipleObjects(static_cast<DWORD>(rawClientHandles.size()), rawClientHandles.data(), TRUE, INFINITE) == WAIT_FAILED)
        {
            throw std::runtime_error("Ошибка WaitForMultipleObjects (код " + std::to_string(GetLastError()) + ")");
        }

        clients.active = false;
        workers.JoinAll();

        std::cout << "\nМодифицированное содержимое файла:\n";
        PrintEmployeesTable(ReadAllEmployees(filePath));

        while (true)
        {
            const std::string cmd = ReadTokenUtf8(
                "\nВведите 'exit' для завершения сервера: ",
                "Ошибка: введите команду 'exit'.");
            if (cmd == "exit")
            {
                break;
            }
            std::cout << "Неизвестная команда.\n";
        }
    }
    catch (const std::exception& ex)
    {
        std::cerr << "\nОшибка сервера: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}
