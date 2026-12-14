// Обрабатывает отдельные файлы в нативном CLI без запуска второго процесса.
// Временный файл создаётся эксклюзивно в каталоге результата, чтобы ошибка
// контрольной суммы или конфликт имён не повредили существующий файл.
#include "SingleStream.h"
#include "../ArchiveSignature.h"
#include "../Cabinet/Output.h"
#include "../Cabinet/PackOptions.h"
#include "SectorOutput.h"
#include "SevenPlan.h"
#include <atomic>
#include <cstdio>
#include <cwctype>
#include <memory>
#include <string_view>
#include <vector>
namespace fs = std::filesystem;

static __declspec(noinline) void DecodeSectorLZ4(HANDLE input, HANDLE output,
                                                 uint64_t size) {
  FILE_ALLOCATION_INFO reservation{};
  reservation.AllocationSize.QuadPart = std::min<uint64_t>(size, 64u << 20);
  // Резервирование уменьшает число расширений файла на NTFS. Другие тома
  // могут отказаться от подсказки, запись при этом продолжается как обычно.
  SetFileInformationByHandle(output, FileAllocationInfo, &reservation,
                             sizeof(reservation));
  SectorOutput writer(output);
  Lz4Stream(input, output, size, 1, false, &writer);
  writer.finish();
}
bool TrySingleStream(int argc, wchar_t **argv) {
  if (argc < 4)
    return false;
  std::wstring_view command = argv[1];
  bool encode = command == L"compress" || command == L"pack";
  if (!encode && command != L"decompress")
    return false;
  int level = 1;
  unsigned workers = 0;
  bool progress = false;
  if (command == L"pack") {
    if (!ParsePack(argc, argv, workers, progress, level) || workers)
      return false;
  } else if (argc == 6 && encode && std::wstring_view(argv[2]) == L"-level") {
    std::wstring_view value = argv[3];
    if (value != L"1" && value != L"5" && value != L"9")
      return false;
    level = value[0] - L'0';
  } else if (argc != 4)
    return false;
  if (command != L"pack" && argv[argc - 2][0] == L'-')
    return false;
  fs::path source = argv[argc - 2], target = argv[argc - 1],
           archive = encode ? target : source;
  auto ext = archive.extension().wstring(), stem = archive.stem().wstring();
  for (auto &c : ext)
    c = std::towlower(c);
  for (auto &c : stem)
    c = std::towlower(c);
  if (stem.size() >= 4 && stem.compare(stem.size() - 4, 4, L".tar") == 0)
    return false;
  if (ext == L".gzip") ext = L".gz";
  if (!encode && !zyl::MatchesHeader(source, ext.c_str())) return false;
  unsigned char id = 0;
  if (progress && (level != 1 || (ext != L".7z" && ext != L".xz" &&
                                  ext != L".bz2" && ext != L".zst")))
    return false;
  SevenPlan plan;
  if (ext == L".7z" && command == L"pack" && level == 1) {
    if (!plan.prepare(source, target))
      return false;
    id = 7;
  } else if (ext == L".gz")
    id = 0xef;
  else if (ext == L".xz")
    id = 0x0c;
  else if (ext == L".bz2")
    id = 2;
  else if (ext == L".zst")
    id = 0x0e;
  else if (ext != L".lz4")
    return false;
  std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)>
      library(nullptr, FreeLibrary);
  auto loadCodec = [&](bool deflate = false) {
    wchar_t exe[32768];
    auto n = GetModuleFileNameW(nullptr, exe, 32768);
    if (!n || n == 32768)
      return;

    const auto dll = fs::path(exe).parent_path() /
                     (deflate ? L"zyl-deflate.dll" : L"7z.dll");
    library.reset(LoadLibraryExW(dll.c_str(), nullptr,
                                 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                     LOAD_LIBRARY_SEARCH_SYSTEM32));
  };
  const bool indexedXZ = !encode && ext == L".xz";
  if (ext != L".zst" && ext != L".lz4" && !indexedXZ) {
    loadCodec(ext == L".gz");
    if (!library)
      return false;
  }
  if (command == L"pack")
    WaitForPackOwner();
  if (fs::exists(target))
    throw std::runtime_error("Output already exists");
  CabHandle input;
  LARGE_INTEGER size{};
  if (id != 7) {
    input = CabHandle(CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                  nullptr, OPEN_EXISTING,
                                  FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (input.value == INVALID_HANDLE_VALUE ||
        GetFileType(input.value) != FILE_TYPE_DISK ||
        !GetFileSizeEx(input.value, &size))
      throw std::runtime_error("Expected a regular input file");
  }
  // CREATE_NEW резервирует имя атомарно. Совпадение с оставшимся временным
  // файлом просто выбирает следующий номер, без загрузки криптопровайдера.
  static std::atomic<unsigned long long> sequence{0};
  LARGE_INTEGER tick;
  QueryPerformanceCounter(&tick);
  const auto prefix =
      L".zyl-stream-" + std::to_wstring(GetCurrentProcessId()) + L"-";
  bool direct = !encode && ext == L".lz4" && size.QuadPart >= (512 << 10);
  fs::path stage;
  {
    CabHandle output;
    for (unsigned retry = 0; retry < 64; ++retry) {
      stage = target.parent_path() /
              (prefix + std::to_wstring(tick.QuadPart + sequence.fetch_add(1)));
      output = CabHandle(CreateFileW(
          stage.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr,
          CREATE_NEW,
          FILE_ATTRIBUTE_NORMAL |
              (direct ? (FILE_FLAG_NO_BUFFERING | FILE_FLAG_OVERLAPPED) : 0),
          nullptr));
      if (output.value != INVALID_HANDLE_VALUE) {
        if (direct) {
          FILE_STORAGE_INFO storage{};
          if (!GetFileInformationByHandleEx(output.value, FileStorageInfo,
                                            &storage, sizeof(storage)) ||
              !storage.LogicalBytesPerSector ||
              SectorOutput::alignment % storage.LogicalBytesPerSector) {
            FILE_DISPOSITION_INFO discard{TRUE};
            if (!SetFileInformationByHandle(output.value, FileDispositionInfo,
                                            &discard, sizeof(discard)))
              CabinetError("Discard direct output");
            output = CabHandle();
            direct = false;
            continue;
          }
        }
        break;
      }
      auto error = GetLastError();
      if (error == ERROR_FILE_EXISTS)
        continue;
      if (direct &&
          (error == ERROR_INVALID_PARAMETER || error == ERROR_NOT_SUPPORTED)) {
        direct = false;
        continue;
      }
      break;
    }
    if (output.value == INVALID_HANDLE_VALUE)
      CabinetError("Create stream output");
    auto restart = [&]() {
      LARGE_INTEGER zero{};
      if (!SetFilePointerEx(input.value, zero, nullptr, FILE_BEGIN) ||
          !SetFilePointerEx(output.value, zero, nullptr, FILE_BEGIN) ||
          !SetEndOfFile(output.value))
        CabinetError("Restart stream");
    };
    try {
      if (id == 7) {
        plan.write(library.get(), output.value, progress);
      } else if (direct) {
        DecodeSectorLZ4(input.value, output.value, size.QuadPart);
      } else if (ext == L".lz4")
        Lz4Stream(input.value, output.value, size.QuadPart, level, encode);
      else if (ext == L".zst" && encode)
        EncodeZstd(input.value, output.value, size.QuadPart, level, progress);
      else if (ext == L".zst") {
        if (!DecodeSmallZstd(input.value, output.value, size.QuadPart)) {
          LARGE_INTEGER start{};
          if (!SetFilePointerEx(input.value, start, nullptr, FILE_BEGIN))
            CabinetError("Rewind Zstandard");
          if (!DecodeMappedZstd(input.value, output.value)) {
            restart();
            DecodeZstd(input.value, output.value);
          }
        }
      } else if (ext == L".gz" && !encode) {
        if (!DecodeGzipMembers(library.get(), input.value, output.value, size.QuadPart)) {
          restart();
          loadCodec();
          if (!library)
            throw std::runtime_error("Missing 7z.dll");
          SevenZipStream(library.get(), id, false, level, input.value,
                         output.value, size.QuadPart, progress);
        }
      } else if (ext == L".gz" && encode)
        EncodeGzip(library.get(), input.value, output.value, level);
      else if (!indexedXZ ||
               !DecodeIndexedXZ(input.value, output.value, size.QuadPart)) {
        if (indexedXZ) {
          loadCodec();
          if (!library)
            throw std::runtime_error("Missing 7z.dll");
          LARGE_INTEGER zero{};
          if (!SetFilePointerEx(input.value, zero, nullptr, FILE_BEGIN))
            CabinetError("Rewind XZ");
        }
        SevenZipStream(library.get(), id, encode, level, input.value,
                       output.value, size.QuadPart, progress);
      }
      PublishArchiveFile(output.value, fs::absolute(target).wstring());
    } catch (...) {
      FILE_DISPOSITION_INFO discard{TRUE};
      if (!SetFileInformationByHandle(output.value, FileDispositionInfo,
                                      &discard, sizeof(discard))) {
        output = CabHandle();
        DeleteFileW(stage.c_str());
      }
      throw;
    }
  }
  if (progress) {
    puts("PROGRESS 100");
    fflush(stdout);
  }
  return true;
}
