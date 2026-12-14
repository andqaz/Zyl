// Создаёт автономный 7z SFX с нативным распаковщиком SFXWin из исходников 7-Zip.
// Рабочие файлы живут только до проверки готового EXE. Пароль передаётся через stdin.
#include "SelfExtract.h"
#include "../Desktop/Process.h"
#include "Locale.h"
#include "Prompts.h"
#include "ProtectedOutput.h"
#include "Shell.h"
#include <fstream>
#include <shlwapi.h>

namespace
{
struct Stage
{
    bool fallback{};
    fs::path path;
    explicit Stage(const fs::path &parent) : path(protected_output::WorkspaceFor(parent, fallback))
    {
    }
    ~Stage()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
        if (ec)
            OutputDebugStringW(path.c_str());
    }
};
void PublishSfx(const Options &options, const Stage &stage, const fs::path &packed, const fs::path &destination,
                const std::wstring &secret, bool replace, Operation &job)
{
    auto log = stage.path / L"verify";
    const auto result = stage.path / L"archive.exe";
    {
        std::ofstream out(result, std::ios::binary);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        for (auto &file : {options.home / L"7z.sfx", packed})
        {
            std::ifstream input(file, std::ios::binary);
            if (!input)
                throw std::runtime_error(Utf8(file.wstring()));
            out << input.rdbuf();
        }
        out.close();
    }
    Command(options.home / L"7z.exe", {L"t", L"-t7z", L"--", result}, stage.path, secret, log, job.job.value);
    if (WaitForSingleObject(job.cancel.value, 0) == WAIT_OBJECT_0)
        return;
    protected_output::Move(job, result, destination, replace, stage.fallback);
}
} // namespace

void Shell::ConvertSfx(const fs::path &source, bool beside)
{
    auto suggested = source;
    suggested.replace_extension(L".exe");
    Operation job;
    job.options = options;
    job.create = true;
    job.source = source;
    job.output = beside ? suggested : PickArchiveDestination(hwnd, options, suggested, L"exe", {source.wstring()});
    if (job.output.empty())
        return;
    job.destinationMode = Operation::Destination::Exact;
    if (fs::exists(job.output))
    {
        if (fs::equivalent(job.output, source))
            throw std::runtime_error(Utf8(options.text(L"ArchiveDestinationConflict")));
        if (beside && !ConfirmAction(root, options.text(L"ConflictCaption"), job.output.wstring(),
                                     options.text(L"ConflictReplace")))
            return;
        job.destinationMode = Operation::Destination::Replace;
    }
    if (!beside)
    {
        job.password = session.password;
        job.codePage = session.codePage;
    }
    if (Progress(job, true))
        AskUser(root, L"Zyl SFX", PromptText(job.published.wstring()));
}

void ConvertArchive(HWND owner, Operation &op)
{
    Stage stage{op.output.parent_path()};
    if (!_wcsicmp(op.source.extension().c_str(), L".7z"))
    {
        PublishSfx(op.options, stage, op.source, op.output, op.password,
                   op.destinationMode == Operation::Destination::Replace, op);
        if (WaitForSingleObject(op.cancel.value, 0) == WAIT_TIMEOUT)
            op.published = op.output;
        return;
    }
    auto data = stage.path / L"data";
    std::vector<std::wstring> args = {L"extract", L"-cp", std::to_wstring(op.codePage)};
    if (!op.password.empty())
        args.push_back(L"-native");
    args.insert(args.end(), {L"--", op.source, data});
    try
    {
        Command(op.options.home / L"zyl.exe", args, stage.path, op.password, stage.path / L"log", op.job.value);
    }
    catch (const std::exception &e)
    {
        auto message = Wide(e.what());
        if (!op.password.empty() || (!StrStrIW(message.c_str(), L"password") && !StrStrIW(message.c_str(), L"парол") &&
                                     !StrStrIW(message.c_str(), L"encrypt")))
            throw;
        op.needsPassword = true;
        return;
    }
    if (WaitForSingleObject(op.cancel.value, 0) != WAIT_TIMEOUT)
        return;
    op.source = data;
    PackSelfExtracting(owner, op);
}
void PackSelfExtracting(HWND owner, Operation &op)
{
    auto dest = op.output;
    auto replace = op.destinationMode == Operation::Destination::Replace;
    Stage stage{dest.parent_path()};
    op.output = stage.path / L"payload.7z";
    op.destinationMode = Operation::Destination::Exact;
    Execute(owner, op);
    if (op.published.empty())
        return;
    auto payload = std::exchange(op.published, fs::path{});
    if (WaitForSingleObject(op.cancel.value, 0) == WAIT_OBJECT_0)
        return;
    PublishSfx(op.options, stage, payload, dest, op.password, replace, op);
    if (WaitForSingleObject(op.cancel.value, 0) != WAIT_OBJECT_0)
        op.published = dest;
}
