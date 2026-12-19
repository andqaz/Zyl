//! Построение и сериализация таблиц FSE для фактических частот блока.
//! Выбор учитывает и биты данных, и стоимость записи самой таблицы.
use super::encode_seq::Bits;
pub(super) fn normalize(hist: &[usize], log: usize) -> Vec<i16> {
    let total: usize = hist.iter().sum();
    let target = 1usize << log;
    let mut freq: Vec<i16> = hist
        .iter()
        .map(|&v| {
            if v == 0 {
                0
            } else {
                ((v * target + total / 2) / total).max(1) as i16
            }
        })
        .collect();
    let mut sum = freq.iter().sum::<i16>() as usize;
    while sum != target {
        let grow = sum < target;
        let best = (0..freq.len())
            .filter(|&i| freq[i] > if grow { 0 } else { 1 })
            .max_by_key(|&i| {
                let delta = (hist[i] * target) as i64 - (total * freq[i] as usize) as i64;
                if grow { delta } else { -delta }
            })
            .expect("FSE capacity exceeds alphabet");
        if grow {
            sum += 1;
            freq[best] += 1
        } else {
            sum -= 1;
            freq[best] -= 1
        }
    }
    freq
}
pub(super) fn price(hist: &[usize], freq: &[i16], log: usize) -> usize {
    hist.iter()
        .zip(freq)
        .filter(|(v, _)| **v > 0)
        .map(|(&v, &f)| (v as f64 * (log as f64 - (f.abs() as f64).log2())) as usize)
        .sum()
}
pub(super) fn header(out: &mut Vec<u8>, log: usize, freq: &[i16]) {
    let mut bits = Bits {
        out,
        pending: 0,
        n: 0,
    };
    bits.push(4, log - 5);
    let mut left = 1usize << log;
    let mut i = 0;
    while left > 0 {
        let width = (left + 1).ilog2() as usize;
        let split = (2 << width) - left - 2;
        let n = freq[i] as usize;
        let mut v = n + 1;
        if v >= 1 << width {
            v += split
        }
        bits.push(width + usize::from(v >= split), v);
        left -= n;
        i += 1;
        if n == 0 {
            let mut zeros = 0;
            while i < freq.len() && freq[i] == 0 {
                zeros += 1;
                i += 1
            }
            while zeros >= 3 {
                bits.push(2, 3);
                zeros -= 3
            }
            bits.push(2, zeros)
        }
    }
    if bits.n > 0 {
        bits.out.push(bits.pending as u8)
    }
}
