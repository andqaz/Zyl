// Выбирает индексированный путь только для одного потока XZ с обычными
// LZMA2-блоками. Каждый декодер проверяет заголовок, конец блока, CRC и размеры
// независимо, записывая в свой диапазон временного файла.
#include "../Cabinet/Output.h"
#include "SingleStream.h"
#include "MappedOutput.h"
#include "7zCrc.h"
#include "Alloc.h"
#include "Xz.h"
#include "XzCrc64.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <future>
#include <vector>

namespace {
struct Block {
  UInt64 src, dst, packed, unpacked;
};
constexpr size_t chunk = 256 << 10;
constexpr UInt64 aligned(UInt64 n) { return (n + 3) & ~UInt64(3); }
OVERLAPPED offsetAt(UInt64 pos) {
  OVERLAPPED ov{};
  ov.Offset = DWORD(pos);
  ov.OffsetHigh = DWORD(pos >> 32);
  return ov;
}
void readAt(HANDLE f, UInt64 pos, void *data, DWORD size) {
  auto ov = offsetAt(pos);
  DWORD n;
  if (!ReadFile(f, data, size, &n, &ov) || n != size)
    throw std::runtime_error("Incomplete XZ input");
}
UInt32 le32(const Byte *bytes) {
  UInt32 n;
  memcpy(&n, bytes, sizeof(n));
  return n;
}
bool loadIndex(HANDLE f, UInt64 size, std::vector<Block> &blocks,
               CXzStreamFlags &flags) {
  if (size < 32)
    return false;
  std::array<Byte, 12> hdr, foot;
  readAt(f, 0, hdr.data(), 12);
  readAt(f, size - 12, foot.data(), 12);
  if (memcmp(hdr.data(), XZ_SIG, 6) ||
      Xz_ParseHeader(&flags, hdr.data()) != SZ_OK ||
      (flags != XZ_CHECK_CRC64 && flags != XZ_CHECK_CRC32) ||
      memcmp(foot.data() + 10, "YZ", 2) ||
      memcmp(hdr.data() + 6, foot.data() + 8, 2) ||
      CrcCalc(foot.data() + 4, 6) != le32(foot.data()))
    return false;
  UInt64 bytes = (UInt64(le32(foot.data() + 4)) + 1) * 4;
  if (bytes < 8 || bytes > 65536 || bytes > size - 24)
    return false;
  const UInt64 indexPos = size - 12 - bytes;
  std::vector<Byte> index((size_t(bytes)));
  readAt(f, indexPos, index.data(), DWORD(bytes));
  const size_t end = index.size() - 4;
  if (index[0] || le32(index.data() + end) != CrcCalc(index.data(), end))
    return false;
  size_t pos = 1;
  auto number = [&](UInt64 &value) {
    unsigned used = Xz_ReadVarInt(index.data() + pos, end - pos, &value);
    pos += used;
    return used != 0;
  };
  UInt64 count, src = 12, dst = 0;
  if (!number(count) || count < 2 || count > 1024)
    return false;
  for (UInt64 i = 0; i < count; ++i) {
    UInt64 packed, unpacked;
    if (!number(packed) || !number(unpacked) || packed < 12 ||
        aligned(packed) > indexPos - src || !unpacked ||
        unpacked > (64u << 20) || dst + unpacked > (1ull << 32))
      return false;
    blocks.push_back({src, dst, packed, unpacked});
    src += aligned(packed);
    dst += unpacked;
  }
  if (src != indexPos || end - pos > 3 ||
      !std::all_of(index.begin() + pos, index.begin() + end,
                   [](Byte b) { return b == 0; }))
    return false;
  // Проверяем бюджет словаря до запуска потоков. Другие фильтры и размеры
  // остаются за полным декодером, который принимает и составные потоки.
  for (const auto &b : blocks) {
    std::array<Byte, XZ_BLOCK_HEADER_SIZE_MAX> header;
    // Первые байты блока содержат длину заголовка. Читаем весь возможный
    // заголовок одним запросом, строго в пределах текущего блока.
    readAt(f, b.src, header.data(),
           DWORD(std::min<UInt64>(header.size(), b.packed)));
    const DWORD n = (unsigned(header[0]) + 1) * 4;
    if (!header[0] || n > b.packed)
      return false;
    CXzBlock meta{};
    if (XzBlock_Parse(&meta, header.data()) != SZ_OK ||
        XzBlock_GetNumFilters(&meta) != 1 ||
        meta.filters[0].id != XZ_ID_LZMA2 || meta.filters[0].propsSize != 1 ||
        meta.filters[0].props[0] > 16)
      return false; // не более 1 МиБ на словарь
  }
  return true;
}
struct Decoder {
  CXzUnpacker state;
  Decoder() { XzUnpacker_Construct(&state, &g_Alloc); }
  ~Decoder() { XzUnpacker_Free(&state); }
};
void decodeBlock(HANDLE input, MappedOutput &dest, const Block &b,
                 CXzStreamFlags flags) {
  Decoder decoder;
  auto &state = decoder.state;
  state.streamFlags = flags;
  XzUnpacker_PrepareToRandomBlockDecoding(&state);
  std::array<Byte, chunk> in;
  UInt64 read = 0, written = 0;
  size_t begin = 0, end = 0;
  const UInt64 length = aligned(b.packed);
  do {
    if (begin == end && read < length) {
      end = size_t(std::min<UInt64>(chunk, length - read));
      begin = 0;
      readAt(input, b.src + read, in.data(), DWORD(end));
      read += end;
    }
    size_t used = end - begin,
           produced = size_t(std::min<UInt64>(chunk, b.unpacked - written));
    Byte dummy;
    auto target = produced ? dest.window(b.dst + written, produced) : &dummy;
    ECoderStatus status;
    const auto finish = (written + produced == b.unpacked) ? CODER_FINISH_END
                                                           : CODER_FINISH_ANY;
    if (XzUnpacker_Code(&state, target, &produced, in.data() + begin, &used,
                        read == length, finish, &status) != SZ_OK ||
        (!used && !produced && !XzUnpacker_IsBlockFinished(&state)))
      throw std::runtime_error("Invalid XZ block");
    begin += used;
    written += produced;
  } while (!XzUnpacker_IsBlockFinished(&state));
  if (written != b.unpacked || read != length || begin != end ||
      XzUnpacker_GetPackSizeForIndex(&state) != b.packed)
    throw std::runtime_error("XZ index does not match decoded block");
}
} // namespace
bool DecodeIndexedXZ(HANDLE input, HANDLE output, unsigned long long size) {
  static const bool ready = []() {
    CrcGenerateTable();
    Crc64GenerateTable();
    Sha256Prepare();
    return true;
  }();
  (void)ready;
  std::vector<Block> blocks;
  CXzStreamFlags flags;
  if (!loadIndex(input, size, blocks, flags))
    return false;
  FILE_END_OF_FILE_INFO eof{};
  eof.EndOfFile.QuadPart = blocks.back().dst + blocks.back().unpacked;
  if (!SetFileInformationByHandle(output, FileEndOfFileInfo, &eof, sizeof(eof)))
    CabinetError("Size XZ output");
  std::atomic<size_t> next{0};
  auto work = [&]() {
    try {
      // Размер назначения уже проверен. Один объект отображения на работника
      // сохраняет независимые окна, не создавая новую секцию для каждого блока.
      MappedOutput dest(output, 512 << 10);
      dest.reserve(eof.EndOfFile.QuadPart);
      for (;;) {
        auto i = next.fetch_add(1);
        if (i >= blocks.size())
          return;
        decodeBlock(input, dest, blocks[i], flags);
      }
    } catch (...) {
      next.store(blocks.size());
      throw;
    }
  };
  std::vector<std::future<void>> workers;
  const auto parallel = std::min<size_t>(AvailableThreads(3), blocks.size());
  for (size_t i = 1; i < parallel; ++i)
    workers.push_back(std::async(std::launch::async, work));
  work();
  for (auto &worker : workers)
    worker.get();
  return true;
}
