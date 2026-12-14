// Сохраняет порядок декодирования в FDI и ограничивает количество файлов в
// полёте. Первая ошибка диска передаётся производителю до публикации каталога.
#include "Writers.h"

CabinetWriters::CabinetWriters(HANDLE root, unsigned count) {
  try {
    for (unsigned i = 0; i < count; ++i)
      threads.emplace_back([this, root] { work(root); });
  } catch (...) {
    finish();
    throw;
  }
}

CabinetWriters::~CabinetWriters() {
  {
    std::lock_guard lock(mutex);
    stopping = true;
  }
  changed.notify_all();
  for (auto &t : threads)
    if (t.joinable())
      t.join();
}

void CabinetWriters::finish() {
  {
    std::lock_guard lock(mutex);
    stopping = true;
  }
  changed.notify_all();
  for (auto &t : threads)
    if (t.joinable())
      t.join();
  if (error)
    std::rethrow_exception(error);
}

void CabinetWriters::push(CabJob job) {
  std::unique_lock lock(mutex);
  changed.wait(lock, [&] { return error || jobs.size() < 2; });
  if (error)
    std::rethrow_exception(error);
  jobs.push_back(std::move(job));
  changed.notify_all();
}

void CabinetWriters::work(HANDLE root) {
  try {
    CabinetDirectory dir(root);
    for (;;) {
      CabJob job;
      {
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return stopping || error || !jobs.empty(); });
        if (error || jobs.empty())
          return;
        job = std::move(jobs.front());
        jobs.pop_front();
        changed.notify_all();
      }
      auto file = dir.create(job.member.name);
      WriteCabBytes(file.value, job.bytes.data(), DWORD(job.bytes.size()));
      FinishCabFile(file.value, job.member);
      file = CabHandle{};
      for (const auto &name : job.aliases) {
        if (!dir.link(job.member.name, name)) {
          auto copy = dir.create(name);
          WriteCabBytes(copy.value, job.bytes.data(), DWORD(job.bytes.size()));
          FinishCabFile(copy.value, job.member);
        }
      }
    }
  } catch (...) {
    std::lock_guard lock(mutex);
    if (!error)
      error = std::current_exception();
    changed.notify_all();
  }
}
