//! Восстанавливает чередующиеся каналы аудиофильтра RAR4.
//! Обрабатывает один блок из очереди фильтров без запуска кода из архива.

/// Декодирует остатки прогноза на месте. Состояние каждого канала
/// независимо и сбрасывается на границе блока.
pub(super) fn decode(block: &mut [u8], channels: usize) -> anyhow::Result<()> {
    anyhow::ensure!(
        (1..=128).contains(&channels) && block.len() <= 0x20000,
        "invalid RAR4 audio block"
    );
    let input = block.to_vec();
    let mut residuals = input.into_iter();
    for channel in 0..channels {
        let mut weights = [0i32; 3];
        let mut errors = [0i32; 7];
        let mut history = [0i32; 3];
        let mut previous = 0u8;
        let mut delta = 0;
        for (index, sample) in block.iter_mut().skip(channel).step_by(channels).enumerate() {
            history = [delta, delta - history[0], history[1]];
            let prediction =
                weights[0] * history[0] + weights[1] * history[1] + weights[2] * history[2];
            let residual = residuals
                .next()
                .expect("each position belongs to one channel");
            *sample = previous
                .wrapping_add((prediction >> 3) as u8)
                .wrapping_sub(residual);
            delta = sample.wrapping_sub(previous) as i8 as i32;
            previous = *sample;
            let error = i32::from(residual as i8) * 8;
            errors[0] += error.abs();
            for (pair, feature) in errors[1..].as_chunks_mut::<2>().0.iter_mut().zip(history) {
                pair[0] += (error - feature).abs();
                pair[1] += (error + feature).abs();
            }
            // Формат требует первой коррекции сразу после нулевого отсчёта.
            if index % 32 == 0 {
                let best = (0..7).min_by_key(|&i| errors[i]).unwrap();
                if best != 0 {
                    let w = &mut weights[(best - 1) / 2];
                    *w = (*w + if best % 2 == 0 { 1 } else { -1 }).clamp(-17, 16);
                }
                errors.fill(0);
            }
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::decode;

    #[test]
    fn interleaved_channels_and_partial_frame() {
        let mut bytes = [1, 2, 3, 10, 20];
        decode(&mut bytes, 2).unwrap();
        assert_eq!(bytes, [255, 246, 253, 226, 250]);
        assert!(decode(&mut bytes, 0).is_err());
        assert!(decode(&mut bytes, 129).is_err());
    }
}
