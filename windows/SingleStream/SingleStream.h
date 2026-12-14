// Вход в однопроцессный обработчик одиночных потоков Windows. Для других
// команд загрузчик продолжает обычную диспетчеризацию в общем ядре.
#pragma once
#include <cstdint>
#include <filesystem>
#include <windows.h>
// Возвращает false, если аргументы должен разобрать переносимый CLI.
bool TrySingleStream(int argc, wchar_t **argv);

class SectorOutput;

// Обрабатывает только переданные дескрипторы. Владение ими остаётся у
// вызывающего.
void SevenZipStream(HMODULE library, unsigned char format, bool encode,
                    int level, HANDLE input, HANDLE output,
                    unsigned long long size, bool progress);

// Пишет кадр с известным размером и контрольной суммой.
void EncodeZstd(HANDLE input, HANDLE output, unsigned long long size, int level,
                bool progress);
// При декодировании читает все последовательные кадры до конца файла.
void Lz4Stream(HANDLE input, HANDLE output, unsigned long long size, int level,
               bool encode, SectorOutput *direct = nullptr);

// Использует заранее загруженную libdeflate, повторно применяя рабочие буферы.
void EncodeGzip(HMODULE library, HANDLE input, HANDLE output, int level);
// Возвращается только после проверки конца последнего кадра.
void DecodeZstd(HANDLE input, HANDLE output);

// Декодирует независимые блоки с ограниченным словарём. Возвращает false
// до записи данных, если потоку требуется универсальный обработчик.
bool DecodeIndexedXZ(HANDLE input, HANDLE output, unsigned long long size);

// При встрече другого типа кадра оставляет вход на его заголовке, а вывод
// сразу после ранее проверенных кадров.
bool DecodeIndependentLZ4(HANDLE input, HANDLE output,
                          SectorOutput *direct = nullptr);
// Возвращает false, если нужен потоковый декодер. Вызывающий сбрасывает оба
// файла.
bool DecodeMappedZstd(HANDLE input, HANDLE output);

// Ограничивает число кодировщиков маской CPU процесса, сохраняя параметры блоков.
DWORD AvailableThreads(DWORD requested);
// Ограничивает параллелизм по памяти, CPU и числу блоков входа.
DWORD FastThreads(unsigned long long size, DWORD chunk);

// Декодирует небольшие последовательности gzip. При false вызывающий должен
// сбросить оба файла и повторить извлечение потоковым декодером.
bool DecodeGzipMembers(HMODULE lib, HANDLE input, HANDLE output, uint64_t size);

// Для одиночного кадра с известной длиной использует одно окно вывода.
// При false требуется повторное чтение с начала входного файла.
bool DecodeSmallZstd(HANDLE input, HANDLE output, uint64_t size);
