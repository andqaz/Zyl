// Управляет временем жизни WinRT на рабочих потоках WinUI.
// Инициализация и освобождение всегда происходят на одном потоке,
// в том числе при отмене операции или исключении в кодеке.
#pragma once
#include <winrt/base.h>

/// Балансирует вызовы RoInitialize и RoUninitialize в пределах задачи.
class WorkerApartment final
{
  public:
    /// Создаёт контекст указанного типа. При ошибке WinRT бросает hresult_error.
    explicit WorkerApartment(winrt::apartment_type type = winrt::apartment_type::multi_threaded)
    {
        winrt::init_apartment(type);
    }
    ~WorkerApartment() noexcept
    {
        winrt::uninit_apartment();
    }
    WorkerApartment(const WorkerApartment &) = delete;
    WorkerApartment &operator=(const WorkerApartment &) = delete;
};
