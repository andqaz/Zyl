//! Альтернативное разбиение готового плана Brotli на метаблоки.
//! Длинные серии литералов передаются напрямую. Ссылки LZ и история
//! расстояний остаются общими, поиск совпадений не повторяется.
use super::{Plan, Writer};

const RAW_THRESHOLD: usize = 8192;

fn header(out: &mut Writer, len: usize, raw: bool) {
    let wide = usize::from(len > 65536);
    out.put(1, 0);
    out.put(2, wide);
    out.put(16 + 4 * wide, len - 1);
    out.put(1, raw as usize);
}

pub(super) fn encode(plan: &Plan, data: &[u8]) -> Option<Vec<u8>> {
    if plan.commands.len() < 2
        || !plan
            .commands
            .iter()
            .any(|c| c.insert as usize >= RAW_THRESHOLD)
    {
        return None;
    }
    let mut out = Writer::new();
    out.put(4, 7);
    let mut begin = 0;
    let mut part = Plan::new();
    for cmd in &plan.commands {
        let mut from = cmd.start as usize;
        let pos = from + cmd.insert as usize;
        if pos - from >= RAW_THRESHOLD {
            if from > begin {
                header(&mut out, from - begin, false);
                part.write(data, &mut out);
                part = Plan::new();
            }
            header(&mut out, pos - from, true);
            out.align();
            out.bytes.extend_from_slice(&data[from..pos]);
            begin = pos;
            from = pos;
            if pos == data.len() {
                break;
            }
        }
        part.add(
            data,
            from,
            pos,
            cmd.copy as usize,
            (cmd.dist as usize, cmd.bits as usize),
        );
    }
    if begin < data.len() {
        header(&mut out, data.len() - begin, false);
        part.write(data, &mut out);
    }
    out.put(2, 3);
    out.align();
    Some(out.bytes)
}
