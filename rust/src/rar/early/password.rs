//! Совместимость с историческими паролями RAR 1.3 и 1.5. Эти методы
//! применяются только при чтении. Целостность проверяет контейнер RAR.
use zeroize::Zeroizing;

fn polynomial(byte: u8) -> u32 {
    (0..8).fold(byte as u32, |x, _| {
        (x >> 1) ^ (0xedb88320 & 0u32.wrapping_sub(x & 1))
    })
}

pub(in crate::rar) fn decrypt(data: &mut [u8], password: &[u8], version: u8) {
    if version == 13 {
        let mut s = Zeroizing::new([0u8; 3]);
        for &x in password {
            s[0] = s[0].wrapping_add(x);
            s[1] ^= x;
            s[2] = s[2].wrapping_add(x).rotate_left(1);
        }
        for x in data {
            s[1] = s[1].wrapping_add(s[2]);
            s[0] = s[0].wrapping_add(s[1]);
            *x = x.wrapping_sub(s[0]);
        }
        return;
    }
    let crc = !zyl_codecs::crc32::hash(password);
    let mut keys = Zeroizing::new([crc as u16, (crc >> 16) as u16, 0, 0]);
    let [a, b, c, d] = &mut *keys;
    for &x in password {
        let v = polynomial(x);
        *c ^= v as u16 ^ u16::from(x);
        *d = d.wrapping_add((v >> 16) as u16).wrapping_add(x as u16);
    }
    for x in data {
        let next = a.wrapping_add(0x1234);
        let word = polynomial((next >> 1) as u8);
        *b ^= word as u16;
        *c = c.wrapping_sub((word >> 16) as u16);
        *d = d.rotate_right(2) ^ b.rotate_right(1);
        *a = next ^ *c ^ *d;
        *x ^= (*a >> 8) as u8;
    }
}
