//! Таблицы Хаффмана BZip2. Группы по 50 символов выбирают дерево по
//! фактической цене кода, затем частоты пересчитываются по группам.
use super::GROUP;
use crate::huffman::lengths;
pub(super) fn train(seq: &[u16], n: usize) -> (Vec<Vec<u8>>, Vec<usize>) {
    let groups = match seq.len() {
        0..200 => 2,
        200..600 => 3,
        600..1200 => 4,
        1200..2400 => 5,
        _ => 6,
    };
    let mut freq = vec![0; n];
    for &v in seq {
        freq[v as usize] += 1
    }
    let mut costs = vec![vec![15; n]; groups];
    let mut at = 0;
    let mut left = seq.len();
    for (i, cost) in costs.iter_mut().enumerate() {
        let target = left / (groups - i);
        let mut acc = 0;
        while at < n && (acc < target || i + 1 == groups) {
            cost[at] = 0;
            acc += freq[at];
            at += 1
        }
        left -= acc
    }
    // Ровная таблица даёт несжимаемым фрагментам отдельную группу,
    // чтобы они не ухудшали статистику коротких серий.
    if groups == 6 && n > 240 {
        costs[groups - 1].fill(8)
    }
    let mut selectors = Vec::with_capacity(seq.len().div_ceil(GROUP));
    for step in 0..6 {
        let mut order = [0, 1, 2, 3, 4, 5];
        selectors.clear();
        let mut usage = vec![vec![0u32; n]; groups];
        for chunk in seq.chunks(GROUP) {
            let mut best = (usize::MAX, 0);
            for (at, &i) in order[..groups].iter().enumerate() {
                let table = &costs[i];
                let price = chunk
                    .iter()
                    .map(|&v| table[v as usize] as usize)
                    .sum::<usize>();
                best = best.min((price + if step == 0 { 0 } else { at }, at))
            }
            let chosen = super::move_front(&mut order, best.1);
            selectors.push(chosen);
            let hist = &mut usage[chosen];
            for &s in chunk {
                hist[s as usize] += 1
            }
        }
        for (row, hist) in costs.iter_mut().zip(usage) {
            *row = lengths(&hist, 17)
        }
    }
    (costs, selectors)
}
pub(super) fn canonical(lengths: &[u8]) -> Vec<u32> {
    let mut codes = vec![0; lengths.len()];
    let mut next = 0;
    for n in 1..=17 {
        next <<= 1;
        for (i, &v) in lengths.iter().enumerate() {
            if v == n {
                codes[i] = next;
                next += 1
            }
        }
    }
    codes
}
