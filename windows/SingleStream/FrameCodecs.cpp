// Однопоточные Zstandard и LZ4 Frame пишут прямо в конечный поток. Размер
// окна ограничен независимо от длины исходного файла. Декодер LZ4 проверяет
// каждый кадр до конца, включая контрольную сумму и склеенные кадры.
#include "../Cabinet/Output.h"
#include "SingleStream.h"
#include "SectorOutput.h"
#include "MappedOutput.h"
#include <lz4frame.h>
#include <memory>
#include <vector>
#include <zstd.h>

static DWORD ReadChunk(HANDLE f, std::vector<char> &buf) {
  DWORD n;
  if (!ReadFile(f, buf.data(), DWORD(buf.size()), &n, nullptr))
    CabinetError("Read stream");
  return n;
}
static void WriteChunk(HANDLE f, const void *p, size_t n) {
  DWORD wrote;
  if (!WriteFile(f, p, DWORD(n), &wrote, nullptr) || wrote != n)
    throw std::runtime_error("Cannot write stream");
}
static size_t CheckZstd(size_t n) {
  if (ZSTD_isError(n))
    throw std::runtime_error(ZSTD_getErrorName(n));
  return n;
}
static size_t CheckLz4(size_t n) {
  if (LZ4F_isError(n))
    throw std::runtime_error(LZ4F_getErrorName(n));
  return n;
}
void EncodeZstd(HANDLE input, HANDLE output, unsigned long long size,
                int level) {
  std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> ctx(ZSTD_createCCtx(),
                                                           ZSTD_freeCCtx);
  if (!ctx)
    throw std::bad_alloc();
  CheckZstd(ZSTD_CCtx_setParameter(ctx.get(), ZSTD_c_compressionLevel, level));
  // Большая хеш-таблица уменьшает коллизии на длинных потоках быстрого
  // профиля, сохраняя однопоточную обработку и ограниченное окно.
  if (level == 1 && size >= 1u << 20)
    CheckZstd(ZSTD_CCtx_setParameter(ctx.get(), ZSTD_c_hashLog, 17));
  CheckZstd(ZSTD_CCtx_setParameter(ctx.get(), ZSTD_c_checksumFlag, 1));
  CheckZstd(ZSTD_CCtx_setPledgedSrcSize(ctx.get(), size));
  std::vector<char> in(ZSTD_CStreamInSize()), out(ZSTD_CStreamOutSize());
  for (;;) {
    ZSTD_inBuffer src{in.data(), ReadChunk(input, in), 0};
    const auto mode = src.size ? ZSTD_e_continue : ZSTD_e_end;
    size_t pending;
    do {
      ZSTD_outBuffer dst{out.data(), out.size(), 0};
      pending = CheckZstd(ZSTD_compressStream2(ctx.get(), &dst, &src, mode));
      WriteChunk(output, out.data(), dst.pos);
    } while (src.pos < src.size || (mode == ZSTD_e_end && pending));
    if (mode == ZSTD_e_end)
      return;
  }
}
void Lz4Stream(HANDLE input, HANDLE output, unsigned long long size, int level,
               bool encode, SectorOutput *direct) {
  if (!encode && DecodeIndependentLZ4(input, output, direct))
    return;
  constexpr size_t block = 256 << 10;
  std::vector<char> in(block);
  if (encode) {
    LZ4F_cctx *raw = nullptr;
    CheckLz4(LZ4F_createCompressionContext(&raw, LZ4F_VERSION));
    std::unique_ptr<LZ4F_cctx, decltype(&LZ4F_freeCompressionContext)> ctx(
        raw, LZ4F_freeCompressionContext);
    LZ4F_preferences_t prefs{};
    prefs.frameInfo.blockSizeID = LZ4F_max256KB;
    prefs.frameInfo.contentSize = size;
    prefs.frameInfo.contentChecksumFlag = LZ4F_contentChecksumEnabled;
    prefs.compressionLevel = level == 1 ? 0 : level;
    std::vector<char> out(LZ4F_compressBound(block, &prefs));
    WriteChunk(
        output, out.data(),
        CheckLz4(LZ4F_compressBegin(raw, out.data(), out.size(), &prefs)));
    while (DWORD n = ReadChunk(input, in)) {
      auto bytes = CheckLz4(LZ4F_compressUpdate(raw, out.data(), out.size(),
                                                in.data(), n, nullptr));
      WriteChunk(output, out.data(), bytes);
    }
    WriteChunk(
        output, out.data(),
        CheckLz4(LZ4F_compressEnd(raw, out.data(), out.size(), nullptr)));
  } else {
    LZ4F_dctx *raw = nullptr;
    CheckLz4(LZ4F_createDecompressionContext(&raw, LZ4F_VERSION));
    std::unique_ptr<LZ4F_dctx, decltype(&LZ4F_freeDecompressionContext)> ctx(
        raw, LZ4F_freeDecompressionContext);
    std::vector<char> out(block);
    size_t remaining = 1;
    while (DWORD n = ReadChunk(input, in)) {
      size_t used = 0, produced;
      do {
        size_t consumed = n - used;
        produced = out.size();
        remaining = CheckLz4(LZ4F_decompress(
            raw, out.data(), &produced, in.data() + used, &consumed, nullptr));
        if (direct)
          direct->append(out.data(), produced);
        else
          WriteChunk(output, out.data(), produced);
        used += consumed;
      } while (used < n || (remaining && produced == out.size()));
    }
    if (remaining)
      throw std::runtime_error("Incomplete LZ4 frame");
  }
}

void DecodeZstd(HANDLE input, HANDLE output) {
  std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> ctx(ZSTD_createDCtx(),
                                                           ZSTD_freeDCtx);
  if (!ctx)
    throw std::bad_alloc();
  std::vector<char> in(64 << 10);
  MappedOutput dest(output);
  uint64_t pos = 0, mappedSize = 0;
  bool first = true;
  size_t pending = 1;
  std::vector<char> buffer;
  while (DWORD n = ReadChunk(input, in)) {
    if (first) {
      first = false;
      const auto expected = ZSTD_getFrameContentSize(in.data(), n);
      if (expected > 0 && expected <= (64u << 20)) {
        dest.reserve(expected);
        mappedSize = expected;
      }
    }
    ZSTD_inBuffer src{in.data(), n, 0};
    for (;;) {
      size_t space = ZSTD_DStreamOutSize();
      void *target;
      if (pos < mappedSize)
        target = dest.window(pos, space);
      else {
        if (mappedSize) {
          dest.finish(pos);
          LARGE_INTEGER end{};
          end.QuadPart = pos;
          if (!SetFilePointerEx(output, end, nullptr, FILE_BEGIN))
            CabinetError("Seek output");
          mappedSize = 0;
        }
        if (buffer.empty())
          buffer.resize(space);
        target = buffer.data();
      }
      ZSTD_outBuffer dst{target, space, 0};
      pending = CheckZstd(ZSTD_decompressStream(ctx.get(), &dst, &src));
      if (!mappedSize && dst.pos)
        WriteChunk(output, target, dst.pos);
      pos += dst.pos;
      if (src.pos == src.size && (!pending || dst.pos < space))
        break;
    }
  }
  if (pending)
    throw std::runtime_error("Incomplete Zstandard frame");
  if (mappedSize)
    dest.finish(pos);
}
