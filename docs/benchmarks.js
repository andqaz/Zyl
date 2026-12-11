/* Замеры для страницы скачивания. Каждая строка ссылается на отдельную
 * опубликованную серию. Время участников указано в секундах. */
const siteBenchmarks = [
  {format:'ZIP · 100 000', task:'create', zyl:3.937, other:4.781, input:'largeZip', version:'1.3.1', report:'zip-mixed-131.md'},
  {format:'ZIP · 100 000', task:'extract', zyl:33.991, other:80.286, input:'largeZip', version:'1.3.1', report:'zip-mixed-131.md'},
  {format:'TAR.BZ2', task:'create', zyl:3.449, other:4.871, report:'tar-bz2-block-order.md'},
  {format:'TAR.BZ2', task:'extract', zyl:2.101, other:2.603, report:'tar-bz2-block-order.md'},
  {format:'TAR.ZST', task:'extract', zyl:0.570, other:0.949, explorerSeries:{seconds:0.800, report:'tar-zst-extract-7zip-explorer.md'}, report:'tar-zst-extract-memory.md'},
  {format:'TAR.GZ', task:'extract', zyl:0.587, other:0.943, extra:[['bsdtar',0.614],['explorer',0.867]], report:'tar-gz-mixed.md'},
  {format:'TAR.LZ4', task:'create', zyl:0.734, other:4.491, tool:'7-Zip + lz4', extra:[['tar.exe + lz4',1.033]], report:'tar-lz4-size-speed.md'},
  {format:'RAR', task:'extract', explorerSeries:{seconds:4.854, report:'rar-read-extract.md'}, zyl:0.895, other:1.153, report:'rar-extract-memory.md'},
  {format:'RAR solid', task:'extract', zyl:0.907, other:1.153, report:'rar-extract-memory.md'},
  {format:'CAB MSZIP', task:'extract', zyl:0.562, other:0.815, report:'cab-extract-memory.md'},
  {format:'CAB LZX', task:'extract', zyl:0.585, other:0.847, report:'cab-extract-memory.md'},
  {format:'ISO / UDF', task:'extract', zyl:24.623, other:35.874, input:'isoInput', report:'disk_image/windows10-udf.md'},
  {format:'DMG · UDRO', task:'create', zyl:2.078, other:32.952, tool:'hdiutil create', os:'macOS ARM64', report:'disk_image/macos-dmg.md'},
  {format:'ZIP · Zyl 1.0.3', task:'create', zyl:2.06, other:4.27, extra:[['explorer',7.31]], input:'zipInput', report:'zip-windows-103.json'}
];

/** Обновляет таблицу и коэффициент из одного замера, сохраняя выбор при смене языка. */
function updateBenchmark(lang, copy) {
  const field = document.getElementById('benchmark-case');
  const index = field.selectedIndex < 0 ? 1 : field.selectedIndex;
  field.setAttribute('aria-label', copy.selectTest);
  if (field.lang !== lang) {
    field.replaceChildren(new Option(copy.overview), ...siteBenchmarks.map(item => new Option(item.format+' · '+copy[item.task])));
    field.selectedIndex = index;
    field.lang = lang;
  }

  const overview = index === 0;
  document.getElementById('speed-overview').hidden = !overview;
  document.getElementById('speed-detail').hidden = overview;
  if (overview) {
    // Все строки сводки измерены на одном наборе из 2 000 файлов.
    const formats = ['TAR.BZ2','TAR.ZST','TAR.GZ','RAR','CAB MSZIP'];
    const rows = siteBenchmarks.filter(sample => formats.includes(sample.format)).map(sample => {
      const row = document.createElement('tr');
      const operation = document.createElement('th');
      operation.scope = 'row';
      operation.textContent = copy[sample.task]+' · '+sample.format;
      row.append(operation);
      for (const seconds of [sample.zyl, sample.other]) {
        row.insertCell().textContent = seconds.toLocaleString(lang,{minimumFractionDigits:3})+' '+copy.seconds;
      }
      const explorer = row.insertCell();
      const series = sample.explorerSeries;
      const seconds = series?.seconds ?? sample.extra?.find(([tool]) => tool === 'explorer')?.[1];
      if (seconds == null) {
        explorer.textContent = '—';
      } else {
        const source = document.createElement('a');
        source.href = 'https://github.com/andqaz/Zyl/blob/v1.2.0/bench/'+(series?.report ?? sample.report);
        source.textContent = seconds.toLocaleString(lang,{minimumFractionDigits:3})+' '+copy.seconds+(series ? '*' : '');
        explorer.append(source);
      }
      return row;
    });
    document.getElementById('overview-rows').replaceChildren(...rows);
    const section = {en:'english',ru:'русский',kk:'қазақша'};
    document.getElementById('benchmark-report').href = 'https://github.com/andqaz/Zyl/tree/main/bench#'+section[lang];
    return;
  }
  const sample = siteBenchmarks[index-1];
  const competitor = sample.tool || '7-Zip 26.06';
  const format = (value, digits) => value.toLocaleString(lang, {maximumFractionDigits:digits});
  document.getElementById('ratio').textContent = format(sample.other / sample.zyl, 2);
  const summary = {en:'Zyl speedup over '+competitor, ru:'Ускорение Zyl относительно '+competitor,
    kk:competitor+' бағдарламасымен салыстырғандағы Zyl жылдамдығы'};
  document.getElementById('benchmark-summary').textContent = summary[lang];
  document.getElementById('benchmark-context').textContent = 'Zyl '+(sample.version || (sample.format.includes('1.0.3') ? '1.0.3' : '1.2.0'))+' · '+(sample.os || 'Windows x64')+' · '+copy[sample.input || 'mixed'];
  document.getElementById('benchmark-report').href = 'https://github.com/andqaz/Zyl/blob/v'+(sample.version || '1.2.0')+'/bench/'+sample.report;

  const rows = [['Zyl',sample.zyl],[competitor,sample.other],...(sample.extra || [])];
  document.getElementById('benchmark-rows').replaceChildren(...rows.map(([tool,seconds]) => {
    const row = document.createElement('tr');
    const name = document.createElement('th');
    name.scope = 'row';
    name.textContent = tool === 'explorer' ? copy.explorer : tool;
    const time = document.createElement('td');
    time.textContent = format(seconds,3)+' '+copy.seconds;
    row.append(name,time);
    return row;
  }));
}

// Анимируем только числа видимого замера. Ссылки, единицы измерения и точность
// остаются на месте, а при прерывании сразу восстанавливаем опубликованные значения.
let finishBenchmarkCount;
function showBenchmarkNumbers(active) {
  finishBenchmarkCount?.();
  if (!active || matchMedia('(prefers-reduced-motion: reduce)').matches) return;
  const panel = document.querySelector('#speed-overview:not([hidden]), #speed-detail:not([hidden])');
  const counters = [];
  for (const cell of panel.querySelectorAll('td, #ratio')) {
    const node = cell.querySelector('a') || cell;
    const final = node.textContent;
    const match = /^(\d+)(?:([.,])(\d+))?(.*)$/.exec(final);
    if (!match) continue;
    const [, whole, separator, fraction = '', suffix] = match;
    const value = Number(whole + '.' + fraction);
    counters.push({node, final, value, digits: fraction.length, separator, suffix});
  }
  let frame;
  finishBenchmarkCount = () => {
    cancelAnimationFrame(frame);
    for (const counter of counters) counter.node.textContent = counter.final;
    finishBenchmarkCount = undefined;
  };
  const start = performance.now();
  function draw(now) {
    const progress = Math.min(1, (now - start) / 720);
    if (progress === 1) { finishBenchmarkCount(); return; }
    const eased = 1 - (1 - progress) ** 3;
    for (const {node, value, digits, separator, suffix} of counters) {
      node.textContent = (value * eased).toFixed(digits).replace('.', separator || '.') + suffix;
    }
    frame = requestAnimationFrame(draw);
  }
  draw(start);
}
