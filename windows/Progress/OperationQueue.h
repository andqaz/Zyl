// Распределяет разрешения на работу между окнами Desktop и Progress одной
// сессии Windows. Все операции с мьютексами выполняет поток диалога.
#pragma once
#include "Worker.h"

class OperationQueue
{
    Handle first, second, turn;
    bool waiting = false;
    unsigned held = 0;

public:
    /// Создаёт общие для процессов разрешения. При ошибке сообщает код Windows.
    OperationQueue();
    ~OperationQueue();

    /// Неблокирующая попытка запуска. При занятости повторяется таймером окна.
    bool acquire();
    /// Возвращает разрешения при паузе, завершении или отмене ожидания.
    void release();

    /// Проверяет наличие активного декодера или упаковщика внутри задания.
    static bool active(HANDLE job);
    /// Переключает состояние только дочернего дерева текущей операции.
    static bool freeze(HANDLE job, bool paused);
};
