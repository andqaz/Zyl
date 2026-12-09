// Копирует проверенный непрерывный диапазон образа в новый файл по явным
// смещениям. Один пакет ограничивает число одновременно выполняемых запросов.
#pragma once
#include "Output.h"
#include <array>
#include <cstdint>
#include <memory>

class ImageRange {
  HANDLE source;
  CabHandle reader;
  std::array<CabHandle, 4> events;
  std::unique_ptr<BYTE[]> buffer;
  bool initialized = false;
  bool useKernel = true;
  DWORD bufferedCopy(HANDLE output, std::uint64_t from, std::uint64_t to,
                     DWORD size);

public:
  explicit ImageRange(HANDLE file) : source(file) {}
  bool available();
  // Возвращает число завершённых байтов. Перед выходом дожидается всех
  // операций пакета, в том числе при ошибке одного из запросов.
  DWORD copy(HANDLE output, std::uint64_t from, std::uint64_t to,
             std::uint64_t left);
};
