// Очередь ограниченного размера для независимой записи коротких членов CAB.
// Запись крупного файла остаётся потоковой и не увеличивает предел очереди.
#pragma once
#include "Output.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

struct CabJob {
  CabMember member;
  std::vector<unsigned char> bytes;
  std::vector<std::wstring> aliases;
};

class CabinetWriters {
  std::mutex mutex;
  std::condition_variable changed;
  std::deque<CabJob> jobs;
  std::vector<std::thread> threads;
  std::exception_ptr error;
  bool stopping = false;
  void work(HANDLE root);

public:
  CabinetWriters(HANDLE root, unsigned count);
  ~CabinetWriters();
  void push(CabJob job);
  void finish();
};
