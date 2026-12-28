//! Ускорение отдельных буферов ZIP через статически собранную libdeflate.
//! Контексты принадлежат потоку. Потоковые записи и отказ выделения
//! контекста обслуживает собственный кодек, ошибки формата не маскируются.
use anyhow::{Result, ensure};
use libdeflate_sys as ffi;
use std::{cell::RefCell, ptr::NonNull, sync::LazyLock};

// Выбор фиксируется при первом обращении, чтобы не обращаться к окружению
// под глобальной блокировкой для каждой записи архива.
static MODE: LazyLock<String> = LazyLock::new(|| std::env::var("ZYL_DEFLATE").unwrap_or_default());

struct Decoder(NonNull<ffi::libdeflate_decompressor>);
struct Encoder {
    level: i32,
    ptr: NonNull<ffi::libdeflate_compressor>,
}

impl Drop for Decoder {
    fn drop(&mut self) {
        // Контекст получен от libdeflate и не передаётся за пределы потока.
        unsafe { ffi::libdeflate_free_decompressor(self.0.as_ptr()) }
    }
}

impl Drop for Encoder {
    fn drop(&mut self) {
        // При смене уровня прежний контекст также освобождается.
        unsafe { ffi::libdeflate_free_compressor(self.ptr.as_ptr()) }
    }
}

thread_local! {
    static DECODER: RefCell<Option<Decoder>> = const { RefCell::new(None) };
    static ENCODER: RefCell<Option<Encoder>> = const { RefCell::new(None) };
}

/// Распаковывает ровно одну запись. Возвращает None только до начала
/// декодирования. Неверная длина или лишние байты приводят к ошибке.
pub(super) fn decode(input: &[u8], size: usize, out: &mut Vec<u8>) -> Option<Result<()>> {
    if MODE.as_str() == "rust" || size == 0 {
        return None;
    }
    DECODER.with_borrow_mut(|slot| {
        if slot.is_none() {
            // Выделение не требует входных указателей, null означает нехватку памяти.
            *slot = NonNull::new(unsafe { ffi::libdeflate_alloc_decompressor() }).map(Decoder);
        }
        let decoder = slot.as_mut()?;
        Some((|| {
            out.clear();
            out.try_reserve_exact(size)?;
            let mut consumed = 0;
            let mut written = 0;
            // Вход и выход не пересекаются. Ёмкость проверена выше, длина
            // остаётся нулевой, пока библиотека не подтвердила запись всех байтов.
            let status = unsafe {
                ffi::libdeflate_deflate_decompress_ex(
                    decoder.0.as_ptr(),
                    input.as_ptr().cast(),
                    input.len(),
                    out.as_mut_ptr().cast(),
                    size,
                    &mut consumed,
                    &mut written,
                )
            };
            ensure!(
                status == ffi::libdeflate_result_LIBDEFLATE_SUCCESS && written == size,
                "invalid DEFLATE data or size"
            );
            ensure!(consumed == input.len(), "trailing ZIP data");
            // Успешный вызов и проверка written гарантируют инициализацию.
            unsafe { out.set_len(written) };
            Ok(())
        })())
    })
}

/// Сжимает крупные буферы на плотных уровнях или по запросу. При недоступности ускорителя
/// возвращает None для продолжения штатным кодером.
pub(super) fn encode(data: &[u8], level: u32) -> Option<Vec<u8>> {
    // Средние EXE и DLL уже распределены по файлам. Большие оставляем
    // параллельному кодеру, который делит один файл между работниками.
    let executable =
        level == 5 && (32769..=1 << 20).contains(&data.len()) && data.starts_with(b"MZ");
    // Средние исходники с переносами строк хорошо обрабатываются целиком.
    // Три пробы исключают большинство двоичных файлов с текстовым заголовком.
    let source = cfg!(all(windows, target_arch = "x86_64"))
        && level == 5
        && !executable
        && (32769..=128 << 10).contains(&data.len())
        && [0, data.len() / 2, data.len() - 512]
            .into_iter()
            .all(|start| {
                let part = &data[start..start + 512];
                part.contains(&b'\n') && part.iter().all(|&c| c >= 32 || matches!(c, 9 | 10 | 13))
            });
    let enabled = match MODE.as_str() {
        "rust" => false,
        "native" => true,
        _ => {
            level >= 7 && data.len() >= 32 << 10
                || level == 5 && (512..=32768).contains(&data.len())
                || executable
                || source
        }
    };
    // Выше 8 МиБ малые пулы читают файл частями. Одинаковая граница
    // сохраняет выбор кодера независимо от числа доступных процессоров.
    if !enabled || !(64..=8 << 20).contains(&data.len()) {
        return None;
    }
    // На коротких документах более глубокий поиск окупается за счёт
    // переиспользования таблиц. Явный выбор native сохраняет исходный уровень.
    let level = if level == 5 && !source && MODE.as_str() != "native" {
        if !executable {
            7
        } else if data.len() <= 256 << 10 {
            // На коротких PE дополнительный поиск не задерживает
            // обработку крупнейших записей в параллельной очереди.
            2
        } else {
            1
        }
    } else {
        level as i32
    };
    ENCODER.with_borrow_mut(|slot| {
        if slot.as_ref().is_none_or(|e| e.level != level) {
            // Вызывающий код ограничивает уровень диапазоном 1..=9.
            let ptr = NonNull::new(unsafe { ffi::libdeflate_alloc_compressor(level) })?;
            *slot = Some(Encoder { level, ptr });
        }
        let context = slot.as_mut()?.ptr.as_ptr();
        // Оба вызова используют один и тот же контекст и размер входа.
        let bound = unsafe { ffi::libdeflate_deflate_compress_bound(context, data.len()) };
        let mut out = Vec::<u8>::new();
        out.try_reserve_exact(bound).ok()?;
        // В библиотеку передаётся не более выделенной ёмкости.
        let written = unsafe {
            ffi::libdeflate_deflate_compress(
                context,
                data.as_ptr().cast(),
                data.len(),
                out.as_mut_ptr().cast(),
                bound,
            )
        };
        if written == 0 || written > bound {
            return None;
        }
        // Успех гарантирует инициализацию первых written байтов.
        unsafe { out.set_len(written) };
        Some(out)
    })
}
