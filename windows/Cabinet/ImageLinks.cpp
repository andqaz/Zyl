// Приводит ссылки, созданные Windows-декодером внутри временного дерева,
// к относительным путям перед публикацией. Обход не следует по reparse points.
#include "Output.h"
#include <filesystem>
namespace fs = std::filesystem;

static fs::path ordinaryPath(const fs::path &path) {
  auto text = path.native();
  if (text.compare(0, 8, L"\\\\?\\UNC\\") == 0)
    return L"\\\\" + text.substr(8);
  if (text.compare(0, 4, L"\\\\?\\") == 0)
    return text.substr(4);
  return path;
}

// Возвращает true, если сворачивание единственной корневой папки вынесло бы
// цель ссылки за пределы опубликованного дерева.
bool PrepareImageLinks(const fs::path &stage) {
  bool wrap = false;
  for (fs::recursive_directory_iterator it(stage), end; it != end; ++it) {
    auto path = it->path();
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
      CabinetError("Read image entry attributes");
    if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
      continue;
    it.disable_recursion_pending();
    if (!fs::is_symlink(it->symlink_status()))
      throw std::runtime_error("Unsupported image reparse point");
    auto link = ordinaryPath(fs::read_symlink(path));
    auto parent = ordinaryPath(path.parent_path());
    auto resolved = (parent / link).lexically_normal();
    auto relative = resolved.lexically_relative(ordinaryPath(stage));
    if (relative.empty() || relative.begin()->native() == L"..")
      throw std::runtime_error(
          "Image link points outside the output directory");
    auto entryRelative = path.lexically_relative(stage);
    if (relative.begin()->native() != entryRelative.begin()->native())
      wrap = true;
    if (!link.is_absolute())
      continue;
    auto replacement = resolved.lexically_relative(parent);
    if (replacement.empty())
      throw std::runtime_error("Invalid image link target");
    fs::remove(path);
    if (attributes & FILE_ATTRIBUTE_DIRECTORY)
      fs::create_directory_symlink(replacement, path);
    else
      fs::create_symlink(replacement, path);
  }
  return wrap;
}

// Материализует POSIX-ссылку из HFS относительно рабочего каталога. Абсолютный
// путь в образе отсчитывается от корня извлечения по правилам Windows-декодера.
bool InstallImageLink(const fs::path &stage, const std::wstring &name,
                      const std::string &raw) {
  if (raw.find('\0') != raw.npos || raw.find_first_of("\\:") != raw.npos)
    throw std::runtime_error("Unsupported HFS link target");
  int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data(),
                                   int(raw.size()), nullptr, 0);
  if (!length)
    CabinetError("Decode HFS link");
  std::wstring value(length, 0);
  if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data(),
                           int(raw.size()), value.data(), length))
    CabinetError("Decode HFS link");
  fs::path link = stage / name;
  fs::path target = value;
  if (target.has_root_name())
    throw std::runtime_error("External HFS link");
  auto resolved = (target.has_root_directory() ? stage / target.relative_path()
                                               : link.parent_path() / target)
                      .lexically_normal();
  auto inside = resolved.lexically_relative(stage);
  if (inside.empty() || inside.begin()->native() == L"..")
    throw std::runtime_error("HFS link points outside the output directory");
  auto relative = resolved.lexically_relative(link.parent_path());
  fs::remove(link);
  if (fs::is_directory(resolved))
    fs::create_directory_symlink(relative, link);
  else
    fs::create_symlink(relative, link);
  return inside.begin()->native() != fs::path(name).begin()->native();
}
