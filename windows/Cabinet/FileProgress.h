// Передаёт имена из нативных кодеков в тот же канал, что и проценты.
// Отчёты запрашивает только просмотрщик. Частота общая для всех потоков CLI.
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <string_view>

namespace fileprogress {
inline bool enabled{};
inline std::atomic<ULONGLONG> next{};

/// Отправляет имя обрабатываемой записи в UTF-8, не меняя данные архива.
inline void Current(std::wstring_view name) {
  if (!enabled || name.empty()) return;
  auto deadline = next.load(std::memory_order_relaxed);
  auto now = GetTickCount64();
  if (now < deadline || !next.compare_exchange_strong(deadline, now + 100)) return;
  char bytes[4096];
  int n = WideCharToMultiByte(CP_UTF8, 0, name.data(), int(name.size()), bytes, sizeof(bytes), nullptr, nullptr);
  if (!n) return;
  for (int i=0; i<n; ++i)
    if (static_cast<unsigned char>(bytes[i]) < 32) bytes[i]=' ';
  std::printf("CURRENT %.*s\n", n, bytes);
  std::fflush(stdout);
}
} // namespace fileprogress
