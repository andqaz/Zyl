// Перекрывает чтение и запись больших UDF-файлов через Windows 11
// CopyFileChunk. Небольшой резервный буфер нужен лишь для файловой системы без
// такой операции.
#include "ImageRange.h"
#include <algorithm>
#include <winternl.h>

namespace {
using Copy = NTSTATUS(NTAPI *)(HANDLE, HANDLE, HANDLE, PIO_STATUS_BLOCK, ULONG,
                               PLARGE_INTEGER, PLARGE_INTEGER, PULONG, PULONG,
                               ULONG);
const auto kernelCopy = reinterpret_cast<Copy>(
    GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtCopyFileChunk"));
constexpr DWORD chunkSize = 4u << 20;
constexpr NTSTATUS pending = 0x103;
bool unsupported(DWORD error) {
  return error == ERROR_INVALID_FUNCTION || error == ERROR_NOT_SUPPORTED ||
         error == ERROR_CALL_NOT_IMPLEMENTED ||
         error == ERROR_INVALID_PARAMETER;
}
} // namespace

bool ImageRange::available() {
  if (!initialized) {
    initialized = true;
    if (kernelCopy)
      reader = CabHandle(
          ReOpenFile(source, GENERIC_READ, FILE_SHARE_READ,
                     FILE_FLAG_OVERLAPPED | FILE_FLAG_SEQUENTIAL_SCAN));
  }
  return reader.value != INVALID_HANDLE_VALUE;
}

DWORD ImageRange::bufferedCopy(HANDLE out, std::uint64_t from, std::uint64_t to,
                               DWORD size) {
  constexpr DWORD capacity = 128u << 10;
  if (!buffer)
    buffer = std::make_unique<BYTE[]>(capacity);
  LARGE_INTEGER pos{};
  pos.QuadPart = from;
  if (!SetFilePointerEx(source, pos, nullptr, FILE_BEGIN))
    CabinetError("Seek UDF input");
  for (DWORD done = 0; done < size;) {
    DWORD bytes = std::min(capacity, size - done), got = 0;
    if (!ReadFile(source, buffer.get(), bytes, &got, nullptr) || got != bytes)
      throw std::runtime_error("Incomplete UDF input");
    OVERLAPPED op{};
    op.Offset = DWORD(to + done);
    op.OffsetHigh = DWORD((to + done) >> 32);
    op.hEvent = events.front().value;
    DWORD wrote = 0;
    if (!WriteFile(out, buffer.get(), bytes, nullptr, &op) &&
        GetLastError() != ERROR_IO_PENDING)
      CabinetError("Write UDF range");
    if (!GetOverlappedResult(out, &op, &wrote, TRUE) || wrote != bytes)
      throw std::runtime_error("Incomplete UDF output");
    done += bytes;
  }
  return size;
}

DWORD ImageRange::copy(HANDLE out, std::uint64_t from, std::uint64_t to,
                       std::uint64_t left) {
  std::array<IO_STATUS_BLOCK, 4> status{};
  std::array<DWORD, 4> lengths{};
  std::array<bool, 4> waiting{};
  for (auto &event : events) {
    if (event.value == INVALID_HANDLE_VALUE) {
      HANDLE h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
      if (!h)
        CabinetError("Create UDF completion event");
      event = CabHandle(h);
    }
  }
  DWORD limit = DWORD(std::min<std::uint64_t>(left, chunkSize * events.size()));
  if (!useKernel)
    return bufferedCopy(out, from, to, limit);
  DWORD submitted = 0, error = ERROR_SUCCESS;
  size_t count = 0;
  for (; count < events.size() && submitted < limit; ++count) {
    DWORD length = std::min(chunkSize, limit - submitted);
    LARGE_INTEGER src{}, dst{};
    src.QuadPart = from + submitted;
    dst.QuadPart = to + submitted;
    if (!ResetEvent(events[count].value)) {
      error = GetLastError();
      break;
    }
    NTSTATUS result =
        kernelCopy(reader.value, out, events[count].value, &status[count],
                   length, &src, &dst, nullptr, nullptr, 0);
    if (result < 0) {
      error = RtlNtStatusToDosError(result);
      break;
    }
    waiting[count] = result == pending;
    lengths[count] = length;
    submitted += length;
  }
  for (size_t i = 0; i < count; ++i) {
    if (waiting[i] &&
        WaitForSingleObject(events[i].value, INFINITE) != WAIT_OBJECT_0)
      std::terminate(); // Утрата собственного события нарушила бы время жизни
                        // IO_STATUS_BLOCK.
    if (status[i].Status < 0)
      error = RtlNtStatusToDosError(status[i].Status);
    else if (status[i].Information != lengths[i])
      error = ERROR_HANDLE_EOF;
  }
  if (unsupported(error)) {
    useKernel = false;
    return bufferedCopy(out, from, to, limit);
  }
  if (error) {
    SetLastError(error);
    CabinetError("Copy UDF range");
  }
  return limit;
}
