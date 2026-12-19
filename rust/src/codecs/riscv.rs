//! Обратимое преобразование JAL и пар AUIPC для RISC-V.
//! Неоднозначные пары с зарезервированным регистром x2 преобразуются
//! в обратном порядке, сохраняя произвольные данные между инструкциями.
pub(super) fn convert(data: &mut [u8], base: u32, encode: bool) -> usize {
    let mut i = 0;
    while i + 8 <= data.len() {
        let pc = base.wrapping_add(i as u32);
        let word = u32::from_le_bytes(data[i..i + 4].try_into().unwrap());
        if word & 0xdff == 0xef {
            let v = if encode {
                let rel = (word & 0xff000)
                    | ((word >> 20) & 0x7fe)
                    | ((word >> 9) & 0x800)
                    | ((word >> 11) & 0x100000);
                let target = pc.wrapping_add(rel);
                ((target >> 5) & 0xf000)
                    | ((target << 7) & 0xff0000)
                    | ((target << 23) & 0xff000000)
            } else {
                let target =
                    ((word & 0xf000) << 5) | ((word & 0xff0000) >> 7) | ((word >> 24) << 1);
                let rel = target.wrapping_sub(pc);
                (rel & 0xff000)
                    | ((rel & 0x7fe) << 20)
                    | ((rel & 0x800) << 9)
                    | ((rel & 0x100000) << 11)
            };
            data[i..i + 4].copy_from_slice(&(v | (word & 0xfff)).to_le_bytes());
            i += 4;
        } else if word & 127 == 0x17 {
            let next = u32::from_le_bytes(data[i + 4..i + 8].try_into().unwrap());
            let rd = (word >> 7) & 31;
            let (a, b) = if rd != 0 && rd != 2 {
                if next & 3 != 3 || (next >> 15) & 31 != rd {
                    i += 6;
                    continue;
                }
                let high = word & 0xfffff000;
                let address = if encode {
                    high.wrapping_add(((next as i32) >> 20) as u32)
                        .wrapping_add(pc)
                        .swap_bytes()
                } else {
                    high | (next >> 20)
                };
                (0x117 | (next << 12), address)
            } else {
                let reg = word >> 27;
                if rd != 2 || word & 0x3000 != 0x3000 || reg == 0 || reg == 2 {
                    i += 4;
                    continue;
                }
                let rel = if encode {
                    next
                } else {
                    next.swap_bytes().wrapping_sub(pc)
                };
                let high = if encode { rel } else { rel.wrapping_add(2048) };
                (
                    (high & 0xfffff000) | (reg << 7) | 0x17,
                    (word >> 12) | (rel << 20),
                )
            };
            data[i..i + 4].copy_from_slice(&a.to_le_bytes());
            data[i + 4..i + 8].copy_from_slice(&b.to_le_bytes());
            i += 8;
        } else {
            i += 2
        }
    }
    i
}
