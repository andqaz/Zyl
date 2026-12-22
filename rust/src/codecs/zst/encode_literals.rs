//! Сжатие литералов Zstandard с таблицей Хаффмана и двумя состояниями
//! FSE для её описания. При отсутствии выигрыша вызывающий код пишет Raw.
use super::{
    distribution,
    encode_seq::{Bits, Map},
    invalid,
};
use std::io;
fn weights(src: &[u8]) -> io::Result<Option<Vec<u8>>> {
    let mut hist = [0usize; 12];
    for &v in src {
        hist[v as usize] += 1
    }
    if hist.iter().any(|&v| v == src.len()) {
        return Ok(None);
    }
    let freq = distribution::normalize(&hist, 5);
    let mut desc = vec![0];
    distribution::header(&mut desc, 5, &freq);
    let map = Map::new(5, &freq);
    let mut states = [None, None];
    let mut bits = Bits {
        out: &mut desc,
        n: 0,
        pending: 0,
    };
    for (i, &v) in src.iter().enumerate().rev() {
        let state = &mut states[i & 1];
        *state = Some(map.encode(v as usize, *state, &mut bits)?)
    }
    bits.push(5, states[1].ok_or_else(invalid)?);
    bits.push(5, states[0].ok_or_else(invalid)?);
    bits.out.push(bits.pending as u8 | (1 << bits.n));
    if desc.len() > 128 {
        return Ok(None);
    }
    desc[0] = desc.len() as u8 - 1;
    Ok(Some(desc))
}
pub(super) fn write(lits: &[u8], out: &mut Vec<u8>) -> io::Result<bool> {
    let n = lits.len();
    if n < 128 {
        return Ok(false);
    }
    let mut freq = [0u32; 256];
    for &v in lits {
        freq[v as usize] += 1
    }
    // Даже равномерные 128 символов дают экономию в один бит на байт.
    if freq.iter().all(|&count| count != 0)
        && freq.iter().copied().max().unwrap_or(0) as usize * 64 < n
    {
        return Ok(false);
    }
    let mut len = [0u8; 256];
    let present = freq.iter().copied().filter(|&n| n != 0).collect::<Vec<_>>();
    let lengths = crate::huffman::lengths(&present, 11);
    let mut used = lengths.iter();
    for i in 0..256 {
        if freq[i] > 0 {
            len[i] = *used.next().ok_or_else(invalid)?
        }
    }
    let log = lengths.into_iter().max().ok_or_else(invalid)?;
    let mut codes = [0usize; 256];
    let mut next = 0;
    for k in (1..=log).rev() {
        for (i, &v) in len.iter().enumerate() {
            if v == k {
                codes[i] = next;
                next += 1
            }
        }
        next >>= 1
    }
    let last = len.iter().rposition(|&v| v > 0).ok_or_else(invalid)?;
    let weights_vec = len[..last]
        .iter()
        .map(|&v| if v > 0 { log + 1 - v } else { 0 })
        .collect::<Vec<_>>();
    let direct = last <= 128;
    let mut data = if direct {
        let mut table = vec![(127 + last) as u8];
        for v in weights_vec.chunks(2) {
            table.push((v[0] << 4) | v.get(1).copied().unwrap_or(0))
        }
        table
    } else if let Some(table) = weights(&weights_vec)? {
        table
    } else {
        return Ok(false);
    };
    let jump = data.len();
    let chunk = if n < 1024 {
        n
    } else {
        data.resize(jump + 6, 0);
        n.div_ceil(4)
    };
    for (i, group) in lits.chunks(chunk).enumerate() {
        let start = data.len();
        let mut b = Bits {
            out: &mut data,
            n: 0,
            pending: 0,
        };
        for &v in group.iter().rev() {
            b.push(len[v as usize] as usize, codes[v as usize])
        }
        b.out.push(b.pending as u8 | (1 << b.n));
        if chunk < n && i < 3 {
            let size = (data.len() - start) as u16;
            data[jump + 2 * i..jump + 2 * i + 2].copy_from_slice(&size.to_le_bytes())
        }
    }
    if data.len() + 4 >= n {
        return Ok(false);
    }
    let (width, fmt) = if n < 1024 {
        (10, 0)
    } else if n < 16384 {
        (14, 2)
    } else {
        (18, 3)
    };
    let header = 2 | (fmt << 2) | (n << 4) | (data.len() << (width + 4));
    out.extend_from_slice(&header.to_le_bytes()[..(2 * width + 4) / 8]);
    out.extend_from_slice(&data);
    Ok(true)
}
