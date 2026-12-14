#include "Common.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
    UniqueHandle ConnectToPipe(const std::string& pipeName)
    {
        for (int attempt = 0; attempt < 100; ++attempt)
        {
            UniqueHandle hPipe(CreateFileA(
                pipeName.c_str(),
                GENERIC_READ | GENERIC_WRITE,
                0,
                nullptr,
                OPEN_EXISTING,
                0,
                nullptr));
            if (hPipe)
            {
                DWORD mode = PIPE_READMODE_MESSAGE;
                if (!SetNamedPipeHandleState(hPipe.get(), &mode, nullptr, nullptr))
                {
                    throw std::runtime_error("Ошибка SetNamedPipeHandleState (код " + std::to_string(GetLastError()) + ")");
                }
                return hPipe;
            }

            const DWORD err = GetLastError();
            if (err == ERROR_PIPE_BUSY)
            {
                WaitNamedPipeA(pipeName.c_str(), 1000);
                continue;
            }
            if (err == ERROR_FILE_NOT_FOUND)
            {
                Sleep(100);
                continue;
            }
            throw std::runtime_error("Ошибка подключения к каналу (код " + std::to_string(err) + ")");
        }
        throw std::runtime_error("Превышено время ожидания подключения к каналу");
    }

    ResponseMessage SendRequest(HANDLE pipe, const RequestMessage& req)
    {
        SendMsg(pipe, req);
        ResponseMessage resp{};
        RecvMsg(pipe, resp);
        if (resp.status == ResponseStatus::Error)
        {
            throw std::runtime_error("Сервер вернул ошибку при обработке запроса");
        }
        return resp;
    }

    void ModifyRecord(HANDLE pipe)
    {
        const int employeeId = ReadInt("Введите ID сотрудника для модификации: ");
        std::cout << "[Ожидание доступа к записи...]\n" << std::flush;

        RequestMessage req{ RequestType::ModifyBegin, employeeId, {} };
        const ResponseMessage beginResp = SendRequest(pipe, req);
        if (beginResp.status == ResponseStatus::NotFound)
        {
            std::cout << "Сотрудник с ID " << employeeId << " не найден.\n";
            return;
        }

        std::cout << "Текущие данные:\n";
        PrintEmployee(beginResp.record);

        employee modified = beginResp.record;
        ReadEmployeeName("Новое имя (до 9 символов): ", modified.name);
        modified.hours = ReadDoubleNonNegative("Новые отработанные часы: ");

        WaitEnter("Нажмите Enter для отправки измененной записи на сервер...");
        const ResponseMessage commitResp = SendRequest(pipe, { RequestType::ModifyCommit, modified.num, modified });
        std::cout << "Запись обновлена:\n";
        PrintEmployee(commitResp.record);

        WaitEnter("Нажмите Enter для завершения доступа к записи...");
        SendRequest(pipe, { RequestType::Unlock, modified.num, {} });
        std::cout << "Доступ к записи завершен.\n";
    }

    void ReadRecord(HANDLE pipe)
    {
        const int employeeId = ReadInt("Введите ID сотрудника для чтения: ");
        std::cout << "[Ожидание доступа к записи...]\n" << std::flush;

        const ResponseMessage beginResp = SendRequest(pipe, { RequestType::ReadBegin, employeeId, {} });
        if (beginResp.status == ResponseStatus::NotFound)
        {
            std::cout << "Сотрудник с ID " << employeeId << " не найден.\n";
            return;
        }

        std::cout << "Полученная запись:\n";
        PrintEmployee(beginResp.record);

        WaitEnter("Нажмите Enter для завершения доступа к записи...");
        SendRequest(pipe, { RequestType::Unlock, employeeId, {} });
        std::cout << "Доступ к записи завершен.\n";
    }
}

int main(int argc, char* argv[])
{
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);

    try
    {
        std::string pipeName;
        if (argc >= 2 && argv[1][0] != '\0')
        {
            pipeName = argv[1];
        }
        else
        {
            pipeName = ReadTokenUtf8(
                "Введите имя именованного канала: ",
                "Ошибка: имя канала не может быть пустым.");
        }

        if (argc >= 3 && argv[2][0] != '\0')
        {
            SetConsoleTitleA(("Client #" + std::string(argv[2])).c_str());
        }

        std::cout << "=== КЛИЕНТ ===\nПодключение к каналу: " << pipeName << "...\n";
        UniqueHandle hPipe = ConnectToPipe(pipeName);
        std::cout << "Подключение установлено.\n";

        while (true)
        {
            std::cout << "\n1. Модификация записи файла\n"
                      << "2. Чтение записи\n"
                      << "3. Выход из цикла\n";
            const int choice = ReadIntInRange("Ваш выбор (1 - 3): ", 1, 3);

            if (choice == 1)
            {
                ModifyRecord(hPipe.get());
            }
            else if (choice == 2)
            {
                ReadRecord(hPipe.get());
            }
            else
            {
                SendMsg(hPipe.get(), RequestMessage{ RequestType::Exit, 0, {} });
                break;
            }
        }
    }
    catch (const std::exception& ex)
    {
        std::cerr << "\nОшибка клиента: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}
