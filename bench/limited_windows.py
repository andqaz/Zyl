"""Запускает тест Windows с ограничениями для всего дерева дочерних процессов.
Проверяет фактическую маску CPU, не меняет конфигурацию Windows и профиль пользователя.
"""

import ctypes as c
import os
import runpy
import sys
from pathlib import Path

import psutil


class Limits(c.Structure):
    """JOBOBJECT_EXTENDED_LIMIT_INFORMATION для Windows x64 и ARM64."""

    _fields_ = [
        ("times", c.c_int64 * 2),
        ("flags", c.c_uint32),
        ("working_set", c.c_size_t * 2),
        ("process_limit", c.c_uint32),
        ("affinity", c.c_size_t),
        ("priority", c.c_uint32),
        ("scheduling", c.c_uint32),
        ("io_counters", c.c_uint64 * 6),
        ("process_memory", c.c_size_t),
        ("job_memory", c.c_size_t),
        ("peaks", c.c_size_t * 2),
    ]


def restrict():
    """Помещает только текущий тест и его потомков в задание с общим бюджетом памяти."""
    kernel = c.WinDLL("kernel32", use_last_error=True)
    kernel.CreateJobObjectW.restype = c.c_void_p
    job = c.c_void_p(kernel.CreateJobObjectW(None, None))
    if not job:
        raise c.WinError(c.get_last_error())
    cpus = psutil.Process().cpu_affinity()[-2:]
    limits = Limits()
    limits.flags = 0x10 | 0x200 | 0x2000  # affinity, job memory, kill on close
    limits.affinity = sum(1 << cpu for cpu in cpus)
    limits.job_memory = 1024**3
    if not kernel.SetInformationJobObject(job, 9, c.byref(limits), c.sizeof(limits)):
        raise c.WinError(c.get_last_error())
    if not kernel.AssignProcessToJobObject(job, c.c_void_p(-1)):
        raise c.WinError(c.get_last_error())
    psutil.Process().cpu_affinity(cpus)
    if len(cpus) != 2 or psutil.Process().cpu_affinity() != cpus:
        raise RuntimeError("Two CPUs required")
    os.environ["GOMAXPROCS"] = str(len(cpus))
    print(
        "CPU",
        psutil.Process().cpu_affinity(),
        "job bytes",
        limits.job_memory,
        flush=True,
    )


if __name__ == "__main__":
    restrict()
    sys.argv.pop(0)
    sys.path[0] = str(Path(sys.argv[0]).resolve().parent)
    runpy.run_path(sys.argv[0], run_name="__main__")
