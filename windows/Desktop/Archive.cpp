// Читает каталог, открывает рабочую копию одного файла и проверяет содержимое перед атомарной заменой архива.
#include "Process.h"
#ifdef ZYL_WINUI
#include "../WinUIPrototype/SmallZipCatalog.h"
#endif
#include "MemberPreview.h"
#include "../../shared/formats.h"
#include <fstream>
#include <shellapi.h>
#include <shlwapi.h>
struct Scratch
{
    // Рабочий каталог удаляется владельцем при выходе из области видимости.
    fs::path dir;

    ~Scratch()
    {
        // Вариант файлового API с кодом ошибки позволяет проверить результат без исключения.
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

std::vector<Entry> Catalog(const Options &o, const fs::path &archive, const std::wstring &pass, unsigned codePage, std::wstring *autoEncoding, HANDLE ownerJob, CatalogPreview *preview, std::stop_token stop)
{
#ifdef ZYL_WINUI
    if (!codePage && pass.empty() && !_wcsicmp(archive.extension().c_str(), L".zip"))
        if (auto entries = SmallZipCatalog(archive, autoEncoding, stop))
            return std::move(*entries);
#endif
    // Каталог принадлежит этому вызову до явной передачи сеансу.
    Scratch scratch{Workspace(fs::temp_directory_path())};
    auto output = scratch.dir / L"catalog.bin";
    Command(o.home / L"zyl.exe", {L"catalog", L"-viewer-dates", L"-cp", std::to_wstring(codePage), L"--", archive}, o.home, pass, output, ownerJob, UINT64_MAX, stop);
    return ReadViewerCatalog(output, codePage, autoEncoding, preview, stop);

}

static bool Equal(const fs::path &a, const fs::path &b)
{
    if (fs::file_size(a) != fs::file_size(b))
        return false;

    std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
    // Два буфера одинаковой ёмкости позволяют сравнить большие файлы без загрузки целиком.
    char p[32768], q[32768];
    if (!x || !y)
        throw std::runtime_error("Read");
    while (x.read(p, sizeof(p)) || x.gcount())
    {
        y.read(q, x.gcount());
        if (y.gcount() != x.gcount() || memcmp(p, q, x.gcount()))
            return false;
    }
    if (x.bad() || y.bad())
        throw std::runtime_error("Read");
    return true;
}

static bool Safe(const fs::path &path)
{
    if (path.empty() || path.has_root_path())
        return false;
    for (auto &part : path)
    {
        // Проверяем каждый компонент имени по правилам Windows.
        auto s = part.wstring();
        if (s.empty() || s.back() == L'.' || s.back() == L' ' || s.find_first_of(L":*?\"<>|") != s.npos)
            return false;
        for (auto c : s)
            if (c < 32)
                return false;
        // Зарезервированные имена устройств недопустимы и с расширением.
        auto stem = s.substr(0, s.find(L'.'));
        CharUpperBuffW(stem.data(), static_cast<DWORD>(stem.size()));
        if (stem == L"CON" || stem == L"PRN" || stem == L"NUL" || stem == L"AUX" || stem == L"CONIN$" ||
            stem == L"CONOUT$" ||
            ((stem.starts_with(L"COM") || stem.starts_with(L"LPT")) && stem.size() == 4 &&
             wcschr(L"123456789¹²³", stem[3])))
            return false;
    }
    return true;
}

void PreviewMember(HWND owner, const Options &o, const Session &session, const Entry &entry,
                   unsigned depth, const std::function<void(const fs::path &)> &browse, std::stop_token stop)
{
    constexpr uint64_t mib = 1ull << 20;
    constexpr unsigned maxDepth = 3;
    const auto name = fs::path(entry.name).filename();
    if (!Safe(name)) throw std::runtime_error(Utf8(o.text(L"Invalid")));
    const bool archive = zylFormatForPath(name.c_str()) != nullptr;
    const bool image = PathMatchSpecW(name.c_str(), L"*.bmp;*.png;*.jpg;*.jpeg;*.gif;*.tif;*.tiff;*.ico");
    const auto limit = (archive ? 256 : image ? 32 : 2) * mib;
    if (archive && depth >= maxDepth) throw std::runtime_error(Utf8(o.text(L"NestedDepth")));
    if (entry.size > limit) throw std::runtime_error(Utf8(o.text(L"PreviewLimit")));
    if (fs::file_size(session.archive) != session.size || fs::last_write_time(session.archive) != session.stamp)
        throw std::runtime_error(Utf8(o.text(L"SelectionReadError")));

    Scratch scratch{Workspace(fs::temp_directory_path())};
    const auto file = scratch.dir / name;
    try {
        Command(o.home / L"zyl.exe", {L"read", L"-cp", std::to_wstring(entry.codePage), L"--",
                session.archive, entry.name}, o.home, session.password, file, nullptr, entry.size, stop);
        if (stop.stop_requested()) return;
    } catch (const std::length_error &) {
        throw std::runtime_error(Utf8(o.text(L"SelectionReadError")));
    }
    if (fs::file_size(file) != entry.size) throw std::runtime_error(Utf8(o.text(L"SelectionReadError")));
    if (archive) {
        // Метка источника нужна и файлам, извлекаемым из внутреннего архива.
        const auto zone = session.archive.wstring() + L":Zone.Identifier";
        if (GetFileAttributesW(zone.c_str()) != INVALID_FILE_ATTRIBUTES &&
            !CopyFileW(zone.c_str(), (file.wstring() + L":Zone.Identifier").c_str(), FALSE))
            throw std::system_error(GetLastError(), std::system_category());
        browse(file);
    } else {
        ShowFilePreview(owner, o, file, image);
    }
}

bool EntryModified(const Session &s)
{
    return !s.file.empty() && fs::exists(s.file) && !Equal(s.file, s.work / L"original");
}

void Release(Session &s)
{
    if (!s.work.empty() && fs::exists(s.file) && fs::exists(s.work / L"original") &&
        Equal(s.file, s.work / L"original"))
    {
        // Вариант файлового API с кодом ошибки позволяет проверить результат без исключения.
        std::error_code ec;
        fs::remove_all(s.work, ec);
    }
    s.work.clear();
    s.file.clear();
    s.member.clear();
}

void PrepareEntry(HWND w, const Options &o, Session &s, const Entry &e)
{
    // Архивное имя будет помещено под закрытый каталог сеанса.
    fs::path relative = e.name;
    if (!Safe(relative))
        throw std::runtime_error(Utf8(o.text(L"Invalid")));
    if (!s.file.empty() && !Equal(s.file, s.work / L"original"))
    {
        // Предыдущая рабочая копия может содержать несохранённые изменения.
        auto msg = o.text(L"Changes");
        msg.replace(msg.find(L"{0}"), 3, s.file.wstring());
        MessageBoxW(w, msg.c_str(), L"Zyl", MB_OK);
    }
    Release(s);
    // Каталог принадлежит этому вызову до явной передачи сеансу.
    Scratch scratch{Workspace(fs::temp_directory_path())};
    // Внешний редактор получает копию с исходным расширением.
    auto file = scratch.dir / L"files" / relative;
    fs::create_directories(file.parent_path());
    // Фиксируем состояние архива до передачи документа внешнему редактору.
    auto stamp = fs::last_write_time(s.archive);
    // Размер служит дополнительным признаком изменения исходного архива.
    auto size = fs::file_size(s.archive);
    Command(o.home / L"zyl.exe", {L"read", L"-cp", std::to_wstring(s.codePage), L"--", s.archive, e.name}, o.home, s.password, file);
    if (fs::file_size(file) != e.size)
        throw std::runtime_error("Size");
    fs::copy_file(file, scratch.dir / L"original");
    // Рабочая копия наследует метку происхождения архива, которую Windows учитывает при открытии.
    auto zone = s.archive.wstring() + L":Zone.Identifier";
    if (GetFileAttributesW(zone.c_str()) != INVALID_FILE_ATTRIBUTES &&
        !CopyFileW(zone.c_str(), (file.wstring() + L":Zone.Identifier").c_str(), FALSE))
        throw std::system_error(GetLastError(), std::system_category());
    s.work = scratch.dir;
    scratch.dir.clear();
    s.file = file;
    s.member = e.name;
    s.encrypted = e.encrypted;
    s.stamp = stamp;
    s.size = size;
}

void SaveEntry(HWND w, const Options &o, Session &s)
{
    if (s.file.empty())
        return;
    if (Equal(s.file, s.work / L"original"))
    {
        MessageBoxW(w, o.text(L"NoChange").c_str(), L"Zyl", MB_OK);
        return;
    }
    // Состояние проверяется повторно после захвата блокировки.
    auto check = [&] {
        if (fs::file_size(s.archive) != s.size || fs::last_write_time(s.archive) != s.stamp)
        {
            // Сообщаем путь к копии, чтобы пользователь мог сохранить изменения вручную.
            auto m = o.text(L"Changed");
            m.replace(m.find(L"{0}"), 3, s.file.wstring());
            throw std::runtime_error(Utf8(m));
        }
    };
    check();
    // Каталог принадлежит этому вызову до явной передачи сеансу.
    Scratch scratch{Workspace(s.archive.parent_path())};
    // Новую версию строим рядом с исходной для последующей замены на том же томе.
    auto candidate = scratch.dir / (L"archive" + s.archive.extension().wstring());
    // Рабочая директория кодировщика воспроизводит внутреннее имя записи.
    auto staging = scratch.dir / L"files";
    // Эта версия документа остаётся стабильной во время проверки.
    auto copy = staging / fs::path(s.member);
    fs::create_directories(copy.parent_path());
    fs::copy_file(s.file, copy);
    // Стандартный вывод не должен попадать в байты проверяемого документа.
    auto log = scratch.dir / L"stdout";
    // Обычная и зашифрованная запись требуют разных путей обновления.
    bool zip = !_wcsicmp(s.archive.extension().c_str(), L".zip");
    if (zip && !s.encrypted && !s.codePage)
        Command(o.home / L"zyl.exe", {L"replace", s.archive, s.member, copy, candidate}, staging, L"", log);
    else
    {
        // Ключи обновления направляют изменения в отдельный файл-кандидат.
        std::vector<std::wstring> args = {L"u", L"-spd", L"-mx=1", L"-u-", L"-up1q1r0x2y2z2w2!" + candidate.wstring()};
        if (s.codePage) args.push_back(L"-mcp=" + std::to_wstring(s.codePage));
        if (!s.password.empty())
        {
            args.push_back(L"-p");
            args.push_back(zip ? L"-mem=AES256" : L"-mhe=on");
        }
        args.insert(args.end(), {L"--", s.archive, s.member});
        Command(o.home / L"7z.exe", args, staging,
                s.password.empty() ? L"" : s.password + L"\n" + s.password + L"\n" + s.password, log);
    }
    // Читаем изменённую запись из готового архива и сравниваем с рабочей копией перед публикацией.
    auto verified = scratch.dir / L"verified";
    Command(o.home / L"zyl.exe", {L"read", L"-cp", std::to_wstring(s.codePage), L"--", candidate, s.member}, staging, s.password, verified);
    if (!Equal(copy, verified))
        throw std::runtime_error("Verification failed");
    // Имя блокировки общее для параллельных сохранений одного архива.
    auto lockPath = s.archive.wstring() + L".zyl-save.lock";
    // Эксклюзивный файл сериализует сохранения. Дескриптор удаляет его при закрытии.
    Handle gate(CreateFileW(lockPath.c_str(), DELETE, 0, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr));
    if (gate.value == INVALID_HANDLE_VALUE)
        throw std::system_error(GetLastError(), std::system_category());
    check();
    if (!ReplaceFileW(s.archive.c_str(), candidate.c_str(), nullptr, 0, nullptr, nullptr))
        throw std::system_error(GetLastError(), std::system_category());
    s.stamp = fs::last_write_time(s.archive);
    s.size = fs::file_size(s.archive);
    fs::copy_file(copy, s.work / L"original", fs::copy_options::overwrite_existing);
}
