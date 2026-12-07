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
        Operation op;
        op.options.home = fs::absolute(v[1]);
        op.options.packThreads = 4;
        op.source = fs::absolute(v[3]);
        op.folder = v[4];
        std::string pass;
        std::getline(std::cin, pass);
        op.password = Wide(pass);
        for (int i = 5; i < n; ++i)
            op.selected.emplace_back(v[i]);
        if (std::wstring(v[2]) == L"export")
        {
            Session s;
            s.archive = op.source;
            s.password = op.password;
            auto entries = Catalog(op.options, s.archive, s.password);
            winrt::com_ptr<IDataObject> object;
            winrt::check_hresult(CreateArchiveExport(op.options, s, entries, op.folder, op.selected, object.put()));
            FORMATETC f{(CLIPFORMAT)RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW), nullptr, DVASPECT_CONTENT, -1,
                        TYMED_HGLOBAL};
            STGMEDIUM medium{};
            winrt::check_hresult(object->GetData(&f, &medium));
            auto desc = (FILEGROUPDESCRIPTORW *)GlobalLock(medium.hGlobal);
            for (unsigned i = 0; i < desc->cItems; ++i)
            {
                auto &d = desc->fgd[i];
                fs::path out = d.cFileName;
                if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                {
                    fs::create_directories(out);
                    continue;
                }
                if (out.has_parent_path())
                    fs::create_directories(out.parent_path());
                FORMATETC file{(CLIPFORMAT)RegisterClipboardFormatW(CFSTR_FILECONTENTS), nullptr, DVASPECT_CONTENT,
                               (LONG)i, TYMED_ISTREAM};
                STGMEDIUM stream{};
                winrt::check_hresult(object->GetData(&file, &stream));

                std::ofstream sink(out, std::ios::binary);
                char block[8192];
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
        bool cancel = std::wstring(v[2]) == L"cancel";
        std::thread stopper;
        if (cancel)
        {
            op.change = Operation::Change::Add;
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
