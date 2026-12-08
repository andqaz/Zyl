// Проверяет рабочий путь изменения архива и выдачу данных OLE, не требуя запущенного Проводника.
#include "../Desktop/ArchiveExport.h"
#include <shlobj.h>
#include <winrt/base.h>
#include <iostream>
#include <fstream>
#include <thread>

int wmain(int n, wchar_t **v)
{
    try
    {
        if (n < 6)
            return 2;
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        // Состояние имитирует задание из просмотрщика.
        Operation op;
        op.options.home = fs::absolute(v[1]);
        op.options.packThreads = 4;
        op.source = fs::absolute(v[3]);
        op.folder = v[4];
        // Тест передаёт пароль через ввод.
        std::string pass;
        std::getline(std::cin, pass);
        op.password = Wide(pass);
        // Порядок аргументов совпадает с тестовым набором.
        for (int i = 5; i < n; ++i)
            op.selected.emplace_back(v[i]);
        if (std::wstring(v[2]) == L"export")
        {
            // Сеанс указывает на проверяемый архив.
            Session s;
            s.archive = op.source;
            s.password = op.password;
            // Каталог служит исходными данными для выборки.
            auto entries = Catalog(op.options, s.archive, s.password);
            // Объект перетаскивания проверяется через публичный интерфейс COM.
            winrt::com_ptr<IDataObject> object;
            winrt::check_hresult(CreateArchiveExport(op.options, s, entries, op.folder, op.selected, object.put()));
            // Оболочка и приложение договариваются о формате через зарегистрированное имя, а не фиксированное число.
            FORMATETC f{(CLIPFORMAT)RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW), nullptr, DVASPECT_CONTENT, -1,
                        TYMED_HGLOBAL};
            // Носитель содержит группу описателей файлов.
            STGMEDIUM medium{};
            winrt::check_hresult(object->GetData(&f, &medium));
            // Массив доступен только между блокировкой и освобождением HGLOBAL.
            auto desc = (FILEGROUPDESCRIPTORW *)GlobalLock(medium.hGlobal);
            // Порядок аргументов совпадает с тестовым набором.
            for (unsigned i = 0; i < desc->cItems; ++i)
            {
                // Каждому описателю должен соответствовать читаемый поток.
                auto &d = desc->fgd[i];
                // Назначение строится из имени, которое увидел бы Проводник.
                fs::path out = d.cFileName;
                if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                {
                    fs::create_directories(out);
                    continue;
                }
                if (out.has_parent_path())
                    fs::create_directories(out.parent_path());
                // Оболочка и приложение договариваются о формате через зарегистрированное имя, а не фиксированное число.
                FORMATETC file{(CLIPFORMAT)RegisterClipboardFormatW(CFSTR_FILECONTENTS), nullptr, DVASPECT_CONTENT,
                               (LONG)i, TYMED_ISTREAM};
                // Носитель отдельной записи имеет тип потока.
                STGMEDIUM stream{};
                winrt::check_hresult(object->GetData(&file, &stream));

                std::ofstream sink(out, std::ios::binary);
                // Чтение порциями проверяет потоковый экспорт.
                char block[8192];
                // Фактический размер последней порции может быть меньше буфера.
                ULONG read = 0;
                do
                {
                    winrt::check_hresult(stream.pstm->Read(block, sizeof(block), &read));
                    sink.write(block, read);
                } while (read);
                ReleaseStgMedium(&stream);
            }
            GlobalUnlock(medium.hGlobal);
            ReleaseStgMedium(&medium);
            return 0;
        }
        InitJob(op);
        op.change = std::wstring(v[2]) == L"add" ? Operation::Change::Add : Operation::Change::Delete;
        if (std::wstring(v[2]).starts_with(L"batch"))
        {
            if ((n - 5) % 3) return 2;
            op.change = Operation::Change::Batch;
            op.archiveStamp = fs::last_write_time(op.source);
            op.archiveSize = fs::file_size(op.source);
            op.selected.clear();
            for (int i = 5; i < n; i += 3) {
                std::wstring mode = v[i];
                if (mode == L"rename") { op.batch.push_back({v[i+1], {}, false, v[i+2]}); continue; }
                op.batch.push_back({v[i+1], mode == L"delete" ? fs::path{} : fs::path(v[i+2]), mode == L"replace"});
            }
        }
        // Этот режим проверяет прерывание выполняющегося задания.
        bool cancel = std::wstring(v[2]) == L"cancel" || std::wstring(v[2]) == L"batch-cancel";
        // Отмена посылается из другого потока.
        std::thread stopper;
        if (cancel)
        {
            if (op.change != Operation::Change::Batch) op.change = Operation::Change::Add;
            stopper = std::thread([&] {
                Sleep(180);
                SetEvent(op.cancel.value);
                TerminateJobObject(op.job.value, ERROR_CANCELLED);
            });
        }
        UpdateArchive(nullptr, op);
        if (stopper.joinable())
            stopper.join();
        if (!op.error.empty())
            std::cerr << Utf8(op.error) << '\n';
        return !op.published.empty() ? 0 : op.needsPassword ? 3 : 1;
    }
    catch (const winrt::hresult_error &e)
    {
        std::cerr << Utf8(std::wstring(e.message())) << "\n";
        return 1;
    }
    catch (const std::exception &ex)
    {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
