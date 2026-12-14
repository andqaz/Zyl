// Создаёт ISO через штатный Windows IMAPI2. Используется исключительно как
// независимый ориентир в тесте создания образов из каталога.
#include <windows.h>
#include <imapi2fs.h>
#include <wrl/client.h>
#include <cstdio>
#include <vector>
using Microsoft::WRL::ComPtr;
static void require(HRESULT status) {
  if (FAILED(status))
    throw status;
}
static void createImage(const wchar_t *source, const wchar_t *output, bool udf) {
  ComPtr<IFileSystemImage> image;
  require(CoCreateInstance(__uuidof(MsftFileSystemImage), nullptr,
                           CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&image)));
  require(image->put_FreeMediaBlocks(-1));
  require(image->put_FileSystemsToCreate(
      udf ? FsiFileSystemUDF : static_cast<FsiFileSystems>(FsiFileSystemISO9660 | FsiFileSystemJoliet)));
  ComPtr<IFsiDirectoryItem> directory;
  require(image->get_Root(&directory));
  BSTR path = SysAllocString(source);
  if (!path)
    throw E_OUTOFMEMORY;
  HRESULT add = directory->AddTree(path, VARIANT_FALSE);
  SysFreeString(path);
  require(add);
  ComPtr<IFileSystemImageResult> result;
  require(image->CreateResultImage(&result));
  ComPtr<IStream> stream;
  require(result->get_ImageStream(&stream));
  HANDLE file = CreateFileW(output, GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    throw HRESULT_FROM_WIN32(GetLastError());
  try {
    std::vector<BYTE> block(256 * 1024);
    for (;;) {
      ULONG n = 0;
      require(stream->Read(block.data(), ULONG(block.size()), &n));
      if (!n)
        break;
      DWORD wrote;
      if (!WriteFile(file, block.data(), n, &wrote, nullptr) || wrote != n)
        throw E_FAIL;
    }
  } catch (...) {
    CloseHandle(file);
    throw;
  }
  if (!CloseHandle(file))
    throw HRESULT_FROM_WIN32(GetLastError());
}
int wmain(int argc, wchar_t **argv) {
  const bool udf = argc == 4 && wcscmp(argv[3], L"--udf") == 0;
  if ((argc != 3 && !udf) || FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
    return 1;
  int code = 0;
  try {
    createImage(argv[1], argv[2], udf);
  } catch (HRESULT err) {
    fprintf(stderr, "IMAPI2 0x%08lx\n", err);
    code = 1;
  }
  CoUninitialize();
  return code;
}
