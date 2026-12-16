// Управляет состоянием окна WinUI. Выдача разделяет память с каталогом,
// пока ListView по требованию создаёт контейнеры для видимых элементов.
#pragma once
#include "WinUI.h"
#include <optional>

// Источник индексов для ListView. Создаёт объекты только при запросе строки.
Object VirtualIndices(uint32_t count);

struct CatalogData
{
    std::vector<Entry> entries;
    ArchiveIndex index;
    std::wstring autoEncoding;
    explicit CatalogData(std::vector<Entry> data, std::stop_token stop = {})
        : entries(std::move(data)), index(entries, stop)
    {
    }
};

struct ViewData
{
    std::shared_ptr<CatalogData> data;
    ArchiveRows rows;
    std::wstring prefix;
};

// Результаты фонового чтения до создания окна. Поток завершается до снятия блокировки.
struct CatalogRead
{
    std::unique_ptr<Handle> lock;
    std::future<std::vector<Entry>> first;
    std::future<std::shared_ptr<ViewData>> result;
    std::jthread worker;

    // Запускает чтение после блокировки файла. Ошибки декодера передаются через result.
    void Start(fs::path home, fs::path path, std::wstring password, unsigned page, std::wstring prefix, int sort,
               bool desc);
};

class QuickTask;
namespace transfer { class Activity; struct Snapshot; }
class Shell
{
    // Значения соответствуют индексам списка в настройках и сохраняются в winui.ini.
    enum class Material
    {
        None,
        Acrylic,
        Mica,
        MicaAlt
    };
    Material material{Material::Mica};
    void InitAppearance();
    void ApplyMaterial(Material value);
    ui::Window window;
    controls::Grid root;
    controls::ListView list;
    controls::AutoSuggestBox search;
    bool wholeArchive{};
    HWND hwnd{};
    Options options;
    Session session;
    std::vector<fs::path> parents, scratch;
    void Navigate(std::wstring prefix);
    std::vector<PendingChange> pending;
    struct ArchiveClipboard
    {
        fs::path archive;
        fs::file_time_type stamp;
        std::vector<std::wstring> names;
        DWORD sequence{};
        bool move{};
    } clipboard;
    bool CanPaste() const;
    void FileAction(std::wstring_view action);
    std::vector<fs::path> editInputs;
    std::vector<std::future<void>> inputCleanup;
    void ReleaseInputs();
    std::map<std::wstring, Session> edits;
    bool batch{}, busy{};
    bool CanLeave();
    bool Password();
    bool Editable() const;
    std::vector<std::wstring> Selection();
    void Change(std::vector<PendingChange> changes);
    void Commit();
    void Edit(std::wstring_view action);
    void Add(const std::vector<std::wstring> &paths);
    std::map<std::wstring, controls::AppBarButton> secondary;
    std::map<std::wstring, controls::MenuFlyoutItem> contextItems;
    /// Выполняет фоновую сверку папки с архивом или работу со списком SHA-256.
    void Hashes(std::wstring_view action);
    /// Предлагает изменения открытого ZIP по готовому отчёту, не отмечая их автоматически.
    void SelectZIPChanges(const fs::path &source, const fs::path &dir, std::shared_ptr<const fs::path> plan);
    /// Собирает и проверяет временный ZIP. Заменяет открытый архив только после проверки.
    void ApplyZIPChanges(const fs::path &dir, std::shared_ptr<const fs::path> plan, std::string selection);
    /// Подтверждает формат и ставит выбранные архивы в очередь перепаковки.
    void ConvertBatch();
    void BindActions();
    void BindZipEncoding();
    void UpdateActions();
    void CommandAction(std::wstring_view name);
    void Preferences();
    bool Progress(Operation &job, bool converting = false, QuickTask *quick = nullptr,
                  transfer::Activity *retry = nullptr);
    /// Повторяет подтверждённые задания по снимкам. Успешные операции пропускаются.
    void RetryOperations(const std::vector<transfer::Snapshot> &rows);
    fs::path directory = fs::current_path(), nextDirectory;
    std::vector<fs::path> crumbs;
    void Browse(fs::path path);
    void DiskHeader();
    // История содержит только адреса, без паролей и каталогов с записями архива.
    struct Location
    {
        fs::path path;
        std::vector<fs::path> chain;
        std::wstring prefix;
        bool disk{};
        unsigned page{};
        fs::file_time_type outerStamp{};
    };
    std::vector<Location> history;
    size_t current{};
    std::optional<size_t> destination;
    void BindHistory();
    void Travel(int direction);
    void RecordLocation();
    void UpdateHistory();
    void RejectDestination();
    struct ArchiveState
    {
        Session session;
        std::vector<fs::path> chain;
        std::vector<std::unique_ptr<Handle>> locks;
        fs::file_time_type outerStamp{};
    };
    std::optional<ArchiveState> opening;
    std::vector<std::unique_ptr<Handle>> archiveLocks;
    fs::file_time_type outerStamp{};
    void AcceptArchive();
    void BindPlaces();
    void LoadPlaces();
    void HighlightPlace();
    void GoTo(const fs::path &path);
    void EditLocation();
    void BindSearch();
    void OpenSearch();
    void CloseSearch();
    void BindDividers();
    void LayoutDate(const controls::Grid &row) const;
    bool compactRows{};
    double placesWidth{}, detailsWidth{};
    void PlaceIcon(const controls::Image &target, const fs::path &path);
    void FileImage(const controls::Image &target, const Entry &entry, bool large);
    void ArchiveAddress();
    void Create(const std::vector<std::wstring> &paths = {});
    void CloseComposer();
    void BindComposer();
    void SaveDraft();
    struct ComposerState;
    std::shared_ptr<ComposerState> composer;
    bool packing{};
    unsigned activeTransfers{};
    bool closeAfterTransfers{};
    /// Запускает независимую задачу с собственным приёмником сообщений прогресса.
    winrt::fire_and_forget TransferAsync(std::shared_ptr<Operation> job);
    void StartTransfer(std::shared_ptr<Operation> job);
    void ConvertSfx(const fs::path &source, bool beside);
    void RunCommand(QuickTask &task);

    bool Disk() const
    {
        return archive.empty();
    }
    void Extract(bool all = false);
    void ShowExternal();
    void ClearEdits();
    void Guard(std::function<void()> action);
    void OpenNew(const fs::path &path);
    void Preview(bool inlineView = false);
    void ShowDocument(const fs::path &file, bool image);
    friend void ShowFilePreview(HWND, const Options &, const fs::path &, bool);
    std::stop_source previewStop{std::nostopstate};
    bool closeRequested{};
    bool inlinePreview{}, reading{}, infoVisible = true, previewTab = false;

    std::map<std::wstring, ui::Media::ImageSource> icons;
    void Panels();
    void Inspect();

    ui::Media::ImageSource Icon(const Entry &entry, bool large);
    fs::path archive;
    std::wstring folder;
    int column{};
    bool reverse{}, loading{}, reset{};
    std::shared_ptr<ViewData> visible;
    std::shared_ptr<CatalogData> catalog;
    std::future<std::vector<Entry>> first;
    std::future<std::shared_ptr<ViewData>> result;
    std::jthread worker;
    ui::DispatcherTimer timer;
    ui::DispatcherTimer releaseMemory;
    template <typename T> T item(const wchar_t *name)
    {
        auto element = root.FindName(name);
        if (!element)
        {
            // WinUI переносит команды в выпадающее меню с отдельной областью имён.
            auto tools = root.FindName(L"Tools").try_as<controls::CommandBar>();
            if (tools)
                for (auto command : tools.PrimaryCommands())
                    if (auto control = command.try_as<ui::FrameworkElement>(); control && control.Name() == name)
                        return control.as<T>();
            OutputDebugStringW(name);
            throw winrt::hresult_error(E_INVALIDARG, winrt::hstring(name));
        }
        return element.as<T>();
    }
    void Open(fs::path path, std::wstring password = {}, unsigned page = 0, std::vector<fs::path> chain = {},
              std::wstring prefix = {}, CatalogRead *early = nullptr);
    void Refresh();
    void Tick();
    void Display(std::shared_ptr<ViewData> view, bool complete);
    void Prepare(controls::ContainerContentChangingEventArgs const &args);
    void Enter();
    void Connect();
    void Dialog(std::wstring_view title, std::wstring_view message, bool large = false);
    void About();
    std::wstring VersionCaption() const;
    void ShowDialog(std::wstring_view title, const ui::FrameworkElement &panel, bool large = false);
    controls::ContentDialog popup{nullptr};
    controls::NavigationView preferences{nullptr};
    bool inSettings{};
    void LeavePreferences();
    void SetDetails(bool enabled);
    void InitUpdates();
    void BindUpdates(const controls::NavigationView &panel);
    ui::DispatcherTimer centerTimer{nullptr};
    ui::DispatcherTimer updateTimer{nullptr};
    bool CanDropFiles() const;
    winrt::fire_and_forget Drop(ui::DragEventArgs args);

  public:
    /// Завершает чтение каталога и освобождает временные файлы просмотра.
    ~Shell();
    /// Подключает центр операций к окну, при запуске из баннера выделяет нужную запись.
    void BindCenter(std::wstring focus, bool restoreInterrupted);
    /// Настраивает окно, подключает обработчики и открывает начальный архив при наличии.
    Shell(ui::Window w, controls::Grid layout, Options preferences, fs::path initial, QuickTask *command = nullptr,
          CatalogRead *early = nullptr);
};
