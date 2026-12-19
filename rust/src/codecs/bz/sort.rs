//! Циклическая сортировка для BWT. Удвоение длины префикса не требует
//! попарного сравнения длинных повторяющихся строк.
pub(super) fn order(src: &[u8]) -> Vec<u32> {
    let n = src.len();
    let mut ids = vec![0u32; n];
    let mut rank = vec![0u32; n];
    let mut counts = vec![0u32; n.max(65536)];
    let mut scratch = vec![0u32; n];
    let mut classes = 65536;
    for i in 0..n {
        let key = (src[i] as u32) << 8 | src[if i + 1 == n { 0 } else { i + 1 }] as u32;
        rank[i] = key;
        counts[key as usize] += 1
    }
    starts(&mut counts[..classes]);
    for (i, &key) in rank.iter().enumerate() {
        let slot = &mut counts[key as usize];
        ids[*slot as usize] = i as u32;
        *slot += 1
    }
    let mut width = 2;
    while width < n {
        counts[..classes].fill(0);
        for &r in &rank {
            counts[r as usize] += 1
        }
        starts(&mut counts[..classes]);
        for &i in &ids {
            let p = if (i as usize) < width {
                i as usize + n - width
            } else {
                i as usize - width
            };
            let slot = &mut counts[rank[p] as usize];
            scratch[*slot as usize] = p as u32;
            *slot += 1
        }
        std::mem::swap(&mut ids, &mut scratch);
        let mut prev = (u32::MAX, u32::MAX);
        classes = 0;
        for &i in &ids {
            let p = i as usize;
            let q = p + width;
            let pair = (rank[p], rank[if q >= n { q - n } else { q }]);
            if prev != pair {
                classes += 1;
                prev = pair
            }
            scratch[p] = classes as u32 - 1
        }
        if classes == n {
            break;
        }
        std::mem::swap(&mut rank, &mut scratch);
        width *= 2;
    }
    ids
}
fn starts(counts: &mut [u32]) {
    let mut sum = 0;
    for v in counts {
        let n = *v;
        *v = sum;
        sum += n
    }
}
