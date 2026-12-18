/* Замеры для страницы скачивания. Каждая строка ссылается на отдельную
 * опубликованную серию. Время участников указано в секундах. */
const macSamples = [
  {format:'macOS · ZIP', task:'extract', files:100000, zyl:4.4049, other:22.0399},
  {format:'macOS · ZIP', task:'create', files:2000, zyl:0.20070, other:1.22623},
  {format:'macOS · 7z', task:'extract', files:100000, zyl:8.3945, other:28.7849}
].map(row => ({...row, version:'1.8.0', tool:'Archive Utility 10.15', report:'mac-180.md'}));

// Один полный прогон на профиль. В каждой паре первым указан ZYL,
// вторым — 7z Solid. Размер в байтах, рабочий набор в МиБ, время в секундах.
const zylSamples = [
  {cpu:24, bytes:[35501645,35714912], create:[1.5815,5.8010], extract:[27.6577,28.9866],
    createRAM:[37.03,436.08], extractRAM:[24.36,124.77]},
  {cpu:2, bytes:[35466205,35714912], create:[3.7984,5.9855], extract:[26.3937,27.5548],
    createRAM:[27.75,429.80], extractRAM:[21.29,117.63]}
].flatMap(profile => ['create','extract'].map(task => ({
  task, format:'ZYL · '+profile.cpu+' CPU', version:'0.17', files:100000,
  cpu:profile.cpu, bytes:profile.bytes, ram:profile[task+'RAM'],
  zyl:profile[task][0], other:profile[task][1], tool:'7z Solid',
  report:'zyl-017-comparison.md'
})));

const siteBenchmarks = [
  ...zylSamples,
  ...macSamples,
  {format:'ZIP · 24 CPU', task:'create', zyl:0.142300, other:0.203300, extra:[['Windows tar',0.936850]], input:'zip160', version:'1.6.0', report:'zip-160.md'},
  {format:'ZIP · 24 CPU', task:'extract', zyl:0.635650, other:2.244700, extra:[['Windows tar',2.653850]], input:'zip160', version:'1.6.0', report:'zip-160.md'},
  {format:'ZIP · 2 CPU', task:'create', zyl:0.314700, other:0.711750, extra:[['Windows tar',0.872900]], input:'zip160', version:'1.6.0', report:'zip-160.md'},
  {format:'ZIP · 2 CPU', task:'extract', zyl:0.982200, other:1.702150, extra:[['Windows tar',2.144750]], input:'zip160', version:'1.6.0', report:'zip-160.md'},
  {format:'ZIP · 100 000', task:'create', zyl:3.4091, other:4.93905, input:'largeZip', version:'1.4.0', report:'zip-140.md'},
  ...[
    ['ZIP','create',35.73,65.09,123.77],
    ['7z','create',58.45,64.18,942.33],
    ['TAR.XZ','create',76.17,132.71,959.25],
    ['TAR.BZ2','create',126.44,180.12,1404.88],
    ['ZIP','extract',118.26,275.83,195.97],
    ['RAR','extract',123.27,261.27,241.46],
    ['WIM','extract',121.64,270.80,null],
    ['IMG','extract',234.57,258.58,249.35]
  ].map(([format,task,zyl,other,tar]) => ({
    format, task, zyl:zyl/1000, other:other/1000, version:'1.4.0', input:'speedContext',
    extra:tar == null ? [] : [['Windows tar',tar/1000]], report:'matrix-140.md'
  })),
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
  const index = field.selectedIndex < 0 ? 0 : field.selectedIndex;
  field.setAttribute('aria-label', copy.selectTest);
  if (field.lang !== lang) {
    field.replaceChildren(new Option(copy.overview), ...siteBenchmarks.map(item => new Option(item.format+' · '+copy[item.task]+(item.version || item.format.includes('1.0.3') ? '' : ' · '+(item.os || '1.2.0')))));
    field.selectedIndex = index;
    field.lang = lang;
  }

  const overview = index === 0;
  document.getElementById('speed-overview').hidden = !overview;
  document.getElementById('speed-detail').hidden = overview;
  document.querySelector('#speed-detail [data-copy="elapsed"]').textContent = copy.elapsed;
  if (overview) {
    const rows = siteBenchmarks.filter(sample => sample.report === 'zip-160.md').map(sample => {
      const row = document.createElement('tr');
      const operation = document.createElement('th');
      operation.scope = 'row';
      operation.textContent = copy[sample.task]+' · '+sample.format;
      row.append(operation);
      const times = [sample.zyl, sample.other, sample.extra[0]?.[1]];
      const max = Math.max(...times.filter(Number.isFinite));
      for (const seconds of times) {
        const cell = row.insertCell();
        cell.textContent = seconds == null ? '—' : seconds.toLocaleString(lang,{minimumFractionDigits:3,maximumFractionDigits:3});
        if (seconds != null) cell.style.setProperty('--time', (100*seconds/max)+'%');
      }
      return row;
    });
    document.getElementById('overview-rows').replaceChildren(...rows);
    document.getElementById('benchmark-report').href = 'https://github.com/andqaz/Zyl/blob/v1.6.0/bench/zip-160.md';
    return;
  }
  const sample = siteBenchmarks[index-1];
  const competitor = sample.tool || '7-Zip 26.06';
  const format = (value, digits) => value.toLocaleString(lang, {maximumFractionDigits:digits});
  document.getElementById('ratio').textContent = format(sample.other / sample.zyl, 2);
  document.getElementById('benchmark-summary').textContent = featureCopy[lang].ratio.replace('%',competitor);
  document.getElementById('benchmark-context').textContent = 'Zyl '+(sample.version || (sample.format.includes('1.0.3') ? '1.0.3' : '1.2.0'))+' · '+(sample.input === 'speedContext' ? copy.speedContext : (sample.os || 'Windows x64')+' · '+copy[sample.input || 'mixed']);
  document.getElementById('benchmark-report').href = 'https://github.com/andqaz/Zyl/blob/v'+(sample.version || '1.2.0')+'/bench/'+sample.report;

  if (macSamples.includes(sample)) {
    document.getElementById('benchmark-context').textContent = macContext(sample, lang);
  }
  if (zylSamples.includes(sample)) {
    document.querySelector('#speed-detail [data-copy="elapsed"]').textContent = copy[sample.task];
    document.getElementById('benchmark-context').textContent = zylContext(sample, lang);
    document.getElementById('benchmark-report').href = 'https://github.com/andqaz/Zyl/blob/main/bench/' + sample.report;
  }
  const rows = [[sample.ram ? 'ZYL 0.17' : 'Zyl',sample.zyl],[competitor,sample.other],...(sample.extra || [])];
  document.getElementById('benchmark-rows').replaceChildren(...rows.map(([tool,seconds], i) => {
    const row = document.createElement('tr');
    const name = document.createElement('th');
    name.scope = 'row';
    name.textContent = tool === 'explorer' ? copy.explorer : tool;
    if (sample.ram) name.append(zylStats(sample, i, lang));
    const time = document.createElement('td');
    time.textContent = format(seconds,sample.ram ? 4 : 3)+' '+copy.seconds;
    row.append(name,time);
    return row;
  }));
}
