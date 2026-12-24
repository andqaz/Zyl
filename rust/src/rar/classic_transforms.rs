//! Стандартные преобразования RAR4 для изображений и кода IA-64.
//! Обрабатывают только проверенный диапазон блока без исполнения программ VM.
use anyhow::{Result, ensure};

/// Восстанавливает каналы из разностей, затем добавляет зелёную компоненту.
pub(super) fn rgb(data: &mut [u8], [stride, red]: [usize; 2]) -> Result<()> {
    ensure!(
        (3..=131072).contains(&data.len()) && (3..=data.len() + 3).contains(&stride) && red < 3,
        "invalid RAR4 RGB parameters"
    );
    let mut pixels = vec![0u8; data.len()];
    let mut pos = 0;
    for channel in 0..3 {
        let mut left = 0;
        for i in (channel..pixels.len()).step_by(3) {
            let prediction = if i < stride {
                left
            } else {
                let corner = pixels[i - stride];
                let top = pixels[i - stride + 3];
                let estimate = i32::from(left) + i32::from(top) - i32::from(corner);
                [left, top, corner]
                    .into_iter()
                    .min_by_key(|&v| estimate.abs_diff(i32::from(v)))
                    .unwrap()
            };
            left = prediction.wrapping_sub(data[pos]);
            pixels[i] = left;
            pos += 1;
        }
    }
    for pixel in pixels[red..].as_chunks_mut::<3>().0 {
        pixel[0] = pixel[0].wrapping_add(pixel[1]);
        pixel[2] = pixel[2].wrapping_add(pixel[1]);
    }
    data.copy_from_slice(&pixels);
    Ok(())
}

/// Восстанавливает 20-битные смещения переходов в пакетах IA-64.
/// Последние 21 байт не могут начинать пакет по правилам фильтра.
pub(super) fn itanium(data: &mut [u8], start: usize) -> Result<()> {
    ensure!(
        (21..=262144).contains(&data.len()),
        "invalid RAR4 IA-64 block"
    );
    const MASK: u128 = (1 << 20) - 1;
    for i in (0..data.len() - 21).step_by(16) {
        let slots = match data[i] & 31 {
            16 | 17 | 24 | 25 | 28 | 29 => 4,
            18 | 19 => 6,
            22 | 23 => 7,
            _ => continue,
        };
        let mut word = u128::from_le_bytes(data[i..i + 16].try_into()?);
        for slot in 0..3 {
            let bit = 5 + 41 * slot;
            if slots & (1 << slot) == 0 || (word >> (bit + 37)) & 15 != 5 {
                continue;
            }
            let shift = bit + 13;
            let relative = (word >> shift).wrapping_sub(((start >> 4) + (i >> 4)) as u128) & MASK;
            word = (word & !(MASK << shift)) | (relative << shift);
        }
        data[i..i + 16].copy_from_slice(&word.to_le_bytes());
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::{itanium, rgb};

    #[test]
    fn rgb_predictor_and_green_channel() {
        let mut data = [255, 255, 255, 255, 254, 254, 254, 254, 253, 253, 253, 253];
        rgb(&mut data, [6, 0]).unwrap();
        assert_eq!(data, [3, 2, 5, 6, 4, 10, 9, 6, 15, 12, 8, 20]);
        let mut shifted = [255, 254, 253, 252];
        rgb(&mut shifted, [6, 1]).unwrap();
        assert_eq!(shifted, [1, 7, 4, 7]);
    }

    #[test]
    fn itanium_all_slots_and_tail() {
        let mut data = [0u8; 38];
        let mut word = 22u128;
        for shift in [5, 46, 87] {
            word |= ((5u128 << 37) | (9 << 13)) << shift;
        }
        data[..16].copy_from_slice(&word.to_le_bytes());
        data[16..32].copy_from_slice(&word.to_le_bytes());
        let mut boundary = data;
        itanium(&mut boundary[..37], 128).unwrap();
        assert_eq!(boundary[16..32], word.to_le_bytes());
        itanium(&mut data, 128).unwrap();
        let decoded = u128::from_le_bytes(data[..16].try_into().unwrap());
        for shift in [18, 59, 100] {
            assert_eq!((decoded >> shift) & 0xfffff, 1);
        }
        let second = u128::from_le_bytes(data[16..32].try_into().unwrap());
        for shift in [18, 59, 100] {
            assert_eq!((second >> shift) & 0xfffff, 0);
        }
    }

    #[test]
    fn rejects_invalid_ranges() {
        assert!(rgb(&mut [0; 6], [2, 0]).is_err());
        assert!(rgb(&mut [0; 6], [6, 3]).is_err());
        assert!(itanium(&mut [0; 20], 0).is_err());
    }
}
