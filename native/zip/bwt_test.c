// Сравнивает периодическую сортировку с исходным алгоритмом 7-Zip.
// Компилируется отдельно с C/Sort.c и каталогом C пропатченного SDK в include.
// Включение реализации даёт тесту доступ к статической функции BlockSortBase.
#include "BwtSort.c"
#include <stdio.h>

enum { MaxBytes = 20000 };
static Byte data[MaxBytes];
static UInt32 sorted[BLOCK_SORT_BUF_SIZE(MaxBytes)];
static UInt32 reference[BLOCK_SORT_BUF_SIZE(MaxBytes)];
static Byte seen[MaxBytes];

// Проверяет перестановку, позицию исходной строки и все байты преобразования.
// Порядок идентичных циклических сдвигов может отличаться.
static int verify(unsigned n) {
  const UInt32 primary = BlockSort(sorted, data, n);
  unsigned i;
  if (primary >= n || sorted[primary] != 0)
    return 0;
  BlockSortBase(reference, data, n);
  memset(seen, 0, n);
  for (i = 0; i < n; ++i) {
    const UInt32 pos = sorted[i];
    if (pos >= n || seen[pos] ||
        data[(pos + n - 1) % n] != data[(reference[i] + n - 1) % n])
      return 0;
    seen[pos] = 1;
  }
  return 1;
}

// Перебирает периоды вплоть до границы быстрого пути, включая нарушенный хвост.
int main(void) {
  UInt32 seed = 1871;
  unsigned period, variant, i;
  for (period = 1; period <= 513; ++period) {
    for (variant = 0; variant < 6; ++variant) {
      const unsigned n = (9000 / period) * period + (variant * 1999) % period;
      for (i = 0; i < period; ++i) {
        seed = seed * 1664525u + 1013904223u;
        data[i] = (Byte)(variant == 1 ? (i == 0) : seed >> (variant == 2 ? 31 : 24));
      }
      for (; i < n; ++i)
        data[i] = data[i - period];
      if (variant == 5)
        data[n - 1] ^= 1;
      if (!verify(n)) {
        fprintf(stderr, "BWT mismatch, period %u, variant %u\n", period, variant);
        return 1;
      }
    }
  }
  puts("3078 BWT comparisons OK");
  return 0;
}
