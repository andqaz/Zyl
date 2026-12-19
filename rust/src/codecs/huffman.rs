//! Построение ограниченных по длине кодов Хаффмана для BZip2 и Zstandard.
//! Сглаживание весов применяется только при превышении глубины дерева.
use std::{cmp::Reverse, collections::BinaryHeap};
pub(crate) fn lengths(freq: &[u32], limit: u8) -> Vec<u8> {
    let mut weights: Vec<_> = freq.iter().map(|&v| v.max(1)).collect();
    let n = freq.len();
    loop {
        let mut heap: BinaryHeap<_> = weights
            .iter()
            .enumerate()
            .map(|(i, &v)| Reverse((v, i)))
            .collect();
        let mut parent = vec![0; 2 * n - 1];
        for i in n..2 * n - 1 {
            let Reverse((a, x)) = heap.pop().expect("two leaves");
            let Reverse((b, y)) = heap.pop().expect("sibling");
            parent[x] = i;
            parent[y] = i;
            heap.push(Reverse((a + b, i)));
        }
        let mut result = vec![0u8; 2 * n - 1];
        for i in (0..2 * n - 2).rev() {
            result[i] = result[parent[i]] + 1
        }
        result.truncate(n);
        if result.iter().all(|&v| v <= limit) {
            return result;
        }
        for w in &mut weights {
            *w = *w / 2 + 1
        }
    }
}
