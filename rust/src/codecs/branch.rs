//! Преобразования адресов переходов BCJ для 7z и XZ. Индекс команды
//! отсчитывается от начала блока и циклически переполняется на 4 ГиБ.
//! Незавершённый хвост передаётся повторно вместе со следующей порцией.

/// Номера простых фильтров совпадают с идентификаторами XZ.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Arch {
    X86 = 4,
    Ppc = 5,
    Ia64 = 6,
    Arm = 7,
    Thumb = 8,
    Sparc = 9,
    Arm64 = 10,
    RiscV = 11,
}

impl Arch {
    /// Определяет набор инструкций по ограниченному префиксу PE, ELF или Mach-O.
    /// Неизвестные, универсальные и усечённые заголовки остаются без фильтра.
    pub fn detect(b: &[u8]) -> Option<Self> {
        if b.len() < 64 {
            return None;
        }
        if b.starts_with(b"MZ") {
            let offset = u32::from_le_bytes(b[60..64].try_into().ok()?) as usize;
            let pe = b.get(offset..)?;
            if !pe.starts_with(b"PE\0\0") {
                return None;
            }
            return match u16::from_le_bytes(pe.get(4..6)?.try_into().ok()?) {
                0x14c | 0x8664 => Some(Self::X86),
                0xaa64 => Some(Self::Arm64),
                0x1c4 => Some(Self::Thumb),
                _ => None,
            };
        }
        if b.starts_with(b"\x7fELF") && b[5] == 1 {
            return match u16::from_le_bytes([b[18], b[19]]) {
                3 | 62 => Some(Self::X86),
                183 => Some(Self::Arm64),
                40 => Some(Self::Arm),
                _ => None,
            };
        }
        if matches!(b[..4], [0xcf | 0xce, 0xfa, 0xed, 0xfe]) {
            return match u32::from_le_bytes(b[4..8].try_into().ok()?) {
                7 | 0x01000007 => Some(Self::X86),
                0x0100000c => Some(Self::Arm64),
                _ => None,
            };
        }
        None
    }

    /// Меняет только полные команды и возвращает длину обработанного префикса.
    /// Для x86 mask хранит след перекрывающихся E8/E9 между вызовами.
    pub fn convert(self, b: &mut [u8], base: u32, encode: bool, mask: &mut u32) -> usize {
        let adjust = |v: u32, pc: u32| {
            if encode {
                v.wrapping_add(pc)
            } else {
                v.wrapping_sub(pc)
            }
        };
        if self == Self::RiscV {
            return super::riscv::convert(b, base, encode);
        }
        if self == Self::X86 {
            return x86(b, base, mask, adjust);
        }
        if self == Self::Ia64 {
            return ia64(b, base, adjust);
        }
        let mut i = 0;
        while i + 4 <= b.len() {
            let pc = base.wrapping_add(i as u32);
            let bytes: &mut [u8; 4] = (&mut b[i..i + 4]).try_into().unwrap();
            let op = u32::from_le_bytes(*bytes);
            let be = u32::from_be_bytes(*bytes);
            match self {
                Self::Arm if bytes[3] == 0xeb => {
                    *bytes = (0xeb000000 | (adjust(op, pc.wrapping_add(8) >> 2) & 0xffffff))
                        .to_le_bytes()
                }
                Self::Arm64 if op >> 26 == 0x25 => {
                    *bytes = (0x94000000 | (adjust(op, pc >> 2) & 0x03ffffff)).to_le_bytes()
                }
                Self::Arm64 if op & 0x9f000000 == 0x90000000 => {
                    let pages = ((op >> 3) & 0x1ffffc) | ((op >> 29) & 3);
                    if pages.wrapping_add(0x20000) & 0x1c0000 == 0 {
                        let v = adjust(pages, pc >> 12);
                        let signed = ((v << 14) as i32 >> 14) as u32;
                        *bytes = ((op & 0x9f00001f) | ((v & 3) << 29) | ((signed & 0x1ffffc) << 3))
                            .to_le_bytes();
                    }
                }
                Self::Thumb => {
                    if op & 0xf800f800 != 0xf800f000 {
                        i += 2;
                        continue;
                    }
                    let rel = ((op & 0x7ff) << 11) | ((op >> 16) & 0x7ff);
                    let v = adjust(rel, pc.wrapping_add(4) >> 1);
                    *bytes = (0xf800f000 | ((v >> 11) & 0x7ff) | ((v & 0x7ff) << 16)).to_le_bytes();
                }
                Self::Ppc if be & 0xfc000003 == 0x48000001 => {
                    *bytes = (0x48000001 | (adjust(be, pc) & 0x03fffffc)).to_be_bytes()
                }
                Self::Sparc if matches!(be >> 22, 0x100 | 0x1ff) => {
                    let v = adjust(be, pc >> 2);
                    *bytes =
                        (0x40000000 | ((((v << 9) as i32 >> 9) as u32) & 0x3fffffff)).to_be_bytes()
                }
                _ => {}
            }
            i += 4;
        }
        i
    }
}

// В каждом пакете IA-64 три 41-битных слота. Шаблон в младших пяти
// битах задаёт, какие позиции могут содержать команды перехода.
fn ia64(b: &mut [u8], base: u32, adjust: impl Fn(u32, u32) -> u32) -> usize {
    for (i, chunk) in b.chunks_exact_mut(16).enumerate() {
        let slots = match chunk[0] & 31 {
            16..=17 | 24..=25 | 28..=29 => 4,
            18..=19 => 6,
            22..=23 => 7,
            _ => continue,
        };
        let mut bundle = u128::from_le_bytes(chunk[..].try_into().unwrap());
        for slot in 0..3 {
            if slots & (1 << slot) == 0 {
                continue;
            }
            let shift = 5 + slot * 41;
            let ins = bundle >> shift;
            if (ins >> 37) & 15 != 5 || (ins >> 9) & 7 != 0 {
                continue;
            }
            let old = (((ins >> 13) & 0xfffff) | ((ins >> 16) & 0x100000)) as u32;
            let v = u128::from(adjust(old, (base >> 4).wrapping_add(i as u32)));
            let fields = ((v & 0xfffff) << 13) | ((v & 0x100000) << 16);
            bundle =
                (bundle & !(((0xfffffu128 << 13) | (1u128 << 36)) << shift)) | (fields << shift);
        }
        chunk.copy_from_slice(&bundle.to_le_bytes());
    }
    b.len() & !15
}

fn x86(b: &mut [u8], base: u32, mask: &mut u32, adjust: impl Fn(u32, u32) -> u32) -> usize {
    let mut i = 0;
    while i + 5 <= b.len() {
        if i.is_multiple_of(32) && i + 36 <= b.len() {
            let skip = super::byte_scan::skip(b[i..].first_chunk().unwrap());
            if skip != 0 {
                *mask = (*mask << skip.min(3)) & 7;
                i += skip;
                continue;
            }
        }
        if b[i] & 0xfe != 0xe8 {
            *mask = (*mask << 1) & 7;
            i += 1;
            continue;
        }
        let back = mask.count_ones();
        let shift = if back == 0 {
            0
        } else {
            8 * (32 - mask.leading_zeros())
        };
        let ambiguous =
            back > 1 || (back == 1 && matches!(b[i + 4 - (shift / 8) as usize], 0 | 255));
        if ambiguous || !matches!(b[i + 4], 0 | 255) {
            *mask = ((*mask << 1) | 1) & 7;
            i += 1;
            continue;
        }
        let target = &mut b[i + 1..i + 5];
        let pc = base.wrapping_add(i as u32).wrapping_add(5);
        let mut v = adjust(u32::from_le_bytes(target[..].try_into().unwrap()), pc);
        if shift != 0 && matches!((v >> (24 - shift)) as u8, 0 | 255) {
            v = adjust(v ^ (u32::MAX >> shift), pc);
        }
        target.copy_from_slice(&(((v << 7) as i32 >> 7).to_le_bytes()));
        *mask = 0;
        i += 5;
    }
    i
}

pub use super::branch_io::{Stream, Writer};
