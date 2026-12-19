//! Выбор кодовой страницы для старых имён ZIP. Один набор правил используется
//! при показе каталога, обращении к отдельному файлу и извлечении.
use anyhow::{Context, Result, ensure};
use encoding_rs::*;
use std::{
    io::{Read, Seek},
    sync::OnceLock,
};
static EXPLICIT: OnceLock<u32> = OnceLock::new();
const DOS_850: &str = "ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜø£Ø×ƒáíóúñÑªº¿®¬½¼¡«»░▒▓│┤ÁÂÀ©╣║╗╝¢¥┐└┴┬├─┼ãÃ╚╔╩╦╠═╬¤ðÐÊËÈıÍÎÏ┘┌█▄¦Ì▀ÓßÔÒõÕµþÞÚÛÙýÝ¯´\u{AD}±‗¾¶§÷¸°¨·¹³²■ ";
const DOS_866: &str = "АБВГДЕЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯабвгдежзийклмноп░▒▓│┤╡╢╖╕╣║╗╝╜╛┐└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀рстуфхцчшщъыьэюяЁёЄєЇїЎў°∙·√№¤■ ";

fn charset(page: u32) -> Option<&'static Encoding> {
    Some(match page {
        65001 => UTF_8,
        20866 => KOI8_R,
        28592 => ISO_8859_2,
        28595 => ISO_8859_5,
        1250 => WINDOWS_1250,
        1251 => WINDOWS_1251,
        1252 => WINDOWS_1252,
        1253 => WINDOWS_1253,
        1254 => WINDOWS_1254,
        1255 => WINDOWS_1255,
        1256 => WINDOWS_1256,
        932 => SHIFT_JIS,
        936 => GBK,
        949 => EUC_KR,
        950 => BIG5,
        _ => return None,
    })
}
/// Задаёт явную кодовую страницу для однократного процесса CLI.
/// Возвращает ошибку при неизвестном значении или повторной установке.
pub fn set_codepage(page: u32) -> Result<()> {
    ensure!(
        matches!(page, 0 | 437 | 850 | 866) || charset(page).is_some(),
        "unknown ZIP code page"
    );
    ensure!(EXPLICIT.set(page).is_ok(), "duplicate code page");
    Ok(())
}
fn cp437(raw: &[u8]) -> String {
    const HIGH: [char; 128] = [
        'Ç', 'ü', 'é', 'â', 'ä', 'à', 'å', 'ç', 'ê', 'ë', 'è', 'ï', 'î', 'ì', 'Ä', 'Å', 'É', 'æ',
        'Æ', 'ô', 'ö', 'ò', 'û', 'ù', 'ÿ', 'Ö', 'Ü', '¢', '£', '¥', '₧', 'ƒ', 'á', 'í', 'ó', 'ú',
        'ñ', 'Ñ', 'ª', 'º', '¿', '⌐', '¬', '½', '¼', '¡', '«', '»', '░', '▒', '▓', '│', '┤', '╡',
        '╢', '╖', '╕', '╣', '║', '╗', '╝', '╜', '╛', '┐', '└', '┴', '┬', '├', '─', '┼', '╞', '╟',
        '╚', '╔', '╩', '╦', '╠', '═', '╬', '╧', '╨', '╤', '╥', '╙', '╘', '╒', '╓', '╫', '╪', '┘',
        '┌', '█', '▄', '▌', '▐', '▀', 'α', 'ß', 'Γ', 'π', 'Σ', 'σ', 'µ', 'τ', 'Φ', 'Θ', 'Ω', 'δ',
        '∞', 'φ', 'ε', '∩', '≡', '±', '≥', '≤', '⌠', '⌡', '÷', '≈', '°', '∙', '·', '√', 'ⁿ', '²',
        '■', ' ',
    ];
    raw.iter()
        .map(|&v| {
            if v < 128 {
                v as char
            } else {
                HIGH[(v - 128) as usize]
            }
        })
        .collect()
}

/// Декодирует старые RAR4 без флага Unicode с учётом выбора пользователя.
/// При неоднозначном имени не заменяет неизвестные байты символом U+FFFD.
pub(crate) fn classic_name(raw: &[u8]) -> Result<String> {
    if let Ok(name) = std::str::from_utf8(raw) {
        return Ok(name.to_owned());
    }
    if EXPLICIT.get().copied().unwrap_or_default() != 0 {
        return rar_name(raw, raw, false);
    }
    let mut detector = chardetng::EncodingDetector::new();
    detector.feed(raw, true);
    let encoding = detector.guess(None, false);
    let name = encoding
        .decode_without_bom_handling_and_without_replacement(raw)
        .context("invalid RAR filename encoding")?;
    Ok(name.into_owned())
}

/// Явная кодировка относится только к старым именам без Unicode.
pub(crate) fn rar_name(raw: &[u8], detected: &[u8], unicode: bool) -> Result<String> {
    let page = EXPLICIT.get().copied().unwrap_or_default();
    if unicode || page == 0 {
        return Ok(std::str::from_utf8(detected)?.to_owned());
    }
    if page == 437 {
        return Ok(cp437(raw));
    }
    Names {
        page,
        encoding: charset(page),
    }
    .name(raw, "")
}

#[derive(Clone, Copy)]
pub(crate) struct Names {
    page: u32,
    encoding: Option<&'static Encoding>,
}
impl Names {
    pub(crate) fn detect<R: Read + Seek>(a: &mut zip::ZipArchive<R>) -> Result<Self> {
        let page = EXPLICIT.get().copied().unwrap_or(0);
        if page != 0 {
            return Ok(Self {
                page,
                encoding: charset(page),
            });
        }
        let mut data = Vec::new();
        let mut utf = false;
        for i in 0..a.len() {
            let entry = a.by_index_raw(i)?;
            let raw = entry.name_raw();
            if raw.is_ascii() {
                continue;
            }
            if std::str::from_utf8(raw).is_ok() {
                utf = true;
                continue;
            }
            data.extend_from_slice(raw);
            data.push(b' ');
            if data.len() >= 32768 {
                break;
            }
        }
        if data.is_empty() {
            return Ok(Self {
                page: if utf { 65001 } else { 0 },
                encoding: Some(UTF_8),
            });
        }
        // В старых западноевропейских DOS-архивах ударные гласные
        // занимают диапазон управляющих байтов Windows-1252.
        let mut latin = 0;
        let mut extended = 0;
        let mut words = 0;
        for &b in &data {
            if b.is_ascii_alphabetic() {
                words += 1
            }
            if b >= 128 {
                extended += 1;
                if matches!(b,128..=154|160..=165) {
                    latin += 1
                }
            }
        }
        if extended > 0 && latin == extended && words >= extended * 2 {
            return Ok(Self {
                page: 850,
                encoding: None,
            });
        }
        let mut detector = chardetng::EncodingDetector::new();
        detector.feed(&data, true);
        let enc = detector.guess(None, false);
        Ok(Self {
            page: if enc == IBM866 { 866 } else { 0 },
            encoding: Some(enc),
        })
    }
    pub(crate) fn label(self) -> String {
        // GTK и AppKit выбирают строку списка по идентификатору CPnnnn.
        #[cfg(unix)]
        if self.page == 0
            && let Some(page) = self
                .encoding
                .and_then(|enc| enc.name().strip_prefix("windows-"))
            && page.bytes().all(|v| v.is_ascii_digit())
        {
            return format!("CP{page}");
        }
        match self.page {
            65001 => "UTF-8".into(),
            0 if self.encoding == Some(UTF_8) => "ASCII".into(),
            0 => self.encoding.map_or("CP437", Encoding::name).into(),
            n => format!("CP{n}"),
        }
    }
    pub(crate) fn name(self, raw: &[u8], default: &str) -> Result<String> {
        if let Ok(utf) = std::str::from_utf8(raw) {
            return Ok(utf.to_owned());
        }
        if self.page == 437 && default.contains(char::REPLACEMENT_CHARACTER) {
            return Ok(cp437(raw));
        }
        if self.page == 437 {
            return Ok(default.to_owned());
        }
        if matches!(self.page, 850 | 866) {
            let table = if self.page == 850 { DOS_850 } else { DOS_866 };
            let chars: Vec<_> = table.chars().collect();
            return Ok(raw
                .iter()
                .map(|&b| {
                    if b < 128 {
                        b as char
                    } else {
                        chars[(b - 128) as usize]
                    }
                })
                .collect());
        }
        if let Some(text) = self
            .encoding
            .context("missing decoder")?
            .decode_without_bom_handling_and_without_replacement(raw)
        {
            return Ok(text.into_owned());
        }
        ensure!(self.page == 0, "invalid ZIP name for selected encoding");
        Ok(default.to_owned())
    }
}
