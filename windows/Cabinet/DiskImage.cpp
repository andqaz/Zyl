// Читает ISO/Joliet и UDF через комплектный SDK непосредственно в рабочий
// каталог. Односекционный DMG передаёт внутренний поток без временного ISO.
#include "../Cabinet/FileProgress.h"
#include "../SingleStream/CodecStreams.h"
#include "Cabinet.h"
#include "ImageRange.h"
#include "Output.h"
#include "Writers.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <vector>

bool DecodeWim(IInArchive *, HANDLE, const CabinetOptions &);
bool InstallImageLink(const std::filesystem::path &, const std::wstring &,
                      const std::string &);

namespace {
using Factory = HRESULT(WINAPI *)(const GUID *, const GUID *, void **);
struct Property : PROPVARIANT {
  Property() : PROPVARIANT{} {}
  ~Property() {
    if (vt == VT_BSTR)
      SysFreeString(bstrVal);
  }
  Property(const Property &) = delete;
};
bool openFormat(Factory create, BYTE format, IInStream *input,
                CMyComPtr<IInArchive> &arc) {
  arc.Release();
  GUID id = {0x23170f69, 0x40c1, 0x278a, {0x10, 0, 0, 1, 0x10, format, 0, 0}};
  UInt64 offset = 0;
  return input->Seek(0, FILE_BEGIN, nullptr) == S_OK &&
         create(&id, &IID_IInArchive, reinterpret_cast<void **>(&arc)) ==
             S_OK &&
         arc->Open(input, &offset, nullptr) == S_OK;
}
bool property(IInArchive *arc, UInt32 index, PROPID id, Property &p) {
  return arc->GetProperty(index, id, &p) == S_OK;
}
using Module =
    std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)>;
Module loadEngine() {
  // Комплектный модуль лежит рядом с zyl.exe. Поиск от каталога приложения
  // исключает текущую папку и обходится без буфера максимального пути Win32.
  return Module(LoadLibraryExW(L"7z.dll", nullptr,
                               LOAD_LIBRARY_SEARCH_APPLICATION_DIR |
                                   LOAD_LIBRARY_SEARCH_SYSTEM32),
                FreeLibrary);
}
} // namespace

// Поиск и чтение одной записи используют один открытый каталог всех редакций.
// Если SDK недоступен, оставляем команде Go штатный запасной путь.
bool ReadWimMember(const std::filesystem::path &path, std::wstring member) {
  auto library = loadEngine();
  if (!library)
    return false;
  auto create =
      reinterpret_cast<Factory>(GetProcAddress(library.get(), "CreateObject"));
  CabHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                             nullptr));
  if (!create || file.value == INVALID_HANDLE_VALUE)
    return false;
  CMyComPtr<IInStream> input = new FileInput(file.value);
  CMyComPtr<IInArchive> arc;
  UInt32 count;
  if (!openFormat(create, 0xe6, input, arc) ||
      arc->GetNumberOfItems(&count) != S_OK)
    return false;
  std::replace(member.begin(), member.end(), L'/', L'\\');
  for (UInt32 i = 0; i < count; ++i) {
    Property name, folder;
    if (!property(arc, i, kpidPath, name) || name.vt != VT_BSTR ||
        member != std::wstring_view(name.bstrVal, SysStringLen(name.bstrVal)))
      continue;
    if (!property(arc, i, kpidIsDir, folder) ||
        (folder.vt == VT_BOOL && folder.boolVal))
      break;
    CMyComPtr<ISequentialOutStream> output =
        new FileOutput(GetStdHandle(STD_OUTPUT_HANDLE));
    auto *extract = new ExtractOne(output, i);
    CMyComPtr<IArchiveExtractCallback> owner = extract;
    if (arc->Extract(&i, 1, 0, owner) != S_OK || extract->result != 0)
      throw std::runtime_error("Cannot read WIM member");
    return true;
  }
  throw std::runtime_error("WIM member not found");
}

bool DecodeDiskImage(HANDLE file, HANDLE root, const CabinetOptions &options,
                     const std::filesystem::path &stage, bool &keepWrapper) {
  auto library = loadEngine();
  if (!library)
    return false;
  auto create =
      reinterpret_cast<Factory>(GetProcAddress(library.get(), "CreateObject"));
  if (!create)
    return false;
  CMyComPtr<IInStream> input = new FileInput(file);
  CMyComPtr<IInArchive> outer, arc;
  if (!_wcsicmp(options.source.extension().c_str(), L".wim"))
    return openFormat(create, 0xe6, input, arc) && DecodeWim(arc, root, options);
  bool hfs = false;
  if (!_wcsicmp(options.source.extension().c_str(), L".dmg")) {
    UInt32 count, index = 0;
    if (!openFormat(create, 0xe4, input, outer) ||
        outer->GetNumberOfItems(&count) != S_OK || !count)
      return false;
    if (count != 1) {
      Property main;
      if (outer->GetArchiveProperty(kpidMainSubfile, &main) != S_OK ||
          main.vt != VT_UI4 || main.ulVal >= count)
        return false;
      index = main.ulVal;
    }
    CMyComPtr<IInArchiveGetStream> streams;
    CMyComPtr<ISequentialInStream> part;
    if (outer.QueryInterface(IID_IInArchiveGetStream, &streams) != S_OK ||
        streams->GetStream(index, &part) != S_OK || !part)
      return false;
    input.Release();
    if (part.QueryInterface(IID_IInStream, &input) != S_OK)
      return false;
    Property name;
    if (property(outer, index, kpidPath, name) && name.vt == VT_BSTR &&
        name.bstrVal) {
      auto ext = std::filesystem::path(name.bstrVal).extension();
      hfs = (!_wcsicmp(ext.c_str(), L".hfs") ||
             !_wcsicmp(ext.c_str(), L".hfsx")) &&
            openFormat(create, 0xe3, input, arc);
    }
  }
  if (!hfs && !openFormat(create, 0xe0, input, arc) &&
      !openFormat(create, 0xe7, input, arc))
    return false;
  std::vector<std::pair<std::wstring, std::string>> links;
  CMyComPtr<IInArchiveGetStream> streams;
  UInt32 count;
  if (arc.QueryInterface(IID_IInArchiveGetStream, &streams) != S_OK ||
      arc->GetNumberOfItems(&count) != S_OK)
    return false;
  CabinetDirectory output(root);
  // Только декодер читает образ. Независимые записи перекрывают задержки
  // файловой системы, не нарушая позицию общего потока ISO или DMG.
  std::unique_ptr<CabinetWriters> writers;
  constexpr UInt64 queueLimit = 1u << 20;
  if (count >= 16 && options.workers != 1) {
    const unsigned parallel = options.workers ? options.workers - 1 : 4;
    writers = std::make_unique<CabinetWriters>(root, parallel);
  }
  // Одного буфера достаточно для всех экстентов, включая большие файлы UDF.
  std::array<BYTE, 16 * 1024> buffer;
  constexpr DWORD largeBlock = 96 * 1024;
  std::unique_ptr<BYTE[]> large;
  LARGE_INTEGER imageSize{};
  if (!GetFileSizeEx(file, &imageSize))
    CabinetError("Read image size");
  ImageRange ranges(file);
  UInt64 total = 0, done = 0;
  unsigned previous = 100;
  if (options.progress) {
    // Записи UDF могут различаться на гигабайты. Размер полезных данных
    // нужен только окну с прогрессом, обычный CLI избегает второго обхода.
    for (UInt32 i = 0; i < count; ++i) {
      Property size;
      if (!property(arc, i, kpidSize, size))
        return false;
      if (size.vt == VT_UI8) {
        if (size.uhVal.QuadPart > ~UInt64(0) - total)
          return false;
        total += size.uhVal.QuadPart;
      }
    }
  }
  for (UInt32 i = 0; i < count; i++) {
    Property path, dir, size, link, mtime, mode;
    if (!property(arc, i, kpidPath, path) || path.vt != VT_BSTR ||
        !path.bstrVal || !property(arc, i, kpidIsDir, dir) ||
        !property(arc, i, kpidSymLink, link) || link.vt != VT_EMPTY ||
        !property(arc, i, kpidPosixAttrib, mode))
      return false;
    const bool symbolic =
        mode.vt == VT_UI4 && (mode.ulVal & 0170000) == 0120000;
    if (symbolic && !hfs)
      return false;
    if (hfs) {
      Property alternate;
      if (!property(arc, i, kpidIsAltStream, alternate) ||
          (alternate.vt == VT_BOOL && alternate.boolVal))
        return false;
    }
    std::wstring name(path.bstrVal, SysStringLen(path.bstrVal));
    if (name.empty())
      return false;
    std::replace(name.begin(), name.end(), L'/', L'\\');
    if (hfs) {
      // HFS использует управляющий символ в имени служебного каталога.
      // Полный Windows-декодер отображает такие символы подчёркиванием.
      for (auto &c : name)
        if (c < 32 || c == 34 || wcschr(L":*<>?|", c))
          c = L'_';
    }
    if (dir.vt == VT_BOOL && dir.boolVal)
      output.ensureDirectory(name);
    else {
      if (!property(arc, i, kpidSize, size) || size.vt != VT_UI8)
        return false;
      if (!property(arc, i, kpidMTime, mtime))
        return false;
      if (symbolic) {
        if (!size.uhVal.QuadPart || size.uhVal.QuadPart > 32767)
          return false;
        CMyComPtr<ISequentialInStream> linkData;
        if (streams->GetStream(i, &linkData) != S_OK || !linkData)
          return false;
        std::string text(size_t(size.uhVal.QuadPart), '\0');
        size_t offset = 0;
        while (offset < text.size()) {
          UInt32 n = 0;
          if (linkData->Read(text.data() + offset, UInt32(text.size() - offset),
                             &n) != S_OK ||
              !n)
            return false;
          offset += n;
        }
        // Обычный пустой файл резервирует имя через проверенные дескрипторы.
        // Ссылка появится только после завершения всех записей.
        output.create(name);
        links.emplace_back(std::move(name), std::move(text));
        continue;
      }

      // Для непрерывных диапазонов UDF один запрос заменяет серию мелких
      // чтений через SDK. Составные экстенты остаются за декодером.
      fileprogress::Current(name);
      const bool largeFile = size.uhVal.QuadPart >= (8u << 20);
      constexpr UInt64 rangeMinimum = 128u << 10;
      Property offset;
      const bool direct = size.uhVal.QuadPart >= rangeMinimum && !outer && ranges.available() &&
                          property(arc, i, kpidOffset, offset) &&
                          offset.vt == VT_UI8 &&
                          offset.uhVal.QuadPart <= UInt64(imageSize.QuadPart) &&
                          size.uhVal.QuadPart <= UInt64(imageSize.QuadPart) -
                                                     offset.uhVal.QuadPart;
      const bool queue = writers && !direct && size.uhVal.QuadPart <= queueLimit;
      CabHandle dest;
      CabJob job{};
      if (queue) {
        job.member.name = name;
        if (mtime.vt == VT_FILETIME)
          job.member.modified = mtime.filetime;
        job.bytes.resize(size_t(size.uhVal.QuadPart));
      } else
        dest = output.create(name, direct);
      CMyComPtr<ISequentialInStream> src;
      if (size.uhVal.QuadPart && (streams->GetStream(i, &src) != S_OK || !src))
        return false;
      if ((largeFile || direct) && size.uhVal.QuadPart <= UInt64(imageSize.QuadPart)) {
        FILE_ALLOCATION_INFO allocation{};
        allocation.AllocationSize.QuadPart = size.uhVal.QuadPart;
        SetFileInformationByHandle(dest.value, FileAllocationInfo, &allocation,
                                   sizeof(allocation));
        if (direct) {
          FILE_END_OF_FILE_INFO end{};
          end.EndOfFile.QuadPart = size.uhVal.QuadPart;
          if (!SetFileInformationByHandle(dest.value, FileEndOfFileInfo, &end,
                                          sizeof(end)))
            CabinetError("Extend UDF output");
        }
      }
      for (UInt64 left = size.uhVal.QuadPart; left;) {
        UInt32 n = 0;
        if (direct) {
          const auto written = size.uhVal.QuadPart - left;
          n = ranges.copy(dest.value, offset.uhVal.QuadPart + written, written,
                          left);
        } else {
          if (largeFile && !large)
            large = std::make_unique<BYTE[]>(largeBlock);
          const auto capacity = queue ? queueLimit : (largeFile ? largeBlock : buffer.size());
          auto data =
              queue ? job.bytes.data() + size_t(size.uhVal.QuadPart - left)
                    : (largeFile ? large.get() : buffer.data());
          const auto requested = UInt32(std::min<UInt64>(left, capacity));
          if (src->Read(data, requested, &n) != S_OK || !n || n > requested)
            throw std::runtime_error("Incomplete disk image");
          if (!queue)
            WriteCabBytes(dest.value, data, n);
        }
        left -= n;
        if (options.progress && total) {
          done += n;
          unsigned percent =
              unsigned(std::min(99.0, 99.0 * double(done) / double(total)));
          if (percent != previous) {
            printf("PROGRESS %u\n", percent);
            fflush(stdout);
            previous = percent;
          }
        }
      }
      if (queue)
        writers->push(std::move(job));
      else if (mtime.vt == VT_FILETIME &&
               !SetFileTime(dest.value, nullptr, nullptr, &mtime.filetime))
        CabinetError("Set image file timestamp");
    }
  }
  if (writers)
    writers->finish();
  for (auto &link : links)
    if (InstallImageLink(stage, link.first, link.second))
      keepWrapper = true;
  return true;
}
