// Общий контракт консольного загрузчика и однопроцессного декодера CAB.
// Неизвестные ключи и многотомные архивы остаются за полным ядром Zyl.
#pragma once
#include <filesystem>

struct CabinetOptions {
  std::filesystem::path source, target;
  unsigned workers = 0;
  bool progress = false, smart = false, wrap = false;
};

bool ExtractCabinet(const CabinetOptions &options);
