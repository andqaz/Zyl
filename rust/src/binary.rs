//! Подбор шага табличных данных для двоичного режима ZYL. Обратное
//! преобразование выполняет существующий декодер Dense Columns.
use anyhow::Result;
const TILE: usize = 16384;

// Оценка по выборке соседних записей без предположения о выравнивании начала файла.
fn stride(tile: &[u8]) -> Option<usize> {
    let mut best = (0, 0);
    for width in 25..=256.min(tile.len() / 8) {
        // При равенстве остаётся первая ширина. Прекращаем поиск,
        // когда даже все оставшиеся совпадения не изменят выбор.
        let required = (best.0 + 1).max(36);
        let mut score = 0;
        let span = tile.len() - width;
        for chunk in (0..96).step_by(8) {
            if score + (96 - chunk) < required {
                break;
            }
            for i in chunk..chunk + 8 {
                let pos = i * span / 96;
                score +=
                    usize::from(tile[pos].wrapping_sub(tile[pos + width]).wrapping_add(2) <= 4);
            }
        }
        if score == 96 {
            return Some(width);
        }
        if score > best.0 {
            best = (score, width);
        }
    }
    (best.0 >= 36).then_some(best.1)
}

/// Проверяет несколько участков до дорогостоящего перебора всех плиток.
pub(crate) fn likely_table(data: &[u8]) -> bool {
    data.chunks(TILE)
        .step_by(8)
        .any(|tile| stride(tile).is_some())
}

pub(crate) fn candidate(input: &[u8], level: i32) -> Result<Option<Vec<u8>>> {
    let mut body = input.to_vec();
    let mut header = vec![2, 0, 0];
    let mut count = 0u16;
    let mut delta = vec![0; TILE];
    for (index, tile) in input.chunks(TILE).enumerate() {
        let Some(width) = stride(tile) else { continue };
        let rows = tile.len() / width;
        let n = rows * width;
        for col in 0..width {
            let mut prev = 0;
            for row in 0..rows {
                let value = tile[row * width + col];
                delta[col * rows + row] = value.wrapping_sub(prev);
                prev = value;
            }
        }
        let cost = |b: &[u8]| zyl_codecs::lz4::block::cost(b);
        if cost(&delta[..n]) + 16 >= cost(&tile[..n]) {
            continue;
        }
        let start = index * TILE;
        body[start..start + n].copy_from_slice(&delta[..n]);
        header.extend((start as u32).to_le_bytes());
        header.extend((width as u16).to_le_bytes());
        header.extend((rows as u16).to_le_bytes());
        count += 1;
    }
    if count == 0 {
        return Ok(None);
    }
    header[1..3].copy_from_slice(&count.to_le_bytes());
    header.extend(zyl_codecs::zst::compress(&body, level + 4)?);
    Ok(Some(header))
}

#[cfg(test)]
mod tests {
    #[test]
    fn mixed_columns_and_tail() {
        let input: Vec<u8> = (0usize..65573)
            .map(|i| ((i % 64) * 71 + (i / 64) * (1 + (i % 64) % 3)) as u8)
            .collect();
        let encoded = super::candidate(&input, 9).unwrap().unwrap();
        assert_eq!(crate::dense::restore(&encoded, input.len()).unwrap(), input);
    }
}
