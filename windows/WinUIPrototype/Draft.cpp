// Панель создания архива использует выделение из общего списка. Объекты панели
// живут только пока она открыта. Пути сохраняются при переходах между папками.
#include "../../shared/formats.h"
#include "../Desktop/ArchiveDrop.h"
#include "../Desktop/Process.h"
#include "Locale.h"
#include "Prompts.h"
#include "Shell.h"
#include <set>

namespace
{
constexpr unsigned volumesMiB[] = {0, 1, 10, 50, 100, 500, 700, 1024, 2048, 4095};
}

struct Shell::ComposerState
{
    controls::Grid panel;
    std::vector<const ZylFormat *> formats, tar;
    std::vector<std::wstring> paths;
    controls::ComboBox format, method, level, volume;
    controls::TextBox target;
    controls::ListView inputs;
    std::wstring lastSuffix, suggestedPath;
    bool updating{};
    template <class T> T find(const wchar_t *id) const
    {
        return panel.FindName(id).as<T>();
    }

    explicit ComposerState(const Options &o)
        : panel(ui::Markup::XamlReader::Load(hstring(LocalMarkup(Wide(ReadBytes(o.home / L"Draft.xaml")))))
                    .as<controls::Grid>()),
          format(find<controls::ComboBox>(L"Format")), method(find<controls::ComboBox>(L"Method")),
          level(find<controls::ComboBox>(L"Level")), volume(find<controls::ComboBox>(L"Volume")),
          target(find<controls::TextBox>(L"Target")), inputs(find<controls::ListView>(L"Inputs"))
    {
        for (auto &type : zylFormats)
        {
            if (!wcscmp(type.role, L"alias") || !wcscmp(type.role, L"view"))
                continue;
            if (std::wstring_view(type.ext).starts_with(L"tar"))
            {
                tar.push_back(&type);
                if (tar.size() > 1)
                    continue;
            }
            formats.push_back(&type);
            std::wstring label = type.ext;
            CharUpperBuffW(label.data(), DWORD(label.size()));
            format.Items().Append(winrt::box_value(hstring(label)));
        }
        formats.push_back(nullptr);
        format.Items().Append(winrt::box_value(L"EXE · SFX"));
        auto initial = zylDefaultFormat(o.format);
        auto it = std::find(formats.begin(), formats.end(), initial);
        if (it == formats.end())
            it = std::find(formats.begin(), formats.end(), tar.front());
        format.SelectedIndex(int(it - formats.begin()));
        level.SelectedIndex(o.level);
        volume.Header(winrt::box_value(hstring(o.text(L"VolumeSize"))));
        for (auto n : volumesMiB)
            volume.Items().Append(
                winrt::box_value(hstring(n ? std::to_wstring(n) + L" " + o.text(L"VolumeUnit") : o.text(L"NoSplit"))));
        volume.SelectedIndex(0);
        setFormat();
        auto algorithm = std::find(tar.begin(), tar.end(), initial);
        if (algorithm != tar.end())
            method.SelectedIndex(int(algorithm - tar.begin()));
    }
    const wchar_t *extension() const
    {
        auto type = formats.at(format.SelectedIndex());
        if (type == tar.front())
            type = tar.at(method.SelectedIndex());
        return type ? type->ext : L"exe";
    }
    void setFormat()
    {
        updating = true;
        auto type = formats.at(format.SelectedIndex());
        method.Items().Clear();
        if (type == tar.front())
        {
            for (auto t : tar)
            {
                std::wstring ext = t->ext;
                method.Items().Append(
                    winrt::box_value(hstring(ext == L"tar" ? std::wstring(Tr(L"Без сжатия")) : ext.substr(4))));
            }
        }
        else
            method.Items().Append(winrt::box_value(hstring(!type || !wcscmp(type->ext, L"7z") ? L"LZMA2"
                                                           : !wcscmp(type->ext, L"zip")       ? L"Deflate"
                                                                                              : Tr(L"Автоматически"))));
        method.SelectedIndex(0);
        method.IsEnabled(type == tar.front());
        bool edit = type && !wcscmp(type->role, L"edit");
        volume.IsEnabled(edit);
        if (!edit)
            volume.SelectedIndex(0);
        for (auto key : {L"Password", L"Confirm"})
        {
            auto box = find<controls::PasswordBox>(key);
            box.IsEnabled(edit || !type);
            if (!box.IsEnabled())
                box.Password(L"");
        }
        updating = false;
    }
    void update()
    {
        if (updating)
            return;
        auto type = formats.at(format.SelectedIndex());
        level.IsEnabled(type != tar.front() || method.SelectedIndex() > 0);
        std::wstring suffix = L"." + std::wstring(extension());
        auto current = std::wstring(target.Text());
        if ((current.empty() || current == suggestedPath) && !paths.empty())
        {
            fs::path first = paths.front();
            std::error_code ec;
            auto base = paths.size() > 1 ? first.parent_path().filename()
                                         : (fs::is_directory(first, ec) || (type && !wcscmp(type->role, L"single"))
                                                ? first.filename()
                                                : first.stem());
            if (base.empty())
                base = L"Archive";
            auto stem = first.parent_path() / base;
            auto dest = fs::path(stem.wstring() + suffix);
            for (int n = 2; fs::exists(dest, ec) && n < 1000; ++n)
                dest = stem.wstring() + L" (" + std::to_wstring(n) + L")" + suffix;
            suggestedPath = dest.wstring();
            target.Text(suggestedPath);
            target.SelectionStart(int(dest.wstring().size()));
        }
        else if (!current.empty() && lastSuffix != suffix && current.ends_with(lastSuffix))
            target.Text(current.substr(0, current.size() - lastSuffix.size()) + suffix);
        lastSuffix = suffix;
        find<controls::TextBlock>(L"Status").Text(Tr(L"Элементов: ") + std::to_wstring(paths.size()));
        find<controls::Button>(L"Publish").IsEnabled(!paths.empty());
    }
    void append(const std::vector<std::wstring> &added)
    {
        auto less = [](auto &a, auto &b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; };
        std::set<std::wstring, decltype(less)> known(paths.begin(), paths.end(), less);
        for (auto &path : added)
            if (known.insert(path).second)
            {
                paths.push_back(path);
                inputs.Items().Append(winrt::box_value(hstring(fs::path(path).filename().wstring())));
            }
        update();
    }
};

void Shell::CloseComposer()
{
    if (!composer || packing)
        return;
    auto host = item<controls::Border>(L"Composer");
    host.Visibility(ui::Visibility::Collapsed);
    host.Child(nullptr);
    composer.reset();
    Panels();
    Inspect();
}

void Shell::BindComposer()
{
    root.PreviewKeyDown([this](auto &&, ui::Input::KeyRoutedEventArgs const &e) {
        if (!composer || popup || busy || inSettings)
            return;
        using Key = winrt::Windows::System::VirtualKey;
        if (e.Key() == Key::Escape)
        {
            e.Handled(true);
            CloseComposer();
        }
        else if (e.Key() == Key::S && GetKeyState(VK_CONTROL) < 0)
        {
            e.Handled(true);
            SaveDraft();
        }
    });
}

void Shell::Create(const std::vector<std::wstring> &initial)
{
    auto paths = initial;
    if (paths.empty() && Disk())
        for (auto &name : Selection())
            paths.push_back((directory / name).wstring());
    if (composer)
    {
        composer->append(paths);
        return;
    }
    composer = std::make_shared<ComposerState>(options);
    auto &d = *composer;
    auto host = item<controls::Border>(L"Composer");
    host.Child(d.panel);
    host.Visibility(ui::Visibility::Visible);
    d.append(paths);
    d.format.SelectionChanged([this](auto &&, auto &&) {
        if (composer)
        {
            composer->setFormat();
            composer->update();
        }
    });
    d.method.SelectionChanged([this](auto &&, auto &&) {
        if (composer)
            composer->update();
    });
    d.inputs.SelectionChanged([this](auto &&, auto &&) {
        if (composer)
            composer->find<controls::Button>(L"DropSource").IsEnabled(composer->inputs.SelectedItems().Size() > 0);
    });
    d.find<controls::Button>(L"DropSource").Click([this](auto &&, auto &&) {
        auto &d = *composer;
        for (int i = int(d.paths.size()) - 1; i >= 0; --i)
        {
            uint32_t pos{};
            if (d.inputs.SelectedItems().IndexOf(d.inputs.Items().GetAt(i), pos))
            {
                d.inputs.Items().RemoveAt(i);
                d.paths.erase(d.paths.begin() + i);
            }
        }
        if (d.paths.empty())
            d.target.Text(L"");
        d.update();
    });
    d.find<controls::Button>(L"Close").Click([this](auto &&, auto &&) { CloseComposer(); });
    d.find<controls::Button>(L"Publish").Click([this](auto &&, auto &&) { SaveDraft(); });
    d.find<controls::Button>(L"Include").Click([this](auto &&, auto &&) { Guard([this] { Create(); }); });
    d.find<controls::Button>(L"BrowseSources").Click([this](auto &&, auto &&) {
        Guard([this] { composer->append(PickInputs(hwnd, options.text(L"UseSelection").c_str())); });
    });
    d.find<controls::Button>(L"BrowseTarget").Click([this](auto &&, auto &&) {
        Guard([this] {
            fs::path suggested = composer->target.Text().c_str();
            if (!suggested.is_absolute())
                suggested = directory / (L"Archive." + std::wstring(composer->extension()));
            auto path = PickArchiveDestination(hwnd, options, suggested, composer->extension(), composer->paths);
            if (!path.empty())
                composer->target.Text(path.wstring());
        });
    });
    Panels();
    Inspect();
}

void Shell::SaveDraft()
{
    Guard([this] {
        auto &d = *composer;
        if (d.paths.empty())
            return;
        auto job = std::make_shared<Operation>();
        job->options = options;
        job->options.level = d.level.SelectedIndex();
        job->create = true;
        job->source = d.paths.front();
        if (d.paths.size() > 1)
            job->selected = d.paths;
        job->password = d.find<controls::PasswordBox>(L"Password").Password();
        if (job->password != std::wstring(d.find<controls::PasswordBox>(L"Confirm").Password()))
            throw std::runtime_error(Utf8(Tr(L"Пароли не совпадают.")));
        auto type = d.formats.at(d.format.SelectedIndex());
        if (type && !wcscmp(type->role, L"single") && (d.paths.size() != 1 || !fs::is_regular_file(job->source)))
            throw std::runtime_error(Utf8(options.text(L"SingleFileOnly")));
        job->output = d.target.Text().c_str();
        auto &dest = job->output;
        if (dest.is_relative())
            dest = directory / dest;
        dest = dest.lexically_normal();
        auto suffix = L"." + std::wstring(d.extension());
        if (dest.filename().empty() || !fs::is_directory(dest.parent_path()) || fs::is_directory(dest) ||
            dest.wstring().size() <= suffix.size() ||
            _wcsicmp(dest.c_str() + dest.native().size() - suffix.size(), suffix.c_str()))
            throw std::runtime_error(Utf8(Tr(L"Путь архива") + std::wstring(L" · *") + suffix));
        bool exists = fs::exists(dest);
        for (auto &path : d.paths)
        {
            if (exists && fs::equivalent(path, dest))
                throw std::runtime_error(Utf8(options.text(L"ArchiveDestinationConflict")));
            if (fs::is_directory(path))
            {
                auto relative = fs::relative(dest.parent_path(), path);
                if (!relative.empty() && !relative.is_absolute() && *relative.begin() != L"..")
                    throw std::runtime_error(Utf8(options.text(L"ArchiveDestinationConflict")));
            }
        }
        job->volumeMiB = volumesMiB[d.volume.SelectedIndex()];
        if (job->volumeMiB && (exists || fs::exists(dest.wstring() + L".001")))
            throw std::runtime_error(Utf8(options.text(L"VolumeExists")));
        if (exists &&
            !ConfirmAction(root, options.text(L"ConflictCaption"), dest.wstring(), options.text(L"ConflictReplace")))
            return;
        job->destinationMode = exists ? Operation::Destination::Replace : Operation::Destination::Exact;
        StartTransfer(job);
    });
}