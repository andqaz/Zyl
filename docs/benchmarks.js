/* Измерения версии 1.9.0. Время в секундах. */
const medians = {"en": "Median of 3 runs", "ru": "Медиана 3 запусков", "kk": "3 өлшемнің медианасы", "de": "Median aus 3 Durchläufen", "es": "Mediana de 3 pruebas", "fr": "Médiane de 3 essais", "it": "Mediana di 3 prove", "pt": "Mediana de 3 testes", "zh": "3 次测试的中位数", "ja": "3 回の中央値", "ko": "3회 측정 중앙값"};
const macSamples = [
  {format:'macOS · ZIP',task:'extract',zyl:0.196287,other:0.554350},
  {format:'macOS · ZIP',task:'create',zyl:0.464978,other:0.826278}
].map(row=>({...row,tool:'macOS ditto',files:2000,version:'1.9.0',report:'release-190/README.md'}));
const zylSamples = [
  {task:'create',zyl:0.259727,other:1.143984},
  {task:'extract',zyl:0.606998,other:0.970854}
].map(row=>({...row,format:'ZYL · 24 CPU',cpu:24,version:'1.9.0',files:2000,tool:'7-Zip 26.06 · 7z',bytes:[33231799,33156201],report:'release-190/README.md'}));
const siteBenchmarks = [
  ...zylSamples,...macSamples,
  {format:'ZIP · 24 CPU',task:'create',zyl:0.65115,other:0.21570,extra:[['Windows tar',0.9197]],input:'zip160',version:'1.9.0',report:'release-190/README.md'},
  {format:'ZIP · 24 CPU',task:'extract',zyl:0.95880,other:1.30535,extra:[['Windows tar',0.75895]],input:'zip160',version:'1.9.0',report:'release-190/README.md'}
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
    const rows = siteBenchmarks.filter(sample => sample.input === 'zip160').map(sample => {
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
    document.getElementById('benchmark-report').href = 'https://github.com/andqaz/Zyl/blob/v1.9.0/bench/release-190/README.md';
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
    document.getElementById('benchmark-report').href = 'https://github.com/andqaz/Zyl/blob/v1.9.0/bench/' + sample.report;
  }
  const rows = [[sample.bytes ? 'Zyl 1.9.0 · ZYL' : 'Zyl 1.9.0',sample.zyl],[competitor,sample.other],...(sample.extra || [])];
  document.getElementById('benchmark-rows').replaceChildren(...rows.map(([tool,seconds], i) => {
    const row = document.createElement('tr');
    const name = document.createElement('th');
    name.scope = 'row';
    name.textContent = tool === 'explorer' ? copy.explorer : tool;
    if (sample.bytes) name.append(zylStats(sample, i, lang));
    const time = document.createElement('td');
    time.textContent = format(seconds,sample.ram ? 4 : 3)+' '+copy.seconds;
    row.append(name,time);
    return row;
  }));
}
