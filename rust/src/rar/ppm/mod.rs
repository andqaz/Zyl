//! Команды PPMd в RAR4. Модель и арифметический декодер разделяются с 7z.
use super::huffman::Bits;
use anyhow::{Context as _, Result, ensure};
pub(super) use zyl_codecs::ppm::Model;
use zyl_codecs::ppm::Range;

pub(super) fn block(
    state: &mut Option<Model>,
    b: &mut Bits,
    out: &mut Vec<u8>,
    output: &mut super::output::Output,
    filters: &mut super::classic_filters::Programs,
    pending: &mut Vec<super::lz::Filter>,
    work: &mut usize,
) -> Result<bool> {
    let flags = b.get(7)?;
    if flags & 32 != 0 {
        let memory = (1 + b.get(8)?) << 20;
        let mut order = 1 + (flags & 31);
        if order > 16 {
            order = 16 + 3 * (order - 16);
        }
        ensure!(order > 1);
        *state = Some(Model::checked(order, memory)?);
    }
    let model = state.as_mut().context("missing PPM context")?;
    if flags & 64 != 0 {
        model.mark = b.get(8)? as u8;
    }
    let mut range = Range::rar(b.get(32)? as u32)?;
    let mut next = || Ok(b.get(8)? as u8);
    loop {
        output.flush_block(out, pending)?;
        let value = model.symbol(&mut next, &mut range)?;
        if value == model.mark {
            let cmd = model.symbol(&mut next, &mut range)?;
            match cmd {
                0 => return Ok(false),
                2 => return Ok(true),
                3 => {
                    ensure!(pending.len() < 8192);
                    let filter = filters.read(
                        || model.symbol(&mut next, &mut range),
                        output.sent + out.len() - output.start,
                        output.sent + output.end - output.start,
                        work,
                    )?;
                    pending.push(filter);
                    continue;
                }
                4 | 5 => {
                    let mut d = 0usize;
                    if cmd == 4 {
                        for _ in 0..3 {
                            d = (d << 8) | model.symbol(&mut next, &mut range)? as usize;
                        }
                    }
                    // Дальняя ссылка кодирует расстояние минус два, серия — минус один.
                    d += usize::from(cmd == 4);
                    let len = model.symbol(&mut next, &mut range)? as usize
                        + if cmd == 4 { 32 } else { 4 };
                    ensure!(d < output.window && d < out.len() && len <= output.end - out.len());
                    let start = out.len() - 1 - d;
                    if d == 0 {
                        out.resize(out.len() + len, out[start]);
                    } else {
                        let mut left = len;
                        while left > 0 {
                            let n = left.min(out.len() - start);
                            out.extend_from_within(start..start + n);
                            left -= n;
                        }
                    }
                    continue;
                }
                _ => (),
            }
        }
        ensure!(out.len() < output.end, "PPM output overflow");
        out.push(value);
    }
}
